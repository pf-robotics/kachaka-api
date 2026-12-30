//  Copyright 2023 Preferred Robotics, Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//     http://www.apache.org/licenses/LICENSE-2.0
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <atomic>
#include <chrono>
#include <future>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <grpcpp/grpcpp.h>
#include <kachaka_interfaces/action/exec_kachaka_command.hpp>
#include <rclcpp/rclcpp.hpp>
#include <rclcpp_action/rclcpp_action.hpp>
#include <rclcpp_components/register_node_macro.hpp>

#include "../converter/kachaka_command.hpp"
#include "../stub_util.hpp"
#include "kachaka-api.grpc.pb.h"

namespace kachaka::grpc_ros2_bridge {

static constexpr std::chrono::seconds kCallTimeout{5};
static constexpr std::chrono::seconds kPollTimeout{1};
static constexpr std::chrono::seconds kLostCommandTimeout{5};
static constexpr std::chrono::milliseconds kCancelingPollInterval{10};

class KachakaCommandComponent : public rclcpp::Node {
 public:
  using ExecKachakaCommand = kachaka_interfaces::action::ExecKachakaCommand;

  explicit KachakaCommandComponent(const rclcpp::NodeOptions& options)
      : Node("kachaka_command", options) {
    stub_ = GetSharedStub(declare_parameter("server_uri", ""));

    using namespace std::placeholders;
    action_server_ = rclcpp_action::create_server<ExecKachakaCommand>(
        this, "~/execute",
        std::bind(&KachakaCommandComponent::HandleGoal, this, _1, _2),
        std::bind(&KachakaCommandComponent::HandleCancel, this, _1),
        std::bind(&KachakaCommandComponent::HandleAccepted, this, _1));
  }
  ~KachakaCommandComponent() override {
    stopping_ = true;
    for (auto& future : wait_for_completion_futures_) {
      future.wait();
    }
  }

  KachakaCommandComponent(const KachakaCommandComponent&) = delete;
  KachakaCommandComponent& operator=(const KachakaCommandComponent&) = delete;

  rclcpp_action::GoalResponse HandleGoal(
      [[maybe_unused]] const rclcpp_action::GoalUUID& uuid,
      [[maybe_unused]] std::shared_ptr<const ExecKachakaCommand::Goal> goal) {
    return rclcpp_action::GoalResponse::ACCEPT_AND_EXECUTE;
  }

  // Ask the robot to stop at once. The thread that waits for the command then
  // reports the goal as canceled, once the robot gives the result.
  rclcpp_action::CancelResponse HandleCancel(
      [[maybe_unused]] const std::shared_ptr<
          rclcpp_action::ServerGoalHandle<ExecKachakaCommand>>
          goal_handle) {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + kCallTimeout);
    const kachaka_api::EmptyRequest request;
    kachaka_api::CancelCommandResponse response;
    const grpc::Status status =
        stub_->CancelCommand(&context, request, &response);
    if (not status.ok() or not response.result().success()) {
      RCLCPP_ERROR(get_logger(), "CancelCommand: failed");
      return rclcpp_action::CancelResponse::REJECT;
    }
    return rclcpp_action::CancelResponse::ACCEPT;
  }

  void HandleAccepted(
      const std::shared_ptr<rclcpp_action::ServerGoalHandle<ExecKachakaCommand>>
          goal_handle) {
    RCLCPP_INFO(get_logger(), "executing command_type #%d",
                goal_handle->get_goal()->kachaka_command.command_type);
    auto action =
        converter::ConvertToGrpc(goal_handle->get_goal()->kachaka_command);
    if (not action.has_value()) {
      const std::string message = "invalid 'kachaka_command' format";
      RCLCPP_WARN(get_logger(), "%s", message.c_str());
      auto result = std::make_shared<ExecKachakaCommand::Result>();
      // TODO(youtalk): Set result->error_code
      result->success = false;
      goal_handle->abort(result);
      return;
    }

    kachaka_api::StartCommandRequest request;
    request.mutable_command()->CopyFrom(action.value());
    request.set_cancel_all(goal_handle->get_goal()->cancel_all);
    request.set_tts_on_success(goal_handle->get_goal()->tts_on_success);
    kachaka_api::StartCommandResponse response;
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + kCallTimeout);
    const grpc::Status status =
        stub_->StartCommand(&context, request, &response);
    if (not status.ok() or not response.result().success()) {
      RCLCPP_WARN(get_logger(), "StartCommand: failed");
      auto result = std::make_shared<ExecKachakaCommand::Result>();
      if (not status.ok()) {
        result->success = status.ok();
        result->error_code = status.error_code();
      } else {
        result->success = response.result().success();
        result->error_code = response.result().error_code();
      }
      goal_handle->abort(result);
      return;
    }

    // Wait for each command in its own thread, so that a cancel request or a
    // new command never waits for the end of the command that runs.
    std::lock_guard<std::mutex> lock(mutex_);
    wait_for_completion_futures_.remove_if([](const std::future<void>& future) {
      return future.wait_for(std::chrono::seconds(0)) ==
             std::future_status::ready;
    });
    wait_for_completion_futures_.push_back(
        std::async(std::launch::async,
                   [this, goal_handle, command_id = response.command_id()] {
                     WaitForCompletion(goal_handle, command_id);
                   }));
  }

 private:
  // Get the result of the last command that ended, and wait for a newer one
  // than the cursor for a short time.
  bool GetLastCommandResult(
      int64_t cursor, kachaka_api::GetLastCommandResultResponse* response) {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + kPollTimeout);
    kachaka_api::GetRequest request;
    request.mutable_metadata()->set_cursor(cursor);
    return stub_->GetLastCommandResult(&context, request, response).ok();
  }

  // Tell whether the robot runs the command. Return 'nullopt' when the robot
  // does not answer.
  std::optional<bool> IsRunning(const std::string& command_id) {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + kPollTimeout);
    const kachaka_api::GetRequest request;
    kachaka_api::GetCommandStateResponse response;
    if (not stub_->GetCommandState(&context, request, &response).ok()) {
      return std::nullopt;
    }
    return response.state() ==
               kachaka_api::CommandState::COMMAND_STATE_RUNNING and
           response.command_id() == command_id;
  }

  void WaitForCompletion(
      const std::shared_ptr<rclcpp_action::ServerGoalHandle<ExecKachakaCommand>>
          goal_handle,
      const std::string& command_id) {
    int64_t cursor = 0;
    auto last_seen = std::chrono::steady_clock::now();
    while (rclcpp::ok() and not stopping_) {
      kachaka_api::GetLastCommandResultResponse response;
      if (GetLastCommandResult(cursor, &response)) {
        cursor = response.metadata().cursor();
        if (response.command_id() == command_id) {
          Finish(goal_handle, response.result().success(),
                 response.result().error_code());
          return;
        }
      }
      // Give up on a command that the robot neither runs nor gives a result
      // for, such as one that another client replaced.
      const auto now = std::chrono::steady_clock::now();
      if (IsRunning(command_id).value_or(false)) {
        last_seen = now;
      } else if (now - last_seen > kLostCommandTimeout) {
        RCLCPP_ERROR(get_logger(),
                     "lost track of a command, so the robot may still move");
        Finish(goal_handle, false, 0);
        return;
      }
    }
  }

  void Finish(
      const std::shared_ptr<rclcpp_action::ServerGoalHandle<ExecKachakaCommand>>
          goal_handle,
      const bool success, const int error_code) {
    auto result = std::make_shared<ExecKachakaCommand::Result>();
    result->success = success;
    result->error_code = error_code;
    if (success) {
      goal_handle->succeed(result);
      return;
    }
    // A command that was canceled fails on the robot slightly before the goal
    // enters its canceling state.
    const auto deadline = std::chrono::steady_clock::now() + kPollTimeout;
    while (rclcpp::ok() and not goal_handle->is_canceling() and
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(kCancelingPollInterval);
    }
    if (goal_handle->is_canceling()) {
      goal_handle->canceled(result);
    } else {
      goal_handle->abort(result);
    }
  }

  std::shared_ptr<kachaka_api::KachakaApi::Stub> stub_{nullptr};
  std::mutex mutex_;
  std::atomic<bool> stopping_{false};
  rclcpp_action::Server<
      kachaka_interfaces::action::ExecKachakaCommand>::SharedPtr action_server_{
      nullptr};
  std::list<std::future<void>> wait_for_completion_futures_;
};

}  // namespace kachaka::grpc_ros2_bridge

RCLCPP_COMPONENTS_REGISTER_NODE(
    kachaka::grpc_ros2_bridge::KachakaCommandComponent)

#  Copyright 2026 Preferred Robotics, Inc.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#     http://www.apache.org/licenses/LICENSE-2.0
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Interceptors that send the API token as the "token" metadata of a call."""

import collections
import os
from typing import Callable

import grpc
import grpc.aio


def _with_token(metadata, token: str) -> tuple:
    return tuple(metadata or ()) + (("token", token),)


class _ClientCallDetails(
    collections.namedtuple(
        "_ClientCallDetails",
        (
            "method",
            "timeout",
            "metadata",
            "credentials",
            "wait_for_ready",
            "compression",
        ),
    ),
    grpc.ClientCallDetails,
):
    pass


class TokenInterceptor(
    grpc.UnaryUnaryClientInterceptor,
    grpc.UnaryStreamClientInterceptor,
    grpc.StreamUnaryClientInterceptor,
    grpc.StreamStreamClientInterceptor,
):
    def __init__(self, token: str) -> None:
        self._token = token

    def _details(self, details):
        return _ClientCallDetails(
            details.method,
            details.timeout,
            _with_token(details.metadata, self._token),
            details.credentials,
            details.wait_for_ready,
            details.compression,
        )

    def intercept_unary_unary(self, continuation, details, request):
        return continuation(self._details(details), request)

    def intercept_unary_stream(self, continuation, details, request):
        return continuation(self._details(details), request)

    def intercept_stream_unary(self, continuation, details, request_iterator):
        return continuation(self._details(details), request_iterator)

    def intercept_stream_stream(self, continuation, details, request_iterator):
        return continuation(self._details(details), request_iterator)


class _AioTokenInterceptor:
    def __init__(self, token: str) -> None:
        self._token = token

    def _details(self, details):
        return grpc.aio.ClientCallDetails(
            details.method,
            details.timeout,
            _with_token(details.metadata, self._token),
            details.credentials,
            details.wait_for_ready,
        )


class _AioUnaryUnary(
    _AioTokenInterceptor, grpc.aio.UnaryUnaryClientInterceptor
):
    async def intercept_unary_unary(self, continuation, details, request):
        return await continuation(self._details(details), request)


class _AioUnaryStream(
    _AioTokenInterceptor, grpc.aio.UnaryStreamClientInterceptor
):
    async def intercept_unary_stream(self, continuation, details, request):
        return await continuation(self._details(details), request)


class _AioStreamUnary(
    _AioTokenInterceptor, grpc.aio.StreamUnaryClientInterceptor
):
    async def intercept_stream_unary(
        self, continuation, details, request_iterator
    ):
        return await continuation(self._details(details), request_iterator)


class _AioStreamStream(
    _AioTokenInterceptor, grpc.aio.StreamStreamClientInterceptor
):
    async def intercept_stream_stream(
        self, continuation, details, request_iterator
    ):
        return await continuation(self._details(details), request_iterator)


def _aio_token_interceptors(token: str) -> list:
    # grpc.aio files each interceptor under the first call type it matches, so
    # one interceptor that implements all of them would see only unary-unary.
    return [
        cls(token)
        for cls in (
            _AioUnaryUnary,
            _AioUnaryStream,
            _AioStreamUnary,
            _AioStreamStream,
        )
    ]


def _token_channel(insecure_channel: Callable, target: str, token: str | None):
    """Create a channel that sends the token with every call.

    The token defaults to KACHAKA_API_TOKEN. Without a token, this is a plain
    insecure channel.
    """
    if token is None:
        token = os.environ.get("KACHAKA_API_TOKEN")
    if not token:
        return insecure_channel(target)
    if insecure_channel is grpc.aio.insecure_channel:
        return insecure_channel(
            target, interceptors=_aio_token_interceptors(token)
        )
    return grpc.intercept_channel(
        insecure_channel(target), TokenInterceptor(token)
    )


def token_insecure_channel(target: str, token: str | None) -> grpc.Channel:
    """grpc.insecure_channel that sends the token with every call."""
    return _token_channel(grpc.insecure_channel, target, token)


def token_aio_insecure_channel(
    target: str, token: str | None
) -> grpc.aio.Channel:
    """grpc.aio.insecure_channel that sends the token with every call."""
    return _token_channel(grpc.aio.insecure_channel, target, token)

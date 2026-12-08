# PythonでカチャカAPIを利用する

* カチャカAPIをPythonで利用しやすいよう `kachaka_api` というPythonライブラリを公式で提供しています。
* [JupyterLabを使ってカチャカAPIを試してみる](./QUICKSTART.md) では、このライブラリを利用しています。このドキュメントでは、ご自身のPCでPythonを実行してカチャカAPIを利用する方法を説明します。

## 目次
- [インストール方法](#インストール方法)
- [基本的な使い方](#基本的な使い方)
- [サンプルコード](#サンプルコード)
- [非同期ライブラリ (aio)](#非同期ライブラリ-aio)


## インストール方法

### pip
以下のコマンドでインストールできます：

```bash
pip install kachaka-api
```

### uv
uvの場合は以下でインストールできます。

```bash
uv add kachaka-api
```

### リリースとバージョン番号
kachaka_apiライブラリは、カチャカのSWアップデートの公開のタイミングでリリースされます (数日から1週間程度遅れる場合があります)。
バージョンは4つの番号からなり、カチャカSWバージョンの3つの番号に、kachaka_apiライブラリのバージョン番号が続きます。
たとえばカチャカSW3.10.6のリリース時にはkachaka_apiライブラリ3.10.6.0がリリースされ、ここからライブラリのみに重要な変更があった場合には、4つ目の番号がインクリメントされた3.10.6.1、3.10.6.2といったリリースが行われます。

## 基本的な使い方
* kachaka_apiライブラリでは、 `KachakaApiClient` クラスが1台のカチャカに対応します。
* ひとつひとつのAPIは、このクラスのメソッドとして実行することができます。

```python
from kachaka_api import KachakaApiClient

client = KachakaApiClient(target="192.168.1.100:26400")

# 状態の取得
current_pose = client.get_robot_pose()
print(f"current pose: {current_pose}")

# 操作や命令
client.speak("カチャカです、よろしくね")
```

* すべてのAPIをひとつずつ説明とともに実行できるようにしたノートブックを公開しています。
    * [kachaka_api_client.ipynb (カチャカAPIドキュメント)](./kachaka_api_client.ipynb)

<img src="./python/images/kachaka_api_client_docs.png" width="600">


> [!CAUTION]
> jupyterをご自身のPCで実行する場合は、先頭のセルでKachakaApiClientにカチャカのIPアドレスを指定してください。
> ```diff
> import kachaka_api
> 
> -client = kachaka_api.KachakaApiClient()
> +client = kachaka_api.KachakaApiClient(target="<ご自身のカチャカのIPアドレス>:26400")
> ```
>
> ノートブックを書き換える代わりに、jupyterを起動する前に環境変数 `KACHAKA_API_TARGET` を設定することもできます。`target` を省略したときは、この値が使われます。
> ```bash
> export KACHAKA_API_TARGET="<ご自身のカチャカのIPアドレス>:26400"
> ```

### API トークン
* カチャカの最新機種では、センサーミュートした移動やマップ切り替えなど一部APIにトークンが求められる場合があります。トークンは、すべての API 呼び出しに gRPC のメタデータ `token` として付けられます。
* `KachakaApiClient` は、引数 `token` を省略すると環境変数 `KACHAKA_API_TOKEN` の値を使います。
* トークンはパスワードと同じように扱い、ファイルに平文で保存しないでください。次のいずれかの方法で渡すことをおすすめします。

#### 実行時に入力する（JupyterLab）
トークンが必要になりうる API を使うノートブックは、`KachakaApiClient` を作る前にトークンの入力を求めます。トークンが不要なロボットでは、何も入力せずに Enter を押してください。

```python
import getpass
import os

token = os.environ.get("KACHAKA_API_TOKEN") or getpass.getpass("token: ")
client = kachaka_api.KachakaApiClient(token=token)
```

* 入力したトークンは、そのカーネルが動いている間だけ使われ、ノートブックには保存されません。
* セルを実行するたびに入力を求めます。トークンを間違えたときは、そのセルをもう一度実行して入力し直してください。
* 環境変数 `KACHAKA_API_TOKEN` が設定されているときは、入力を求めずにその値を使います。

#### 環境変数で渡す（スクリプト）
スクリプトを実行するときは、環境変数 `KACHAKA_API_TOKEN` にトークンを入れて実行します。トークンは、シェルの環境変数に残したり、コマンドの履歴に残したりしない方法で渡すことをおすすめします。たとえばbashでは次のように実行すると、`token: ` と表示されたところでトークンを入力でき、入力したトークンは画面にも履歴にも残らず、そのスクリプトにだけ渡されます。

```bash
KACHAKA_API_TOKEN=$(read -rsp "token: " t; echo "$t") python3 my_script.py
```

#### keyring に保存して使う（スクリプト）
毎回入力せずに使いたいときは、[keyring](https://pypi.org/project/keyring/) で OS の資格情報ストアにトークンを保存することをおすすめします。Ubuntu では次のようにインストールします。

```bash
sudo apt-get install python3-keyring
```

最初に一度だけトークンを保存します。`Password for 'token' in 'kachaka-api': ` と表示されたら、トークンを入力して Enter を押してください。

```bash
keyring set kachaka-api token
```

保存したトークンは、次のように取り出してスクリプトに渡します。

```bash
KACHAKA_API_TOKEN=$(keyring get kachaka-api token) python3 my_script.py
```

#### 非推奨方法
次の方法でも動きますが、トークンがファイルに平文で残るため推奨しません。

* コードに直接書く: `KachakaApiClient(token="<発行したトークン>")`。ノートブックやスクリプトを共有したり、リポジトリに入れたりすると、トークンも一緒に渡ります。
* 起動時に読み込まれるファイルに書く: Playground の `~/startup.sh` で `export KACHAKA_API_TOKEN=...` とすると、JupyterLab のすべてのカーネルで使えますが、Playground にログインできる人は誰でもトークンを読めます。

トークンが漏れたときは、トークンを発行し直してください。古いトークンは使えなくなります。

## サンプルコード

* [sample_llm_speak.py](../python/demos/sample_llm_speak.py) ... ChatGPT を使って、コマンド終了時にお喋りをするサンプル
* その他、[python/demos/](../python/demos) 以下に、JupyterLab で利用できる Notebook 形式が多数あります

## 非同期ライブラリ (aio)
> [!NOTE]
> Pythonにまだあまり慣れていない方は、この節は読み飛ばして大丈夫です。

* カチャカAPIは、同期、非同期の2つのインターフェースを用意しています。
    * インターフェースはどちらも基本的に同じで、インポート元をaioに切り替えるだけで、async版のインターフェースを利用できます。

```python
import asyncio

from kachaka_api.aio import KachakaApiClient

async def main() -> None:
    client = KachakaApiClient(target="192.168.1.100:26400")

    # 状態の取得
    current_pose = await client.get_robot_pose()
    print(f"current pose: {current_pose}")

    # 操作や命令
    await client.speak("カチャカです、よろしくね")

if __name__ == "__main__":
    asyncio.run(main())
```


* また非同期ライブラリは、同期ライブラリの機能に加えてcallback登録をサポートしています。
  * callback機能については[sample_llm_speak.py](../python/demos/sample_llm_speak.py)をご参照ください。  

* 非同期も同様にAPIをひとつずつ実行するドキュメントを用意しています。
    * [kachaka_api_client_async.ipynb](./kachaka_api_client_async.ipynb)


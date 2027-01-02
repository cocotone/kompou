<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

[English](README.md) | **日本語** | [简体中文](README.zh-CN.md)

Kompou は、1 つの TypeScript ファイルから製品のインストーラーをビルドします。Windows 向けは `.msi`、macOS 向けは `.pkg` と `.dmg` です。コマンドラインツールで、デスクトップアプリの `kompou-gui` も付いています。Windows、macOS、Linux で動きます。Linux 向けの `.deb` と `.rpm` は[試験的な機能（Experimental）](docs/linux.md)で、リリースの Kompou ではビルドできません。

## クイックスタート

**1. Kompou をインストールします。** スクリプトはユーザーのフォルダーに入れるので、管理者権限も sudo も要りません。Node.js も不要です。

Windows（PowerShell）:

```powershell
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

macOS と Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

パッケージマネージャーでもインストールできます。Windows では winget を使います。

```powershell
winget install --id COCOTONE.Kompou
```

macOS と Linux では [Homebrew](https://brew.sh/) を使います。macOS では `kompou-gui` も入り、Linux ではコマンドだけが入ります。

```sh
brew install --cask cocotone/tap/kompou
```

**2. 新しいターミナルを開いて、パッケージをビルドします。**

```sh
kompou init my-installer
cd my-installer
kompou build                # installer.msi（Windows 向け）
kompou build --target pkg   # installer.pkg とアンインストーラー（macOS 向け）
```

どのビルドも、3 つの OS のどれでも動きます。できたパッケージは、テキストファイルを 1 つインストールします。`installer.ts` を開いて、自分の製品の内容に書き換えてください。続きは [はじめかた](docs/getting-started.md) にあり、2 つ目のバージョンを出すところまで進みます。

スクリプトが何をするか、CI でのバージョンの固定、更新、アンインストールは [docs/install.md](docs/install.md) にあります。スクリプトを使わない方法（winget、Homebrew、`.zip`・`.dmg`・`.tar.gz` と、`.deb`・`.rpm` のパッケージ）もそこにあります。

> この文書は [README.md](README.md)（英語）の翻訳です。内容が食い違うときは英語版に従ってください。リンク先のドキュメントは英語です。

## Installer as Code

インストーラーは、ユーザーが最初に動かすあなたが配布したプログラムです。それなのに、その仕組みを知っている人はチームの中でもわずかです。変更をレビューできる人も、壊れたときに直せる人も限られます。そして間違いは、ユーザーのコンピューターでアップグレードに失敗して、ようやく見つかります。

私たちは、インストーラーも製品のコードの一部だと考えています。ほかのコードと同じように書き、レビューし、テストし、CI でビルドできるべきです。そのために Kompou を作っています。

目指しているのは、製品を書く人が、そのインストーラーも書けるようになることです。Windows Installer の専門家でなくても、1 人でも、チームでも、コーディングエージェントと一緒でも書けるようにします。

作るうえで大事にしていることは、次の 5 つです。

- **隠さない。** 何をどこにインストールするかは、`installer.ts` を開けば読めます。製品のソースコードと一緒に Git で管理でき、付属の `kompou-gui` で編集しても、書き換わるのはこのファイルです。できあがった `.msi` のテーブルは、すべて JSON で読めます。
- **手順ではなく、結果を書く。** 書くのは、配布先に何がインストールされるのかです。作業は OS のインストーラーに任せ、スクリプトは、それではできないことに使います。
- **ユーザーより先に間違いを見つける。** 定義、パッケージ、前のリリースからのアップグレードを検査します。どのエラーも、何が問題で、どう直すかを示します。
- **インストール済みのユーザーを置き去りにしない。** アップグレードの鍵になる ID は、バージョンが変わっても保ちます。ほかのツールで作った `.msi` も ID ごと引き継ぐので、Kompou が次のバージョンを届けられます。
- **ノウハウを共有できる形にする。** プラグインの置き場所やランタイムの届け方を、出典つきで、人もコーディングエージェントも使える形で残します。

## 仕組み

![installer.ts と製品のファイルを kompou build に渡すと、.msi、.pkg、.dmg ができる。.deb と .rpm は試験的な機能](docs/images/overview.svg)

何をインストールするかを書くと、Kompou がパッケージを作ります。次の定義は、プログラムを 1 つ Program Files にインストールします。

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", // `kompou guid` で作り、以後は変えない
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" },
  },
  features: { Main: { title: "My App" } },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/myapp.exe" },
  },
});
```

- **キーは Windows Installer のテーブルに対応します。** `directories` は Directory、`components` は Component、`registry` は Registry に入ります。Windows Installer のリファレンスの知識がそのまま使え、専用のキーがないテーブルにも `product.table("AnyTable")` で書き込めます。
- **アップグレードに特別な設定は要りません。** コンポーネントの GUID はバージョンが変わっても同じで、新しいバージョンは古いバージョンを置き換えます。
- **1 つの定義ですべての OS に対応できます。** どのパッケージをビルドしているかは `target()` でわかるので、フォルダーやファイルを OS ごとに変えられます。[examples/desktop-app](examples/desktop-app/installer.ts) は、Windows にはプログラムとスタートメニューのショートカットを、macOS には `.app` を、Linux にはプログラムとメニューの項目をインストールします。

## やりたいことから探す

| | 使うもの | ドキュメント |
| --- | --- | --- |
| **製品を記述する** | | |
| ファイル、レジストリ、ショートカット、サービス、ファイルの関連付けをインストールする | `defineProduct()` | [definition.md](docs/definition.md)、[cookbook.md](docs/cookbook.md) |
| macOS 向けにビルドする | `--target pkg`、`--target dmg` | [macos.md](docs/macos.md) |
| Linux 向けにビルドする（試験的な機能） | `KOMPOU_LINUX_TARGETS` を有効にしてビルドした `kompou` の `--target deb`、`--target rpm` | [linux.md](docs/linux.md) |
| インストーラーのダイアログを出す | `ui: { dialogs: "setupType" }` | [ui.md](docs/ui.md) |
| 複数の言語で配布する | `--culture ja-JP,en-US` | [localization.md](docs/localization.md) |
| インストール中に自分のコードを動かす | JavaScript のカスタムアクション | [custom-actions.md](docs/custom-actions.md) |
| **あるものから始める** | | |
| 完成したプロジェクトをコピーする | 9 つのサンプル | [examples/](examples/README.md) |
| オーディオプラグイン（VST3、CLAP、AAX、LV2、Audio Unit）をパッケージにする | `kompou init --practice` | [practices.md](docs/practices.md) |
| ほかのツールで作ったリリース済みの `.msi` を移す | `kompou import` | [migration.md](docs/migration.md) |
| **確認してリリースする** | | |
| Windows SDK の ICE ルールで検証する | `kompou build --validate` | [diagnostics.md](docs/diagnostics.md) |
| アップグレードが壊れていないか、配布の前に調べる | `kompou build --baseline old.msi` | [cli.md](docs/cli.md#build) |
| `.msi` が PC に何をするかを、インストールせずに見る | `kompou inspect`、`kompou-gui` | [gui.md](docs/gui.md) |
| ファイルとパッケージ（`.msi`・`.pkg`・`.dmg`）に署名し、macOS 向けは公証する | `kompou build --signing signing.json` | [signing.md](docs/signing.md) |
| まっさらな Windows や macOS でインストールとアンインストールを試す | `extras/` | [extras/](extras/README.md) |
| **自動化する** | | |
| コーディングエージェントに定義を書かせる | `llms.txt`、`--json-diagnostics` | [llms.txt](docs/llms.txt) |

すべてのページは [docs/README.md](docs/README.md) に、API の全体は [types/msi.d.ts](types/msi.d.ts) の型にあります。

バンドル（ブートストラッパー）、マージモジュール、パッチ、トランスフォーム、埋め込み UI ハンドラーは作れません。[代わりの方法](docs/cookbook.md#what-kompou-does-not-build)はレシピ集にあります。

## インストーラーのダイアログ

`ui: { dialogs: "setupType" }` の 1 行で、ようこそページから修復と削除までのウィザードが付きます。言語は英語か日本語です。文言とビットマップは差し替えられ、自分のページも追加できます。`kompou preview` は、何もインストールせずに、下のようにページを SVG で描きます。

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="setupType ダイアログセットのセットアップの種類のページ">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="scope ダイアログセットのインストール範囲のページ">
</p>

## 動作環境

どの OS でも、すべての種類のパッケージをビルドできます。Windows Installer そのものが必要な機能は、Windows だけで動きます。

| | Windows 10、11 | macOS 11 以降 | Linux |
| --- | --- | --- | --- |
| CPU | x64、x86、Arm64 | Apple シリコン、Intel | x64、Arm64 |
| `.msi`・`.pkg`・`.dmg` のビルド | できる | できる | できる |
| `.deb`・`.rpm` のビルド（試験的な機能） | ソースからビルドしたもので | ソースからビルドしたもので | ソースからビルドしたもので |
| ICE 検証（`--validate`） | できる（Windows SDK が必要） | できない | できない |
| デスクトップアプリ `kompou-gui` | 付属 | 付属 | `-gui`・`.deb`・`.rpm` のパッケージに付属 |

ほかの違いは [docs/platforms.md](docs/platforms.md) にあります。

## ソースからのビルド

Windows では、Visual Studio 2022（C++ デスクトップワークロード）、CMake 3.25 以降、Node.js を使います。

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
```

macOS と Linux では、`sh porting/build.sh` が Kompou をビルドしてテストします。ほかの CPU、リリースファイル、テストは [docs/build.md](docs/build.md#building-from-source) に、内部の仕組みは [docs/architecture.md](docs/architecture.md) にあります。

脆弱性の報告については [SECURITY.md](SECURITY.md) を見てください。

## ライセンス

- Kompou（ツール、型定義、サンプル）: [MIT](LICENSE)
- スクリプトのカスタムアクションやネイティブアクションを使うパッケージに埋め込まれる、カスタムアクションのホスト DLL（`cahost/`）: [0BSD](cahost/LICENSE)。このため、配布するパッケージに Kompou の著作権表示を載せる必要はありません。DLL に含まれるコード、QuickJS（MIT）と choc（ISC）のライセンスは、DLL の中にリソースとして収めてあります。
- `site/` の製品ページ（デザイン、文章、画像、スタイル、スクリプト）: MIT ライセンスの対象外です。著作権は株式会社COCOTONE に帰属します。[site/LICENSE.txt](site/LICENSE.txt) を参照してください。
- ロゴの文字は、[Inter](https://rsms.me/inter/) SemiBold（[SIL Open Font License 1.1](https://openfontlicense.org)）のアウトラインから描いています。[docs/images/logo/outline-font.py](docs/images/logo/outline-font.py) を参照してください。

> **免責事項:** Kompou は独立したオープンソースプロジェクトです。Microsoft Corporation および Micro-Star International Co., Ltd. とは一切関係がなく、承認や支援も受けていません。ここでの「MSI」は、Windows Installer のパッケージファイル形式（`.msi`）だけを指します。

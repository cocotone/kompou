<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

[English](README.md) | **日本語** | [简体中文](README.zh-CN.md)

> **免責事項:** Kompou は独立したオープンソースプロジェクトです。Microsoft Corporation および Micro-Star International Co., Ltd. とは一切関係がなく、承認や支援も受けていません。ここでの「MSI」は、Windows Installer のパッケージファイル形式（`.msi`）だけを指します。

> この文書は [README.md](README.md)（英語）の翻訳です。内容が食い違うときは英語版に従ってください。リンク先のドキュメントは英語です。

TypeScript で書いた定義から、Windows Installer（`.msi`）パッケージをビルドします。同じ定義から、製品の macOS のインストーラーパッケージ（`.pkg`）とディスクイメージ（`.dmg`）もビルドできます。

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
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

```console
> kompou build installer.ts --validate
built installer.msi (1 components, 1 files)
ICE validation: 0 error(s), 0 warning(s)
```

## Kompou とは

- **コマンドラインツールは 1 つです。** `kompou.exe`（C++20、静的リンク）に、必要ならデスクトップアプリを加えて使います。データベースは Windows Installer API（`msi.dll`）で、キャビネットは `cabinet.dll` で書き出します。どちらも Windows に標準で入っています。
- **MSI が第一です。** 定義のキーはどれも Windows Installer のテーブルに 1 対 1 で対応します（`directories` → Directory、`components` → Component、`registry` → Registry など）。型定義の名前も Windows Installer のリファレンスに合わせています。
- **インストーラーのよくある仕事をテーブルでこなします。** ファイル（バージョンとハッシュ付き）、レジストリ、ショートカット、環境変数、Windows サービス、ファイルの関連付け、COM クラス、.ini ファイル、インストール先マシンの検索（AppSearch）を扱えます。パッケージの対象は x64、x86、ARM64 です。
- **逃げ道もあります。** `product.table("AnyTable").add({...})` で、どの標準テーブル（スキーマから型が付きます）にも、独自のカスタムテーブルにも行を書き込めます。
- **基本は宣言的です。** スクリプトのカスタムアクションは、使うと決めたときだけ使います。標準テーブルでできること（レジストリ、ファイル、ショートカット、環境変数、サービスなど）をスクリプトでしているように見えると、`kompou build` が警告します。
- **安全な既定値。** コンポーネントの GUID はそのコンポーネントがインストールする内容から導くので、バージョンをまたいでも変わりません。コンポーネントごとにキーパスを 1 つ決め、シーケンス番号を割り当て、8.3 形式の短い名前を作り、メジャーアップグレード（Upgrade テーブル）を既定で有効にします。
- **直し方がわかる診断。** どのエラーも、何が問題でどう直すかを示します。ICE 検証の結果も同じです。`kompou build --validate` は ICE ルール（Windows SDK の `darice.cub`）を実行します。
- **リリース前のチェック。** `kompou diff old.msi new.msi` と `kompou build --baseline old.msi` は、パッケージを前回のリリースと比べ、アップグレードを壊す変更（UpgradeCode、バージョン、コンポーネントの規則）を指摘します。
- **コード署名。** `kompou build --signing signing.json` は、パッケージがインストールするプログラムとスクリプト、カスタムアクションのホスト、外部キャビネット、パッケージの順に署名し、最後にすべての署名を確かめます。署名するのは jsign、signtool、または任意のコマンドで、秘密情報は環境変数に置いたままにできます（[コード署名](#コード署名)）。
- **ほかのツールからの移行。** `kompou import product.msi` は、リリース済みのパッケージを定義とファイルに戻します。UpgradeCode、ProductCode、コンポーネントの GUID は保たれ、ビルドし直すと元のパッケージと行単位で一致します（[移行ガイド](docs/migration.md)）。
- **ツールや AI エージェントからも使えます。** 厳密な型定義（[types/msi.d.ts](types/msi.d.ts)）、JSON 形式の診断（`--json-diagnostics`）、全テーブルの JSON ダンプ（`--dump-tables`）、短いサンプル、[docs/llms.txt](docs/llms.txt) があります。
- **手元のパッケージ向けのツール。** `kompou validate` は任意の `.msi` に ICE ルールを実行し、`kompou dump` はそのテーブルを JSON で書き出します。`kompou strings` はダイアログを翻訳するための文字列ファイルを書き出し、`kompou guid` は新しい GUID を出力します（[コマンドライン](docs/cli.md)）。
- **インストーラーのダイアログ。** `ui: { dialogs: "setupType" }` で、ウィザード一式（ようこそ、ライセンス、フォルダーまたは機能の選択、進行状況、完了、変更・修復・削除）が英語か日本語で付きます。ビットマップと文言は差し替えられ、独自のページ（`ui.pages`: テキストボックス、チェックボックス、選択肢）も追加できます。ほかの言語は文字列ファイルから作り、`--culture` で言語ごとに 1 つのパッケージをビルドします（[ローカライズ](docs/localization.md)）。`kompou preview` は、何もインストールせずにダイアログを SVG で描きます。
- **同じ定義から macOS のパッケージも。** `kompou build --target pkg` は macOS のインストーラーパッケージ（機能ごとにパッケージと選択肢が 1 つ）とそのアンインストーラーを、`--target dmg` はその両方を入れたディスクイメージを書き出します。違う部分は `target()` で書き分けます。どちらも Kompou が自分で書き出すので、Windows、macOS、Linux のどこでも同じバイト列になります。`--signing` で署名と公証もできます（[macOS のパッケージ](docs/macos.md)）。v1.3.0 からのリリースで使えます。
- **デスクトップアプリ。** `kompou-gui.exe` には、エディター（編集、`.msi`・`.pkg`・`.dmg` のビルド、診断の箇所へのジャンプ）と、任意の `.msi` がこの PC に何をするかを示すプレビューアーがあります。ファイル、レジストリ、ショートカット、サービス、カスタムアクション、シーケンス、ダイアログ、アンインストール後に残るものを、インストールせずに確かめられます。`kompou inspect` は同じレポートを JSON で書き出します。
- **サンプルとプラクティスから始められる。** 完全な[サンプルプロジェクト](examples/README.md)が 9 つあります。プラクティスは、ある種類の製品をどうインストールするかを、事実ごとの出典つきでまとめたものです。`kompou init --practice audio-plugin` は、質問への答えからオーディオプラグイン（VST3、CLAP、AAX、LV2）の `installer.ts` を書き出します。`--practice audio-plugin-macos` は macOS 用（VST3、Audio Unit、CLAP、AAX、LV2）を書き出します（[プラクティス](docs/practices.md)）。

対象外: バンドル（ブートストラッパー）、マージモジュール、パッチ、トランスフォーム、埋め込み UI ハンドラー（[代わりの方法](docs/cookbook.md#what-kompou-does-not-build)）。

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="setupType ダイアログセットのセットアップの種類のページ">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="scope ダイアログセットのインストール範囲のページ">
</p>

## しくみ

![kompou build のパイプライン](docs/images/pipeline.svg)

## はじめに

![最初のパッケージ: 作成、記述、ビルド、確認、インストール、配布](docs/images/getting-started.svg)

動作環境: x64、x86、Arm64 の Windows 10/11。Node.js は要りません。ICE 検証には Windows SDK（そのうち `MsiVal2` パッケージだけ）が必要です。

インストールは 1 行で済みます。スクリプトは、お使いのシステム向けのリリースをユーザーフォルダーに置き、`kompou` を PATH に追加します。管理者権限は要りません（[docs/install.md](docs/install.md)）。

```sh
# Windows（PowerShell）
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
# macOS と Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

GitHub のリリースから `kompou.exe` を自分でダウンロードすることもできます。Windows に合わせて `kompou-<version>-win-x64.zip`、`kompou-<version>-win-x86.zip`（32 ビット Windows）、`kompou-<version>-win-arm64.zip` のどれかを選んでください。どの zip でも x64、x86、ARM64 向けのパッケージをビルドできます（[どの Windows にどの zip か](docs/build.md#user-environments)）。zip には `kompou-gui.exe` と、[esbuild](https://esbuild.github.io/) の `esbuild.exe` も入っています。Kompou は `.ts` の定義をコンパイルするのに esbuild を使い、自分と同じフォルダーにあるものを探します。3 つのファイルは同じフォルダーに置いたままにしてください。zip の `examples` フォルダーには [examples/](examples/) のパッケージが入っていて、zip のフォルダーからそのままビルドできます: `kompou build examples/hello/installer.ts --validate`。`examples\build-all.bat [--validate]` は、すべてを `examples\out\` にビルドします。

まっさらな Windows でパッケージを試すには、パッケージを `extras\sandbox-e2e\try-sandbox-e2e.bat` にドロップします。使い捨ての Windows サンドボックスでパッケージをインストール、確認、アンインストールし、残ったものを一覧にします（Windows 11 22H2 以降の Pro、Enterprise、Education。[extras/sandbox-e2e](extras/sandbox-e2e/README.md)）。Visual C++ でビルドしたプログラムを `extras\vcredist\find-dependency.bat` にドロップすると、必要な Visual C++ ランタイムと、それをパッケージと一緒に届ける方法がわかります（[extras/vcredist](extras/vcredist/README.md)）。

```console
> kompou init my-installer
> cd my-installer
> kompou build --validate
> msiexec /i installer.msi /l*v install.log
```

Node.js があれば、プロジェクトで `npm install` も実行できます。`kompou init` が書き出す `package.json` は、esbuild のバージョンをプロジェクトで固定し、型チェック（`npm run typecheck`）を追加します。

**macOS と Linux**（サブのプラットフォーム）: `kompou` は macOS 11 以降（Apple シリコンと Intel、`kompou-gui.app` 付き）と、x64 と Arm64 の Linux でも動きます。パッケージは `kompou-<version>-macos-universal.dmg`、`kompou-<version>-linux-x64.tar.gz`、`kompou-<version>-linux-arm64.tar.gz` です。Linux で `kompou-gui` も使うなら、`-gui` パッケージ、Debian と Ubuntu 向けの `.deb` パッケージ、Fedora 向けの `.rpm` パッケージのどれかを使います。同じ定義から同じパッケージをビルドします。macOS では、`kompou init` のプロジェクトを `kompou build --target pkg` でビルドします。ICE 検証（`--validate`）とインストールには Windows が必要で、ほかにもいくつか違いがあります。[docs/platforms.md](docs/platforms.md) を参照してください。

![kompou のコマンドと、それぞれが読み書きするもの](docs/images/commands.svg)

- [docs/install.md](docs/install.md): Windows、macOS、Linux への 1 行インストール
- [docs/getting-started.md](docs/getting-started.md): 最初のパッケージを順を追って作る
- [docs/definition.md](docs/definition.md): `defineProduct` のすべてのキーと、対応するテーブル
- [docs/cookbook.md](docs/cookbook.md): よくある製品のレシピ（デスクトップアプリ、サービス、COM サーバー、ユーザー単位、複数の機能、VC++ ランタイム、条件、共有コンポーネント）
- [docs/ui.md](docs/ui.md): インストーラーのダイアログ（ダイアログセット、ブランディング、文言、プレビュー）
- [docs/localization.md](docs/localization.md): 文字列ファイルから作る、ほかの言語のパッケージ
- [docs/custom-actions.md](docs/custom-actions.md): JavaScript のカスタムアクション（即時、遅延、ロールバック）
- [docs/cli.md](docs/cli.md): コマンドラインのリファレンス
- [docs/signing.md](docs/signing.md): コード署名（何に署名するか、signing.json、CI）
- [docs/releasing.md](docs/releasing.md): Kompou 自体のリリースと署名（リリースのワークフローとそのシークレット）
- [docs/gui.md](docs/gui.md): デスクトップアプリ（エディターとプレビューアー）
- [docs/macos.md](docs/macos.md): 同じ定義から作る macOS のインストーラーパッケージとディスクイメージ（`--target pkg`、`--target dmg`）
- [docs/uninstall.md](docs/uninstall.md): Windows、macOS、Linux の各パッケージ形式を OS がアンインストールできるかと、後に残るもの
- [docs/practices.md](docs/practices.md): プラクティスと、そこから作る `installer.ts`（オーディオプラグイン、自分のプラクティス）
- [docs/diagnostics.md](docs/diagnostics.md): エラーコード、lint ルール、ICE 検証の方針
- [docs/migration.md](docs/migration.md): リリース済みの製品を、ほかのツールから Kompou に移す
- [docs/compatibility.md](docs/compatibility.md): 1.x で互換性を保つものと、非推奨のもの
- [docs/security.md](docs/security.md): カスタムアクションとネイティブアクションのセキュリティモデル、署名、SBOM。脆弱性の報告は [SECURITY.md](SECURITY.md)
- [docs/architecture.md](docs/architecture.md): Kompou の内部のしくみと、設計上の判断
- [docs/build.md](docs/build.md): ビルド環境と利用環境、プリセット、リリースファイル、テストとクロステスト
- [docs/platforms.md](docs/platforms.md): macOS と Linux の Kompou と、Windows との違い
- [docs/llms.txt](docs/llms.txt): AI エージェントやツール向けの簡潔な要約
- [docs/samples/](docs/samples/): ビルドできる短いサンプル
- [examples/](examples/README.md): 完全なサンプルプロジェクトと、それぞれが示すもの（[ダイアログのショーケース](examples/ui-showcase/README.md)を含む）
- [extras/sandbox-e2e](extras/sandbox-e2e/README.md): Windows サンドボックスでパッケージをインストール、確認、アンインストールする
- [extras/tart-e2e](extras/tart-e2e/README.md): macOS の VM で `.pkg`・`.dmg` をインストール、確認、アンインストールする
- [extras/vcredist](extras/vcredist/README.md): プログラムに必要な Visual C++ ランタイムを調べ、それを届ける

## サンプルやプラクティスから始める

**サンプル。** [examples/](examples/README.md) には完全なプロジェクトが 9 つあります。1 ファイルだけの `hello` から、ほとんどの機能を使う `full`、言語ごとに `.msi` を作る `localized-msi`、1 つの `.pkg` に 3 言語を入れる `localized-pkg`、すべてのダイアログセットを並べた `ui-showcase` まであります。`hello`・`desktop-app`・`audio-plugin` は、1 つの定義から `.msi`・`.pkg`・`.dmg` を作ります。そのままビルドすることも、コピーして書き換えることもできます。kompou-gui では、**Examples** メニューがサンプルを `Documents\Kompou Examples` にコピーして開きます。

![サンプルと、それぞれが示すもの](docs/images/examples-catalog.svg)

**プラクティス。** プラクティスは、ある種類の製品を Windows や macOS にどうインストールするかを、事実ごとの出典つきで記したものです。`kompou init --practice` は、プラクティスと質問への答えから製品の `installer.ts` を書き出します。各フォルダーには、その根拠となる事実がコメントで付きます。Kompou には、Windows（VST3、CLAP、AAX、LV2）と macOS（VST3、Audio Unit、CLAP、AAX、LV2）のオーディオプラグインのプラクティスが付属し、自分のプラクティスを追加することもできます（[docs/practices.md](docs/practices.md)）。

```console
> kompou practices
> kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" --set formats=vst3,clap
> cd my-plugin
> kompou build --validate
```

kompou-gui では **Practices** › **New installer…** から作れます。

![プラクティスと答えから installer.ts を作り、kompou build でパッケージにする](docs/images/practices-overview.svg)

## コード署名

何に署名するかは定義に書き、誰が署名するかは `--signing` で渡す `signing.json` に書きます。`--signing` を付けなければ、同じ定義から署名なしのパッケージをビルドします。

```ts
export default defineProduct({
  // ...
  signing: { description: "My App", url: "https://example.com", exclude: ["vendor/**"] },
});
```

```console
> kompou build --signing signing.json --dry-run     （計画: 何に署名するか、ほかに署名しない理由）
> kompou build --signing signing.json
```

Kompou は、File テーブルと Binary テーブルにある PE ファイル（ヘッダーで判別）とスクリプト（`.ps1`、`.psm1`、`.psd1`、`.vbs`、`.wsf`）をステージングフォルダーにコピーし、そのコピーに署名します（署名済みのファイルは、既定ではそのまま使います）。それからパッケージをビルドし、外部キャビネットとパッケージに署名し、パッケージの中に署名漏れがないことを確かめます。入力ファイルは一切変更しません。signing.json に秘密情報は書きません。書くのは秘密情報を入れた環境変数の名前だけで、その値は出力では伏せられます。よく使う 3 つの構成を、どれも [jsign](https://ebourg.github.io/jsign/)（Java 8 以降）で示します。

**PFX ファイル**（ローカルでのビルド）:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "C:/tools/jsign-7.6.jar" },
  "keystore": { "type": "pkcs12", "file": "C:/secure/codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

**Azure Artifact Signing**（トークンは `az account get-access-token --resource https://codesigning.azure.net --query accessToken -o tsv` で取得）:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "artifactSigning",
    "endpoint": "weu.codesigning.azure.net",
    "account": "contoso-signing",
    "profile": "contoso-public",
    "accessTokenEnv": "AZURE_CODESIGNING_TOKEN"
  },
  "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }
}
```

**SSL.com eSigner**:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "esigner",
    "credentialId": "8b072e22-7685-4771-b5c6-48e46614915f",
    "usernameEnv": "ES_USERNAME",
    "passwordEnv": "ES_PASSWORD",
    "totpSecretEnv": "ES_TOTP_SECRET"
  },
  "timestamp": { "urls": ["http://ts.ssl.com"] }
}
```

signtool（PFX、証明書ストア、または Microsoft の dlib を使った Artifact Signing）や、ほかの署名コマンドも使えます。CI では `kompou stage` と `kompou sign --stage payload|msi` でビルドを分けて、資格情報を持つジョブには署名だけをさせられます。[docs/signing.md](docs/signing.md) を参照してください。

## ソースからのビルド

必要なもの: Visual Studio 2022（MSVC、「C++ によるデスクトップ開発」ワークロード）、CMake 3.25 以上、Node.js（esbuild と型チェック用）。C++ の依存は choc（QuickJS を含む）だけで、CMake がダウンロードします。x86 のツリーは、32 ビットの `kompou-gui.exe` が使う WebView2 ローダーのために、WebView2 SDK もダウンロードします（[cmake/Dependencies.cmake](cmake/Dependencies.cmake)）。

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
> npm run typecheck
```

`scripts/build-cli.bat` は CMake の 2 つの手順を実行し、`kompou.exe` を `.out/cli/x64/` にコピーします。隣には `node_modules` の `esbuild.exe` とそのライセンスも置きます（プロジェクトに esbuild がないときに kompou が使います）。`scripts/build-examples.bat` は [examples/](examples/) のパッケージをすべて ICE 検証付きでビルドし、`.out/examples/<platform>/` にコピーします（`node_modules` がなければ `npm ci` も実行します）。使うのは `build/<arch>/src/Release/` にビルド済みの `kompou.exe` で、x64、x86、arm64 のうちこの PC で動くもの（PC と同じアーキテクチャを優先）を選びます。どれもないときだけ `scripts/build-cli.bat` を実行し、見つかったものはビルドし直しません。`scripts/build-gui.bat` は `kompou-gui.exe` をビルドして `.out/gui/x64/` にコピーします。

ツールは `build/x64/src/Release/kompou.exe` です。カスタムアクションのホスト DLL も同時にビルドされ、`kompou.exe` に埋め込まれます。x86 と ARM64 のホストも埋め込むには（MSVC の ARM64 ビルドツールが必要です）、先にそれらをビルドします:

```console
> cmake --preset x86 && cmake --build --preset x86-release
> cmake --preset arm64 && cmake --build --preset arm64-release
> cmake --preset x64-all-hosts && cmake --build --preset x64-all-hosts-release
```

x86 と ARM64 の `kompou.exe` と `kompou-gui.exe` は、上の x64 のビルドの後に `build/x86` と `build/arm64` のツリーからビルドします（x64 のビルドのホストを埋め込みます）。出力先は `build/<arch>/src/Release/` です。

```console
> cmake --preset x86-all-hosts && cmake --build --preset x86-all-hosts-release
> ctest --preset x86-all-hosts-release
> cmake --preset arm64-all-hosts && cmake --build --preset arm64-all-hosts-release
```

`ctest --preset arm64-all-hosts-release` は、Arm64 の PC で ARM64 のテストを実行します。

リリースは `.github/workflows/release.yml` がビルドします。手動で起動し（Actions タブ → Release → Run workflow、バージョンを指定）、`release-windows.yml`、`release-macos.yml`、`release-linux.yml` を呼びます。この 3 つは単独でも起動でき、1 つの OS だけを作り直せます。下書きのリリースは 3 つの OS のファイルがそろったときに公開され、そのときに `v<version>` タグができます（[docs/releasing.md](docs/releasing.md)）。`scripts/build-release.bat` は、同じファイルをローカルの `.out/release/` に作ります。`kompou-<version>-win-x64.zip`、`-win-x86.zip`、`-win-arm64.zip`（それぞれの CPU 用の `esbuild.exe` 入り）と `SHA256SUMS-windows.txt` です。`node_modules` がなければ `npm ci` を実行し、型チェック、上のビルド、この PC で実行できるテスト、[tools/package-release.ps1](tools/package-release.ps1) を実行します。テストは `--skip-tests` で省略でき、`--install-tests` を付けると、テストパッケージをインストール・アンインストールする [tests/security/tamper.ps1](tests/security/tamper.ps1) も加わります。tools/package-release.ps1 は、ワークフローも使うパッケージングのスクリプトです。何が作られるかは PC によって変わります（たとえば、MSVC の ARM64 ビルドツールがない x64 の PC では ARM64 の zip はできません）。すべての場合は [docs/build.md](docs/build.md#build-environments) にあります。自分の証明書で署名するなら、`scripts/workflow-windows.bat` がビルド、署名、パッケージングを 1 回で行います（ほかのパッケージには `scripts/workflow-macos.sh` と `scripts/workflow-linux.sh`）。証明書とパスワードは、git が無視する `.secrets/workflow.json` に置きます（[docs/build.md](docs/build.md#local-signed-releases)）。

macOS と Linux のビルドは [porting/](porting/README.md) にあり、上の Windows のビルドには手を加えません。ビルドの方法は [docs/platforms.md](docs/platforms.md#building-from-source) にあります。

## ライセンス

- Kompou（ツール、型定義、サンプル）: [MIT](LICENSE)
- スクリプトのカスタムアクションやネイティブアクションを使うパッケージに埋め込まれる、カスタムアクションのホスト DLL（`cahost/`）: [0BSD](cahost/LICENSE)。このため、配布するパッケージに Kompou の著作権表示を載せる必要はありません。DLL に含まれるコード、QuickJS（MIT）と choc（ISC）のライセンスは、DLL の中にリソースとして収めてあります。
- `site/` の製品ページ（デザイン、文章、画像、スタイル、スクリプト）: MIT ライセンスの対象外です。著作権は株式会社COCOTONE に帰属します。[site/LICENSE.txt](site/LICENSE.txt) を参照してください。
- ロゴの文字は、[Inter](https://rsms.me/inter/) SemiBold（[SIL Open Font License 1.1](https://openfontlicense.org)）のアウトラインから描いています。[docs/images/logo/outline-font.py](docs/images/logo/outline-font.py) を参照してください。

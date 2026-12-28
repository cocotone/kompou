# porting/ — macOS / Linux 版

Kompou の macOS / Linux 版のコードとビルドの定義を置く場所です。Windows がファーストクラスで、macOS / Linux は
副次的な対応です。利用者向けの説明は [docs/platforms.md](../docs/platforms.md) に、リリースとテストのワークフローは
[docs/build.md](../docs/build.md) と [docs/releasing.md](../docs/releasing.md) に、どれも英語で書いています。

- [規則](#規則)
- [構成](#構成)
- [ビルドとテスト](#ビルドとテスト)
- [ライセンス文と SBOM](#ライセンス文と-sbom)
- [CLI の Windows との違い](#cli-の-windows-との違い)
- [GUI（macOS）](#guimacos)、[GUI（Linux）](#guilinux)
- [配布物（Phase 7）](#配布物phase-7)
- 段階ごとの記録（日付のときの状態）: [Phase 6](#phase-6-の状態2026-12-10)、[Phase 5](#phase-5-の状態2026-12-09)、
  [Phase 3](#phase-3-の状態2026-12-09)（gnome バックエンドの範囲）、[Phase 2](#phase-2-の状態2026-12-09)（rust バックエンドの
  範囲）、[Phase 1](#phase-1-の状態2026-12-08)
- [互換層の関数](#互換層の関数互換層が大きくなりすぎないための一覧)
- [ルートへの提案](#ルートへの提案)

## 規則

1. **ルート（Windows のコード）を変えない。** src/、cahost/、cmake/、CMakeLists.txt、CMakePresets.json、tests/ の
   CMake、Windows のワークフローは、porting/ のために変えない。macOS / Linux のためのものはすべてここに置く。
2. **ルートを参照して、差分だけを持つ。** ルートのソース、ヘッダー、cmake/Dependencies.cmake（choc の固定）、
   cmake/EmbedFileScript.cmake、版（ルートの CMakeLists.txt の `project(... VERSION ...)`）を参照して使う。
   ルートのファイルを複製しない。
3. **差分の作り方は上にあるものを優先する。**
   1. そのまま: ルートの .cpp を変えずにコンパイルする。Windows の API は Win32 互換層（common/winapi）が受ける。
   2. ヘッダーの置き換え: common/include（と OS ごとの include）を、ルートの src/ より前にインクルードパスに置く。
   3. ファイルの置き換え: 中身の大半が Windows の API との接着であるファイルだけ。ルートと同じ相対パスに置き、ルートの
      ヘッダーの関数をそのまま実装する。元にしたルートのファイルのハッシュを記録する。
   4. ルートへのパッチは使わない。
4. **互換層はルートが使う範囲だけを実装する。** 範囲外の引数にはエラーを返す。「何でも受ける」仮の実装は置かない
   （ルートが新しい API を使ったら、リンクのエラーで気づくようにする）。
5. **ルートを変えたほうがよい点は、下の「ルートへの提案」に書く。** この計画では変えない。
6. **ルートの .gitignore に当たる名前を使わない。** ルートの .gitignore（Visual Studio のひな形）は、どの階層でも
   `Win32/`・`ARM/`・`ARM64/`・`build/`・`bin/` の中身・`obj/`・`out/`・`log/`・`packages/` の中身・`Debug/`・
   `Release/` と、`*.msi`・`*.cab` などを無視する（大文字・小文字を問わない）。Win32 互換層を `winapi/` としたのも
   このため。arm64 用のディレクトリは `aarch64/` などにする。テストに .msi・.cab を置くときは、ビルドの中で作るか、
   `git add -f` で加える。

## 構成

```
porting/
  build.sh         手元で configure・ビルド・テスト（と配布物）を 1 度に（下の「ビルドとテスト」）
  common/          4 つの組み合わせで共有
    cmake/         RootSources.cmake（ルートの .cpp の分類と置き換えの元の記録。OS ごとの置き換えは `macos:`・`linux:`
                   を前に付ける）、Porting.cmake、CheckRoot.cmake、GuiPage.cmake（kompou-gui のページの埋め込み）
    winapi/        Win32 互換層（include/ に windows.h・msi.h・fci.h など、src/ に実装）
    src/           ルートのファイルの置き換え（core/Process.cpp、frontend/Frontend.cpp、msi/Validate.cpp）と、
                   `kompou` の入口（cli/PosixMain.cpp）、kompou-gui の WebView2 の確認の代わり（gui/SystemWebView.h）
    gui/           kompou-gui のページへの追加のうち両方の OS のもの（posix.js。パス、文言、アイコン、フォント）と、
                   アイコンの描画の検査（CheckIcons.cmake）
    include/       ルートのヘッダーの置き換え（今は空）
    data/          Windows で生成した表（LCID、既知のフォルダー、フォントの文字幅（fonts/）、コードページの補正）
    tools/         third-party.mjs（ライセンス文と SBOM を書く）、package.mjs（配布物を作る）
    licenses/      ビルドの中から取れないライセンス文（静的にリンクする musl の COPYRIGHT）
    tests/         porting のテストの定義
    backend/       両方のバックエンドで共有する部分（ハンドル・レコード・最後のエラーの Records.cpp、SQL の解釈の
                   Sql.cpp）
    gnome/         gnome バックエンド（libmsi・libgcab）。src/ に互換層の msi.h・fci.h・コードページの実装、deps/ に
                   依存をビルドするスクリプト（build-deps.sh。版とハッシュ）と msitools への修正（deps/patches/）、
                   bundle.sh（インストールで共有ライブラリを kompou の横に置く）、source-offer.sh（LGPL のソースの
                   添付物）
    rust/          rust バックエンド（msi・cab crate）。kompou-native/ にラッパー crate（C の ABI と手書きのヘッダー）、
                   src/ に互換層の msi.h・fci.h・コードページの実装、patches/msi/ に msi crate への修正、
                   rust-toolchain.toml に Rust の版
  macos/
    common/        macOS の差分。Gui.cmake（kompou-gui.app）、src/gui/ に GUI の Native 層（Native.mm。AppKit）と
                   起動部分（main.cpp）、MessageBoxW（MessageBox.cpp）、gui/ にページへの追加（macos.js。posix.js への
                   設定と ⌘ のショートカット）と Info.plist.in。配布物の署名（sign.sh、
                   replaceable-libraries.entitlements）
    gnome/  rust/  入口（CMakeLists.txt、CMakePresets.json）とバックエンドごとの同梱の手順
  linux/
    common/        Linux の差分。Gui.cmake（kompou-gui。rust だけ）、src/gui/ に GUI の Native 層（Native.cpp。GTK 3・
                   GIO・デスクトップのポータル）と起動部分（main.cpp）、MessageBoxW（MessageBox.cpp）、.ico の PNG
                   （IcoPng.h）、gui/ にページへの追加（linux.js。posix.js への設定）、デスクトップファイル
                   （kompou-gui.desktop）、アイコンを書き出すビルドの道具（IcoPng.cpp）。build-static.sh（Alpine の中で
                   musl の静的な kompou をビルドし、テストして配布物を作る）と check-static.sh（その配布物を Alpine の
                   外で動かす）、check-gui.sh（kompou-gui の入った配布物を、使うシステムで動かす）、
                   sign-rpm.sh（.rpm に GPG で署名する）。どれも CI から
    gnome/  rust/  入口とバックエンドごとの同梱の手順
  phase0/          Phase 0 の確認の道具（一時的なもの。phase0/README.md）
```

## ビルドとテスト

組み合わせごとの入口からビルドします。必要なのは CMake 3.25 以上と C++20 のコンパイラー（macOS は Xcode の clang、
Linux は gcc か clang）、rust の入口では rustup（https://rustup.rs）です。Rust の版は rust/rust-toolchain.toml で
固定していて、rustup がその版とターゲットを入れます。gnome の入口で必要なのは、Python 3 の meson・ninja・pkg-config
（`pip install meson ninja pkgconf` で PATH に）と make・perl・m4 です。

rust の入口は configure のときに msi crate（rust-msi の固定したコミット。SHA-256 を確かめる）を GitHub から
取ってきて rust/patches/msi/ を当て（build/<preset>/_deps/rust-msi-<ハッシュ>/）、ビルドのときに cargo が
crates.io から Cargo.lock の版の crate を取ってきます（`--locked`）。

gnome の入口は configure のときに common/gnome/deps/build-deps.sh で libmsi・libgcab とその依存（GLib・libgsf・
libxml2、GLib のサブプロジェクトの libffi・PCRE2・proxy-libintl）を固定した版のソース（SHA-256 を確かめる）から
build/<preset>/_deps/gnome-<キー>/ にビルドします（数分。キーはスクリプトとパッチと OS・アーキテクチャのハッシュで、
変わったときだけビルドし直す）。`-DKOMPOU_GNOME_DEPS_PREFIX=<dir>` でビルドの外の prefix を使えます（CI はそれを
キャッシュする）。pkg-config はその prefix だけを見て、システムや Homebrew の GLib は使いません。ビルドツリーの
kompou は prefix のライブラリを rpath（Linux は DT_RPATH）で読みます。

```sh
cmake --preset macos-rust -S porting/macos/rust     # macos-gnome、linux-rust、linux-gnome も同じ形
cmake --build build/macos-rust --parallel 8         # 数は CPU の数に合わせる（数なしの --parallel は make の並列数に上限がない）
ctest --test-dir build/macos-rust --output-on-failure
```

porting/build.sh はこの 3 つを 1 度に実行します（`sh porting/build.sh [プリセット] [--cahost-dir <dir>]
[--skip-tests] [--package [--incomplete] [--sign <identity>]]`。既定のプリセットは OS の rust）。node_modules に
esbuild がなければ `npm ci` を実行し、gnome のプリセットで meson・ninja・pkg-config が PATH になければ pip で
build/gnome-tools に入れます。`--cahost-dir` には 3 つの kompou-cahost-<arch>.dll のある
フォルダーを渡し、それを埋め込みます（成果物 cahost の中身。`sh scripts/workflow-macos.sh --fetch-cahosts` が
.secrets/cahost/ に取ってくる）。`--package` は下の「配布物」を .out/porting/ に作ります（macOS は
既定で ad-hoc の署名。Linux は `--deb` で .deb、`--rpm` で .rpm も作る）。

CA ホスト DLL（Windows でビルドするもの）を埋め込むときは、configure に `-DKOMPOU_CAHOST_X64=<dll>`（`_X86`・
`_ARM64` も）を渡します。渡した DLL は、ルートが kompou.exe に埋め込むのと同じ RCDATA の名前で互換層の自分のリソースになり、
`build` がスクリプトのカスタムアクションに使います。CI では cahosts.yml が 3 つとも作り、成果物 cahost に上げます。
埋め込まないビルドは、Windows で CA ホストなしでビルドしたものと同じく、スクリプトのカスタムアクションのある
定義をビルドできません。

`cmake --install build/<preset> --prefix <dir>` で <dir>/bin/kompou に入れます（macOS では <dir>/kompou-gui.app も、
Linux の rust では <dir>/bin/kompou-gui とデスクトップファイル、アイコンも。下の「GUI（macOS）」「GUI（Linux）」）。gnome の入口では、kompou が読む
共有ライブラリ（10 個、macOS の arm64 で約 6.6 MB）を <dir>/lib に置き、prefix への参照をなくします
（gnome/deps/bundle.sh。macOS は install name を `@rpath/<名前>` にして rpath を `@executable_path/../lib`、
書き換えた Mach-O は ad-hoc で署名し直す。Linux は `$ORIGIN/../lib`）。ライブラリは <dir>/lib のものを差し替え
られます（LGPL。macOS は差し替えた後に `codesign --force --sign - <dylib>`）。配布物（Phase 7）はこの形から作ります。

プリセットはそれぞれの入口の CMakePresets.json にあり（`<os>-<backend>` と `<os>-<backend>-debug`。macos/rust には
arm64 と x86_64 のユニバーサルの `macos-universal` も）、ビルドツリーは build/<プリセット>/ です。入口は自分の OS
でしか configure できません（linux/ を macOS で configure すると止まる）。CI は .github/workflows/test.yml で、
手動で起動します（`gh workflow run test.yml --ref <branch>`。レベルは `-f level=minimum`（既定）か `full`、macOS の
ジョブを外すときは `-f macos=false`。docs/build.md の「Tests」）。minimum では linux-rust（x64）と macos-rust を
ビルドして `ctest -L minimum` を回します（tests/minimum-tests.txt）。full で回すのは、4 つの組み合わせ（macOS の rust は
ユニバーサル、Linux の rust は x64 と arm64）の全テストと、Linux の配布物になる musl での静的リンク（x64 と arm64。
Alpine の中でビルド・テストして配布物を作るのは linux/common/build-static.sh、それを Alpine の外のランナーの Ubuntu
で展開して動かすのは linux/common/check-static.sh。.msi のほか、macOS の .pkg と .dmg もビルドする）です。
macOS と Linux のジョブは、CA ホストを待たずにビルドを始め、.github/workflows/cahosts.yml が Windows で作った CA ホストが
届いてから埋め込んでビルドし直します（埋め込む部分だけがビルドし直される）。手元では `sh scripts/test.sh` で同じことを
します（CA ホストは `--cahost-dir` か .secrets/cahost/）。
cahosts.yml は、互換層が Windows から取る表（common/data/）を Windows で作り、コミットした表と比べます
（違えば失敗。カルチャーの lcid.tsv、ターゲット環境のプロファイルの既知のフォルダーの known-folders.tsv、
`preview` のフォントの文字幅の fonts/*.txt。文字幅の表は GDI で 7000 万回測るので数十分かかり、手で起動して
`font-tables` を選んだときだけ作り直す: `gh workflow run test.yml --ref <branch> -f level=full -f font-tables=true`）。
test.yml の full の porting-windows のジョブは、互換層の PE のコード（winapi/src/Pe.cpp）を MSVC でもビルドして本物の API と比べます
（common/tests/windows/pe_compare.cpp。CA ホスト DLL とシステムの DLL で、リソースの読み取り、`UpdateResourceW`
との書き込みの一致、version、チェックサム、エラーの番号）。SDDL の変換（winapi/src/Sddl.cpp）も同じように比べます
（common/tests/windows/sddl_compare.cpp。両方が成功して同じ意味の記述子になるか、両方が同じエラーで失敗するか）。
フォントの文字幅の表については、互換層の読み取り（winapi/src/FontTable.cpp）を MSVC でもビルドし、ダイアログの文言
（common/tests/windows/gdi-strings.txt）を本物の GDI と表で測って、文字ごとの位置が同じかを比べます
（common/tests/windows/gdi_compare.cpp。作り直さないときはコミットした表で。表の幅にフォントのカーニングペアを当てると
GDI と同じになる違いは、既知の違いとして数える）。作った表は成果物 windows-tables に、CA ホスト DLL は成果物 cahost に
上がるので、表を足すときや Windows が変わったときはそこから common/data/ に入れます（成果物の
tables/lcid.tsv を porting/common/data/lcid.tsv に、tables/fonts/ を porting/common/data/fonts/ に置く）。表がないビルドでは、カルチャーを引く関数が未実装として
失敗し（定義に `product.codepage` と `product.language` を書けば通る）、ルートの単体テストの
`cultures_from_windows_locales` は失敗してよいものになります。

OS とバックエンドをまたぐテスト（クロステスト）も test.yml で、どちらのレベルでも回ります（scripts/test/cross.mjs。
各ビルドが「生産者」として .out/cross/<名前>/ に出力し、各 OS の「消費者」がそれを読んで、生産者×消費者のマトリクスに
まとめる。docs/build.md の「The cross test」）。Windows の kompou.exe（3 つの CA ホストを埋め込んだもの）と porting の各入口
（cahosts.yml の CA ホストとサンプルのプログラムを使う）で、ルートの CI がビルドする全定義（docs/samples、
tests/integration、docs/cookbook、examples、tests/platforms の x64・x86・arm64）をビルドし、
common/tests/cross/build-all.mjs と compare.mjs で比べるのは、定義を変換した表（`--dump-tables`）、書いた
.msi を同じ kompou で読み戻したもの（`dump --all`）、Windows の .msi を macOS / Linux で読んだもの、macOS / Linux の
.msi を msi.dll で読んだもの、macOS の .pkg と .dmg のバイト列です。さらに Windows で macOS / Linux の .msi を ICE 検証し
（Windows の .msi と同じ結果か）、いくつかをインストールして削除します（tests/smoke/roundtrip-all.ps1 -Level cross）。`preview` では、Windows でビルドした
examples/ui-showcase の .msi を、Windows の kompou.exe と porting の各入口で 96 DPI と 144 DPI で描き、SVG を
比べます（common/tests/cross/preview.mjs。埋め込んだ画像は PNG のバイト列でなく画素で比べる）。full では porting の各入口で、各 .msi の `import` から
ビルドし直して同じ .msi になることも確かめます（ルートの tests/import-roundtrip.cmake）。チェックアウトは LF にそろえます（ペイロードの
テキストのバイト列を同じにする）。認める差分は common/tests/cross/known-differences.txt に理由とともに書きます
（今は LZX を使う keys-product の 2 行だけ）。手元では `sh scripts/test.sh produce check` で同じことをするほか、2 つの入口の出力どうしを同じ
スクリプトで比べられます。

```sh
node porting/common/tests/cross/build-all.mjs --kompou build/macos-rust/kompou --out /tmp/cross-rust
node porting/common/tests/cross/build-all.mjs --kompou build/macos-gnome/kompou --out /tmp/cross-gnome
node porting/common/tests/cross/compare.mjs /tmp/cross-rust /tmp/cross-gnome --kind dump
# 相手の .msi を読む: build-all.mjs --kompou build/macos-gnome/kompou --read /tmp/cross-rust --out /tmp/gnome-reads-rust
```

test.yml の macOS のジョブは `-f macos=false` のときは走りません。macOS の 3 つのプリセット（macos-rust、
macos-universal、macos-gnome）は、push の前に Mac でビルドしてテストを回します。

テスト（common/tests/）は次のとおりです。

| テスト | 中身 |
|---|---|
| porting.check-root | CheckRoot.cmake を厳格に（置き換えの元が変わっていれば失敗） |
| porting.check-root-selftest | CheckRoot.cmake 自身のテスト（作った小さなルートで、ハッシュの一致・変化・分類の漏れ） |
| porting.pe | PE のリソース（pe_tests.cpp）。テストが組み立てた DLL（MSVC の並び: .text・.rsrc・.reloc）で、`UpdateResourceW` での書き込み（.reloc の移動、ヘッダーの更新）、`LoadLibraryExW` + `FindResourceW`、version 情報、範囲外の形（署名つき、.rsrc の後ろに .reloc 以外、最後の節の後ろのデータ）での失敗、自分のリソース。ルートの単体テストが読む version つきの DLL も書く |
| porting.locale | LCID の関数（locale_tests.cpp）。common/data/lcid.tsv の全行を、Localization.cpp と同じ呼び方で表と比べ、大文字・小文字、バッファー、フラグ、未知の名前を確かめる。表があるビルドだけ |
| porting.sddl | SDDL の変換（sddl_tests.cpp）。ルートのサンプルとテストの SDDL を、記述子のバイト列（ヘッダー、ACL、ACE、SID）で確かめ、O:・G:・D:・S: とそのフラグ、オブジェクトの ACE、失敗とエラーの番号（`Users` のような別名でない名前、ドメインやマシンの別名、条件つきの ACE）を確かめる |
| porting.process | core/Process.cpp の置き換えのテスト（process_tests.cpp）。プロセスの起動と出力・終了コード、子プロセスだけに渡す環境変数（署名ツールの秘密情報）、PATH の検索、自分の場所 |
| porting.winapi | 互換層のテスト（winapi_tests.cpp。Windows の API の振る舞いを書いたもので、Windows でも本物の API に対してビルドできる形）。WIC は Preview.cpp と同じ呼び方で 1・8・16・24・32 ビットの .bmp を PNG にし、PNG を読み戻して画素を比べる |
| porting.gdi | GDI（gdi_tests.cpp）。表の形式を小さな表（fixtures/font-table.txt）で確かめ、ビルドに入った表（common/data/fonts/）があれば、各フォント・スタイル・大きさで `GetTextMetricsW`・`GetTextExtentExPointW` が表のとおりか、ハンドル、表のないフォントの代用、範囲外の大きさ、範囲外の引数を確かめる。表がなければ `CreateCompatibleDC` がそう言って失敗すること |
| unit | ルートの tests/unit_tests.cpp。まだ通らないものは unit-expected-failures.txt に、通るようにする段階と一緒に書く（リストにないものが失敗しても、リストにあるものが通っても失敗） |
| porting.backend | バックエンドのテスト（backend_tests.cpp。両方のバックエンドで同じテスト）。ルートの `buildMsi`・`readSnapshot`・`buildCabinet`・`extractFromCabinet` を通したものと、msi.h・fci.h・コードページの API を直接呼ぶもの。期待する値は msi.dll・cabinet.dll の振る舞い |
| porting.rust.cargo-test | ラッパー crate（kompou-native）の `cargo test`（rust だけ） |
| porting.gui-icons | GUI のページ（ルートの src/gui/web）が使うアイコンのフォントの文字に、common/gui/posix.js の描画が全部あるか。kompou-gui をビルドするときだけ（macOS と、Linux の rust） |
| porting.third-party | ライセンス文と SBOM を書く（下の「ライセンス文と SBOM」）。ライセンス文のない部品や、許容型でないライセンスがあれば失敗。Node.js がなければ足さない |
| cli.* | `--version`、`--help`、`guid`、`init`、`targets` |
| cli.package | .json の定義（esbuild が要らない）から `build`、その .msi の `dump`・`diff`・`import`、`validate`（KOMPOU5003）、LZX（KOMPOU4004）、コードページの補正（KOMPOU3001）、2 つのプロファイルでの `inspect`（`--target`。未知の名前は終了コード 2）（CliPackage.cmake） |
| porting.install | `cmake --install` で一時的なフォルダーに入れ、入れた kompou で cli.package を回す（Install.cmake）。gnome では、入れた kompou がライブラリを <dir>/lib から読み、ビルドの prefix から何も読まないことも確かめる。kompou-gui があれば、macOS では kompou-gui.app の中身・署名・ライブラリの参照を、Linux では kompou-gui のライブラリが全部見つかり WebKitGTK 4.1 を読むこと、デスクトップファイル（`desktop-file-validate` があればそれも）、6 つの大きさのアイコンが PNG であることを確かめる（ウィンドウは開かない） |
| cli.options | 全コマンドの `--help` と、知らないオプション・余分な引数・値の過不足が終了コード 2 になり、何も書かないこと（ルートの tests/CliOptions.cmake） |
| cli.init-targets | `init` のひな形（ルートの tests/CliInit.cmake）。1 つの installer.ts から msi・pkg・dmg（Linux のターゲットがあるビルドでは deb・rpm も）をビルドし、`--target` で 1 つだけの定義も作る。型チェックと、この OS に合った「next:」の表示も確かめる。ルートで `npm ci` をしてあるときだけ足す |
| cli.typescript | TypeScript の定義の `build`（CliTypeScript.cmake）。定義のフォルダーの node_modules から esbuild を見つけて起動し、`importRegFile` で UTF-16LE・UTF-8 の .reg を読む。Shift_JIS の .reg は KOMPOU0202、TypeScript の誤りは esbuild の出力つきの KOMPOU0201。ルートで `npm ci` をしてあるときだけ足す |
| init.practice | `init --practice` で書いた定義のビルド（ルートの tests/CliPractice.cmake） |
| porting.examples-build-all | 配布物の examples/build-all.sh で全部の例をビルドする。x64 の CA ホストを埋め込んだビルドだけ |
| extras.tart-e2e | extras/tart-e2e のスクリプトの構文と、VM を起動する前の入力の検査。Mac だけ |
| release.targets・source.line-ends・practices.check・gui.completion・gui.build | ルートと同じテスト（docs/build.md の「Tests」） |
| macos.not-built-pkg | KOMPOU_MACOS_TARGETS なしのビルドで、`--target pkg` が KOMPOU0005 で止まる |
| macos.*・init.practice-macos | `.pkg` と `.dmg` の `build`。KOMPOU_MACOS_TARGETS のビルドだけ。ルートと同じテスト（tests/macos/PkgTests.cmake をルートの tests/CMakeLists.txt とここの両方が読む）、`.pkg` と `.dmg` を読む処理の macos.readers（KOMPOU_MACOS_IMPORT のビルドだけ。ルートの tests/reader_tests.cpp。作ったファイルと壊したファイルを読む。`npm ci` は要らない。`kompou import` に細工したパッケージを渡すテストも含む）と、ここだけの macos.uninstall-script（アンインストーラーのスクリプトを、pkgutil の代わりを置いて実行する。bsdtar があるときだけ）。`.dmg` を 7-Zip で読み戻すのはルートの方だけ。多くは `npm ci` をしてあるときだけ足す |
| import.pkg-*・import.dmg-* | `kompou import`。テスト用の定義からビルドした `.pkg` と `.dmg` を取り込み、もう一度ビルドしてバイト列が同じか（ルートと同じ tests/macos/ImportRoundtrip.cmake）。`-DKOMPOU_MACOS_IMPORT=ON` のビルドで、`npm ci` をしてあるときだけ足す。`.pkg` の `kompou diff` の diff.pkg も同じ |
| macos.not-built-import・macos.not-built-import-dmg・macos.not-built-diff | KOMPOU_MACOS_IMPORT なしのビルド（既定。`.pkg` と `.dmg` の取り込みは Experimental）で、`.pkg`・`.dmg` の `kompou import` と `.pkg` の `kompou diff` が KOMPOU0005 で止まる（ルートの tests/macos/ImportTests.cmake） |
| macos.import-separation | `.pkg` と `.dmg` を読むコードが、ほかの処理から離れていること（ルートの tests/macos/ImportSeparation.cmake）。KOMPOU_MACOS_IMPORT なしのビルドには、そのコードが入っていないこと |
| import.deb-*・import.rpm-* | `.deb` と `.rpm` の `kompou import`。テスト用の定義と examples からビルドしたパッケージを取り込み、もう一度ビルドしてバイト列が同じか（ルートと同じ tests/macos/ImportRoundtrip.cmake）。import.deb-other と import.rpm-other は、ほかのツールの形式で組み立てたパッケージを取り込んでビルドし、定義とファイルが同じか（ルートの tests/linux/ImportOther.cmake）。`-DKOMPOU_LINUX_TARGETS=ON` のビルドで、`npm ci` をしてあるときだけ足す |
| linux.readers | `.deb` と `.rpm` を読む処理と `kompou import`・`kompou diff` に、細工したパッケージと壊したパッケージを渡す（ルートの tests/linux_reader_tests.cpp）。`-DKOMPOU_LINUX_TARGETS=ON` のビルドだけ。`npm ci` は要らない |
| linux.separation | `.deb` と `.rpm` を読み書きするコードが、ほかのパッケージの処理から離れていること（ルートの tests/linux/Separation.cmake）。KOMPOU_LINUX_TARGETS なしのビルドには、そのコードが入っていないこと |
| linux.not-built-* | KOMPOU_LINUX_TARGETS なしのビルド（既定。Linux のターゲットは Experimental）で、`--target deb`・`--target rpm`・`sign --stage rpm` と、`.deb`・`.rpm` の `kompou import`・`kompou diff` が KOMPOU0005 で止まる |
| linux.*・diff.linux・init.practice-linux | `.deb` と `.rpm` の `build` と `kompou diff`。`-DKOMPOU_LINUX_TARGETS=ON` のビルドだけ。ルートと同じテスト（tests/linux/LinuxTests.cmake をルートの tests/CMakeLists.txt とここの両方が読む）。バイト列はどの OS でも同じはずなので、ハッシュを固定している。`npm ci` をしてあるときだけ足す |
| sign.* | 署名。sign.unit（ルートの tests/sign_tests.cpp）と、KOMPOU_MACOS_TARGETS のビルドでは macOS のパッケージの署名（ルートと同じ tests/macos/SignTests.cmake）。sign.pkg-apple は `codesign` を使うので Mac だけ |

## ライセンス文と SBOM

kompou に入っているもののライセンス文と SBOM（SPDX 2.3）を、ビルドしたものから書きます。ルートの
tools/make-sbom.mjs（Windows のリリース用）と同じ形で、Node.js が要ります。

```sh
cmake --build build/macos-rust --target kompou_third_party
# build/macos-rust/third-party/licenses/（README.txt が一覧）と sbom.spdx.json
```

- configure のときに common/cmake/ThirdParty.cmake が build/<プリセット>/third-party/manifest.json（何が入っているか、
  版・ハッシュ・ライセンス文をどこから取るか）を書き、common/tools/third-party.mjs がそれを読む。
- 入るもの: kompou（ルートの LICENSE）、choc と QuickJS、KOMPOU_MACOS_TARGETS か KOMPOU_LINUX_TARGETS のビルドでは miniz（ルートの third_party/licenses と cmake/Dependencies.cmake の
  固定）、KOMPOU_LINUX_TARGETS のビルドでは XZ Embedded と zstd の展開の部分（同じ固定）、KOMPOU_MACOS_TARGETS のビルドでは src/dmg、src/pkg の Unicode のデータ（third_party/licenses/Unicode.txt）。kompou-gui を `--binary` に渡したときは、そのコードエディターの CodeMirror の npm パッケージ（ルートの
  tools/codemirror-packages.mjs が src/gui/web/codemirror.js の一覧と package-lock.json から挙げる。ライセンス文は
  third_party/licenses/CodeMirror.txt）と、補完の TypeScript（typescript.js、third_party/licenses/TypeScript.txt）。rust の入口では、ターゲットごとの `cargo metadata --filter-platform` からリンクされる crate（normal の依存
  だけ）を、各 crate のライセンスのファイルと Cargo.lock のチェックサムとともに入れる。msi crate は固定したコミットと
  パッチの一覧。Rust の標準ライブラリはツールチェーンの COPYRIGHT-library.html とライセンス文。
- gnome の入口では、kompou が動的にリンクするライブラリ（libmsi・libgcab・GLib・libgsf・libxml2・libffi・
  proxy-libintl）と GLib の中の PCRE2 を、prefix の share/kompou-third-party/（build-deps.sh が書く components.tsv
  とライセンス文）から入れる。SBOM の関係は `DYNAMIC_LINK`（PCRE2 は GLib の `CONTAINS`）。prefix に、どの部品
  にも当たらない共有ライブラリがあれば失敗する。
- LGPL のソースの添付物: `cmake --build build/<preset> --target kompou_gnome_sources` で
  build/<preset>/kompou-gnome-sources.tar.gz（ソースのアーカイブ、Meson の wrap のパッチ、build-deps.sh、
  msitools へのパッチ。gnome/deps/source-offer.sh が SHA-256 を確かめて詰める）。配布物に添える（Phase 7）。
- C / C++ のランタイムは静的にリンクしたとき（musl のビルド）だけ入る。musl は common/licenses/musl-<版>.txt
  （ビルドした musl の版のものがなければ失敗する）。GCC の libstdc++ と libgcc は SBOM にだけ載せる（GCC Runtime
  Library Exception 3.1 で、kompou に条件は付かない）。動的にリンクするランタイム（macOS の libc++、glibc など）は
  システムのもので、配布物に入らないので載せない。
- 許容型のライセンス（MIT、Apache-2.0、BSD-2-Clause、BSD-3-Clause、ISC、Zlib、0BSD、Unlicense、BSL-1.0、
  Unicode-3.0、CC0-1.0。例外は `Apache-2.0 WITH LLVM-exception` と `BSD-3-Clause WITH PCRE2-exception`）だけで
  満たせる式でなければ失敗する（`A OR B` はどちらか、`A AND B` は両方）。LGPL（LGPL-2.0-or-later・LGPL-2.1-only・
  LGPL-2.1-or-later）は、gnome の動的にリンクするライブラリにだけ認める（kompou に入るコードには認めない）。
- CA ホスト DLL は埋め込んだとき（`-DKOMPOU_CAHOST_<ARCH>`）に入る（ルートの cahost/LICENSE。0BSD。manifest.json に
  埋め込んだ DLL の SHA-256 を書く）。esbuild は配布物を作るとき（下の「配布物」）に `--esbuild` と
  `--esbuild-package` で足す（ルートの package-lock.json の版と integrity、node_modules/esbuild/LICENSE.md）。
  `--binary` は複数渡せ（kompou と kompou-gui）、`--out` の下のファイルは SBOM でそこからの相対パスになる。

## CLI の Windows との違い

ルートのファイルの置き換え（common/src/）によって、振る舞いが Windows と違うところです。利用者向けにはルートの
docs/platforms.md に英語で書いています（ここを変えたら、そちらも直す）。

- **esbuild の探し方**（frontend/Frontend.cpp）: 順番はルートと同じで、名前がその OS のもの。`--esbuild`、
  `KOMPOU_ESBUILD`、定義のフォルダーとその上の `node_modules/@esbuild/<os>-<arch>/bin/esbuild`（macOS の arm64 は
  `darwin-arm64`、次に Rosetta で動く `darwin-x64`。Linux は `linux-x64` か `linux-arm64`）、kompou と同じフォルダーの
  `esbuild`、kompou のフォルダーとその上の `node_modules`、`PATH` の `esbuild`。
- **コード署名**（src/sign。docs/signing.md）: そのまま使う。署名ツールは、ルートと同じくシェルを通さずに引数の
  配列で起動する（core/Process.cpp の置き換えの `runProcess`。秘密情報は子プロセスの環境変数だけに渡す）。jsign と
  command の署名ツールは使える。signtool は Windows だけなので KOMPOU0407 になる。`kompou build --signing` は外部の CAB を
  書き出す前のデータベースに MsiDigitalSignature として記録するので、Windows と同じに動く。`kompou sign --stage msi`
  は、できあがったパッケージを MSIDBOPEN_TRANSACT で開いて書き換える必要があるが、移植層の MSI は読み取り専用か
  新規作成でしか開けないので KOMPOU0420 になる（その段は Windows で実行するか、`signing.verifyExternalCabinets: false`
  にする）。osslsigncode は入力と同じファイルに書けないので、command で使うときは `-out` に書いてから
  元のファイルに移すまでをスクリプトにする。
- **`importRegFile` の .reg**（frontend/Frontend.cpp）: UTF-16LE（BOM あり。regedit の書き出し）と UTF-8 だけ。
  ルートはそれ以外を Windows の ANSI のコードページ（REGEDIT4 のファイル）で読むが、macOS / Linux にはそれがない
  ので、エラーにする（UTF-8 で保存し直すように書く）。
- **`env()`**（frontend/Frontend.cpp）: 環境変数の名前は大文字・小文字を区別する（Windows はしない）。空の値は
  Windows と同じく未定義。
- プロセスがシグナルで終わったときの終了コードは、シェルと同じく 128 + シグナルの番号。
- **`validate` と `build --validate`**（msi/Validate.cpp）: ICE 検証は Windows Installer のエンジン（msi.dll）で
  darice.cub のカスタムアクションを動かすので、macOS / Linux ではできない。知らせずに飛ばすと検証したつもりになるので、
  KOMPOU5003 のエラーにする（`build --validate` は .msi を書いたうえで終了コード 1）。`--validate` を外して
  ビルドし、Windows のジョブで `kompou validate` を実行する。書く前の `_Validation` による検査と lint は、どの OS
  でも動く。
- **`media.compression: "lzx"`**（バックエンドの FCI）: rust バックエンド（cab crate）も gnome バックエンド（libgcab）も
  LZX で書けない。ビルドはルートの KOMPOU4004（CAB にファイルを足せない、不明な圧縮の種類）で止まり、その前に
  バックエンドが標準エラーに `"mszip"` か `"none"` を使うように 1 行書く。読む（`dump`・`import` など）のは LZX でも
  できる。
- **コードページ**（互換層の Text.cpp）: 変換器（rust は encoding_rs、gnome は iconv）が表せて Windows が表せない
  文字があると、Windows と同じく KOMPOU3001 で止まる（下の「rust バックエンドの範囲」「gnome バックエンドの範囲」）。
- **`inspect` のシステムの情報**（互換層の System.cpp）: 動いている OS ではなく、ターゲット環境の
  プロファイルから答える。`kompou inspect --target <名前>`（`--target=<名前>` も。`inspect` のどの引数の位置でもよく、
  main がルートに渡す前に取り除く。ほかのコマンドの `--target` はルートのもので、そのまま渡す）で
  選び、既定は `win11-x64`。プロファイルは `win11-x64` と `win11-arm64` で、どちらも Windows 11
  （10.0.26100、ワークステーション）、言語 0x0409（en-US）、ユーザー名 `User`、コンピューター名はプロファイルの
  名前の大文字（`WIN11-X64` など。レポートを見てどのプロファイルで解いたかわかるように）。既知のフォルダー
  （`ProgramFilesFolder`・`SystemFolder`・`AppDataFolder` など）は common/data/known-folders.tsv（Windows で
  `SHGetKnownFolderPath` から作り、ユーザーのフォルダーを `C:\Users\User` にした表）。未知のプロファイルは
  終了コード 2。Windows の kompou.exe は動いている Windows から答えるので、同じ .msi でもレポートの環境の部分は
  違う。`TempFolder` だけは、ルートがほかでも使う `GetTempPathW`（本物の一時フォルダー）から来るので、ホストの
  一時フォルダーに `\` を足したものになる。
- **`preview` とビルドのダイアログの検査（KOMPOU1222）の文字幅**（互換層の Gdi.cpp）: フォントを持たず、Windows で
  GDI が答えた文字幅と文字の高さの表（common/data/fonts/。common/tools/gen-font-widths.cpp が CI の Windows（英語）で
  作る）から答える。表があるフォントは Tahoma、MS UI Gothic、Segoe UI、MS Sans Serif で、大きさは 6〜72 px
  （8 pt から 13 pt の文字を 192 DPI まで含む）、標準・太字・斜体・太字の斜体。フォントにない文字はその Windows
  のフォントリンクで測った幅になる。表で答えられないところは近い値で測って標準エラーに 1 度書く。対象は、表のない
  フォント（日本語の名前は MS UI Gothic、それ以外は Tahoma で測る）、範囲外の大きさ（一番近い大きさから比で
  広げる。`preview --dpi` の大きい値）、U+FFFF より上の文字（U+1F600 か U+20000 の幅）。文の幅は文字ごとに測った幅を
  足して出すので、Windows が文字をつなげて形を変える文字（アラビア文字、ヘブライ文字、タイ文字、インドの文字）では
  改行の位置が違うことがある。日本語と英字が混ざった文の一部では、Windows はフォントのカーニングペアを当てる
  （Segoe UI の太字の 32・35 px で "xe" の `x` が 1 px 狭くなる）が、表はペアを持たないので、そこを 1 px 広く測る。
  gdi_compare では、ペアで幅が変わるはずの文のうち、英字だけの 2490 件では Windows も当てず、混ざった 16 件では
  4 件で当てた。表のないビルドはルートの見積もり（Preview.cpp の、GDI がないときの幅）で測り、
  そのことを標準エラーに書く。
- **`preview` の画像**（互換層の Wic.cpp）: .bmp（ヘッダーは core と info〜V5、1・4・8・16・24・32 ビット、
  BI_RGB と BI_BITFIELDS）を、WIC と同じ画素の PNG にする（PNG のバイト列は WIC と違う）。それ以外の画像
  （アイコン、PNG、JPEG、RLE の .bmp）は、Windows では PNG になるが、ここではルートが WIC の失敗のときにするとおり
  元のバイト列のまま埋め込み、標準エラーに 1 度書く。

porting で足した診断コードは次のとおりです（ルートの docs/diagnostics.md には表の行でなく文で書いている。ルートの
diagnostics.coverage が、表の行にはルートのコードが出すものだけを認めるため）。

| コード | 重さ | 意味 |
|---|---|---|
| `KOMPOU5003` | error | ICE 検証には Windows Installer が要る（macOS / Linux では `validate` と `build --validate` が止まる） |

## GUI（macOS）

ルートの kompou-gui（Editor と Previewer。src/gui/）を、Windows の WebView2 の代わりに WKWebView（choc::ui::WebView
が macOS で使うもの）で動かします。ビルドの kompou-gui.app（`KOMPOU_BUILD_GUI=OFF` で外す）は、ルートの
gui/GuiApp.cpp（そのまま）と src/gui/web/ のページに、macos/common/ の Native 層と起動部分を足したものです。
ページへの追加は、app.js の後ろに macos.js（設定と ⌘ のショートカット）と common/gui/posix.js（Linux と共通の
変換）を足して埋め込みます（common/cmake/GuiPage.cmake）。
アイコンはルートの src/res/kompou.ico から sips で作ります。`cmake --install` は kompou-gui.app を <dir> に置き、
gnome の入口では共有ライブラリを Contents/Frameworks に入れ（rpath は `@executable_path/../Frameworks`）、
バンドルを ad-hoc で署名します（Developer ID の署名と公証は Phase 7）。テストでは porting.install が、入れた
バンドルの中身、署名、ライブラリの参照を確かめます（ウィンドウは開かない）。

```sh
open build/macos-rust/kompou-gui.app --args "$PWD/examples/hello/installer.ts"
```

Windows との違いは次のとおりです。

- **パスの書き方**: ページ（app.js など）はパスを `\` でつなぎ、ドライブの文字を見るので、ページの中では POSIX の
  パスの `/` を `\` にした形で持ち、ホストとの間で変換する（common/gui/posix.js。Linux と共通）。画面に出すプロジェクトのパスは `/` に
  戻す。調べた .msi の中のパス（`C:\Program Files\...`）は Windows のパスのまま。
- **ショートカット**: ページのショートカット（1、2、O、Shift+O、S、B）は Ctrl の代わりに ⌘。コピー・貼り付け・
  元に戻すはアプリケーションのメニュー（Edit）から。画面の言葉は Explorer を Finder に、Ctrl+ を ⌘ にし、
  プログラムの名前の .exe を外す。
- **メニューバー**: Native.mm の `installApplicationMenu` が作る。About Kompou、Check for Updates… と Help の項目は、
  ページのヘルプメニュー（app.js の `help.commands`）と同じもので、`App::command` がページに送る。choc は
  NSApplication をウィンドウと一緒に作るので、メニューを付ける前に `sharedApplication` を呼ぶ（呼ばないと `NSApp` が
  nil で、メニューバーが付かない）。
- **アイコン**: ページはアイコンを Windows のフォント（Segoe Fluent Icons）の文字で描くが、macOS にはないので
  □ になる。common/gui/posix.js がページの使う文字ごとに 16 px の線画の SVG を持ち、`.icon` の要素の中身をそれに替え、
  スタイルシートの `::before` の文字は SVG のマスクに替える（色は文字の色）。ページが新しい文字を使うと、
  porting.gui-icons（common/gui/CheckIcons.cmake）が描画のない文字を挙げて失敗する（ページ自身のファイルだけ。
  codemirror.js と typescript.js はアイコンのフォントを使わないので見ない）。
- **フォント**: ページ（style.css）は Windows のフォント（Segoe UI、Cascadia Mono など）しか挙げないので、そのままでは
  コードが BIZ UDゴシック、画面の文字が Helvetica になる。gui/macos.js の設定で、posix.js がルートの要素の `--sans`・`--display` を
  システムフォント（`-apple-system`、日本語はヒラギノ角ゴ）に、`--mono` を `ui-monospace`（SF Mono）・Menlo に替える。
- **コードエディター**: ルートのページのエディターは CodeMirror 6（src/gui/web/codemirror.js、2026-12-09 から）。
  macOS では CodeMirror が ⌘ を自分のキー（⌘F、⌘Z など）に使い、Ctrl+O・Ctrl+B などを Emacs 風の移動に使う。
  そのため gui/macos.js は ⌘O などを Ctrl に読み替えたキーを、押された要素でなく document に送る（ページは
  document で受ける）。
- **補完**: ルートのページのもの（completion.js、completion-worker.js、typescript.js）をそのまま埋め込む。Worker は
  Blob から起動するので、WKWebView と WebKitGTK が choc の独自スキームから Worker を読めるかどうかに左右されない。
  Ctrl+Space は入力ソースの切り替えに使われることがあるので、macOS では Option+I でも一覧が開く（CodeMirror の既定のキー）。
- **外のアプリケーション**: 「Explorer で表示」は Finder でファイルを選んで開く。エディターで開くのは VS Code の
  `code -g`（PATH か Visual Studio Code.app の中のもの）、なければ既定のテキストエディター（行は渡らない）。
  ファイルや URL を開くのは既定のアプリケーション（NSWorkspace）。
- **ウィンドウ**: アイコンはウィンドウでなく Dock とアプリケーションの切り替えに出る（バンドルのアイコン）。
  ダークモードとタイトルバーの色はウィンドウの外観と背景で、アクセントの色は macOS のアクセントの色と、それに白と
  黒を混ぜたもの。
- **開き方**: 定義のファイルは引数（`open --args` かターミナル）かウィンドウへのドロップ、ファイルのダイアログで
  渡す。Finder の「このアプリケーションで開く」と Dock へのドロップは、まだ受けない（Info.plist に文書の種類が
  ない）。
- **起動の失敗**: Windows の WebView2 の Runtime の確認（ない、古い）は、macOS では WKWebView がいつもあるので
  通る（common/src/gui/SystemWebView.h）。動くのは macOS 11.0 以上。rust の入口が `CMAKE_OSX_DEPLOYMENT_TARGET` の既定を 11.0
  にし（cargo には `MACOSX_DEPLOYMENT_TARGET` で渡る）、Info.plist の `LSMinimumSystemVersion` もそれにする。
  11.0 は Apple silicon の最初の版で、ファイルのダイアログの UTType が使える最初の版。gnome の入口は既定のまま
  （ビルドした Mac の版。配布しないので）。

## GUI（Linux）

ルートの kompou-gui を、WebKitGTK（choc::ui::WebView が Linux で使うもの。GTK 3 と webkit2gtk-4.1）で動かします。
WebKitGTK はディストリビューションのパッケージの共有ライブラリにリンクし、同梱しません。macOS の WKWebView と
Windows の WebView2 と同じく OS のものを使う形で、WebKitGTK の修正は OS の更新で届きます（2026-12-10 に
決めた）。そのため動かすには GTK 3 と WebKitGTK 4.1 のパッケージが要ります（Debian / Ubuntu は
libwebkit2gtk-4.1-0 で Ubuntu 22.04・Debian 12 以降、Fedora は webkit2gtk4.1）。

- ビルドするのは rust の入口だけ。gnome バックエンドは自分の GLib を持ち、GTK が読む OS の GLib と同じプロセスに
  2 つ入るので、linux-gnome では kompou-gui を作らない（Porting.cmake）。musl の静的なビルド（build-static.sh）も
  OS の共有ライブラリを読めないので `-DKOMPOU_BUILD_GUI=OFF`。
- ビルドに要るもの: GTK 3 と WebKitGTK 4.1 の開発ファイル（Debian / Ubuntu は `libgtk-3-dev libwebkit2gtk-4.1-dev`、
  Fedora は `gtk3-devel webkit2gtk4.1-devel`）。なければ configure がそう言って止まる（`-DKOMPOU_BUILD_GUI=OFF` で
  kompou だけ）。build.sh は見つからなければ警告して GUI を外す（`--no-gui` でも外せる）。
- `cmake --install` は <dir>/bin/kompou-gui、<dir>/share/applications/kompou-gui.desktop、
  <dir>/share/icons/hicolor/<大きさ>/apps/kompou-gui.png（16・24・32・48・64・256。ルートの src/res/kompou.ico の中の
  PNG を、ビルドの道具 kompou_ico_png が書き出す）を置く。<dir> を `~/.local` か `/usr/local` にすると、デスクトップの
  アプリケーションの一覧に出て、.msi を開くアプリケーションの候補になる。

```sh
build/linux-rust/kompou-gui examples/hello/installer.ts
```

Windows・macOS との違いは次のとおりです。

- **パス・アイコン・フォント**: macOS と同じく common/gui/posix.js が変換する。設定は gui/linux.js で、フォントは
  デスクトップのもの（`system-ui`。GNOME は Cantarell、Ubuntu は Ubuntu）と Noto Sans CJK JP、コードは Cascadia Mono
  があればそれ、なければ DejaVu Sans Mono など。画面に出すプロジェクトのパス（/home、/tmp、/mnt など）は `/` に戻す。
- **ショートカット**: Windows と同じ Ctrl。画面の言葉は「Show in Explorer」を「Show in Folder」にし（ファイル
  マネージャーはデスクトップごとに違うので、Chromium・Firefox の Linux の言い方）、プログラムの名前の .exe を外す。
- **外のアプリケーション**: 「Show in Folder」は D-Bus の org.freedesktop.FileManager1.ShowItems でファイルを選んで
  開く（GNOME の Files、Dolphin、Nemo など）。答えるファイルマネージャーがなければ、フォルダーを既定のアプリケー
  ションで開く。エディターで開くのは VS Code の `code -g`（PATH）、なければ text/plain の既定のアプリケーション
  （行は渡らない）、それもなければ xdg-open。ファイルや URL を開くのは GIO の既定のアプリケーション（だめなら
  xdg-open）。ファイルのダイアログは GtkFileChooserNative（ポータルがあればデスクトップのダイアログ）。
- **ウィンドウ**: プログラムの名前を kompou-gui にし（`g_set_prgname`）、X11 のウィンドウのクラスと Wayland の
  アプリケーション ID がデスクトップファイルの名前と合うので、ドックと切り替えにその名前とアイコンが出る。
  ウィンドウにも .ico の PNG を渡す（X11 で使われる）。
- **ダークモードとアクセントの色**: デスクトップのポータル（org.freedesktop.portal.Settings の
  org.freedesktop.appearance）の color-scheme と accent-color を読む。ポータルがなければ GTK のテーマ（名前が -dark、
  GTK_THEME の :dark、settings.ini の暗い版の指定）で決める。GTK 3 はポータルの color-scheme に従わないので、
  kompou-gui が GTK の `gtk-application-prefer-dark-theme` をそれに合わせ（変更も D-Bus のシグナルで追う）、
  WebKitGTK がそれをページの `prefers-color-scheme` にする。アクセントの色は macOS と同じく、白と黒を混ぜて 7 段に
  する。ポータルが accent-color を持たなければ既定の青。
- **起動の失敗**: 表示がない（DISPLAY も WAYLAND_DISPLAY もない）ときは、標準エラーに書いて終わる。WebKitGTK の
  共有ライブラリがないと、ローダーが main の前に止める（ダイアログは出せない）。WebView2 の確認は macOS と同じく
  SystemWebView.h が答える。
- 手元（Windows 11 の WSL2 の Ubuntu 26.04、WSLg。GTK 3.24.52、WebKitGTK 2.52.6）で、Wayland と X11 の両方で起動し、
  定義を開く、Ctrl+B のビルド、Previewer で .msi を開く、ファイルのダイアログ、ダークテーマ（GTK_THEME=Adwaita:dark）
  までを画面で確かめた。WSL を起動した直後の最初の起動で 1 度だけ、アクセシビリティの橋渡し（libatk-bridge）の中で
  落ちた（AT-SPI のバスの準備の前。その後の 28 回は再現しない）。WSL にはセッションの D-Bus とデスクトップがない
  ので、ポータルの color-scheme・accent-color、ファイルマネージャーの ShowItems、インストールしたデスクトップファイル
  からの起動とドックのアイコンは確かめていない（ふつうのデスクトップの Linux で確かめる）。

## 配布物（Phase 7）

ビルドしたものから、ルートの tools/package-release.ps1 が Windows の zip を作るのと同じように配布物を作ります
（common/tools/package.mjs。Node.js と、ルートでの `npm ci` が要る）。

```sh
node porting/common/tools/package.mjs --build build/macos-universal --out dist [--sign <identity>] [--notarize]
# dist/kompou-<版>-<os>-<arch>.dmg（macOS）か .tar.gz（Linux）と SHA256SUMS-<os>.txt
node porting/common/tools/package.mjs --build build/linux-rust --out dist --deb --rpm
# kompou-gui を入れた Linux のビルドから: dist/kompou-<版>-linux-<arch>-gui.tar.gz、kompou_<版>_<amd64|arm64>.deb、
# kompou-<版>-1.<x86_64|aarch64>.rpm
```

- 中身: `cmake --install` したもの（bin/kompou、gnome の lib/、macOS の kompou-gui.app。Linux は `--strip` で、Rust の
  標準ライブラリが持ち込むデバッグ情報を落とす（strip しないと 24.8 MB）。macOS はリンクしたままで、Mach-O は
  DWARF を持たず（strip しても 7% しか減らない）、リンカーと gnome の書き換えの ad-hoc 署名を作り直さずに済む）、その CPU の esbuild（ルートの
  package-lock.json の版。node_modules になければ `npm pack` で build/esbuild/ に取り、ルートの
  tools/verify-npm-tarball.mjs で integrity を確かめる。macOS のユニバーサルは arm64 と x64 を lipo でまとめる）を
  bin/esbuild と kompou-gui.app/Contents/MacOS/esbuild に（kompou-gui は自分の横の esbuild を探し、.app は単体で
  /Applications に移されるので、2 つ持つ）、msi.d.ts・signing.schema.json・LICENSE・README.md・docs/・examples/（Windows の zip と同じく
  tsconfig.json の msi.d.ts の場所を直し、.bat は外す。代わりの build-all.sh は Windows の zip に入れない）・practices/
  （kompou-gui.app の Contents/Resources にも、examples/・msi.d.ts と一緒に入れる）、macOS では extras/ の README.md と
  tart-e2e、licenses/ と
  sbom.spdx.json（third-party.mjs に esbuild と、kompou と kompou-gui の 2 つを渡す）。`<arch>` は x64・arm64・
  universal。配布するのは rust（2026-12-09 に決めた）で、gnome のビルドを作ると名前の `<arch>` の後に
  `-gnome` が付く（手元で確かめるとき）。
- Linux の kompou-gui（2026-12-10）: ディストリビューションの GTK 3 と WebKitGTK 4.1 にリンクするので、musl の静的な
  ビルドには入らない。glibc でビルドした linux-rust（kompou-gui を入れた構成。cmake_install.cmake で見分ける）からは、
  名前の `<arch>` の後に `-gui` が付き、bin/kompou-gui と share/（applications/kompou-gui.desktop、
  icons/hicolor/<N>x<N>/apps/kompou-gui.png）も入る。この tar.gz の kompou も glibc のビルドで（静的なものではない）、
  1 つのビルドから作るので、マニフェストと SBOM が 1 つで済む。SBOM には kompou-gui の CodeMirror も載る。
- `--deb`（Linux）: 同じものを `kompou_<版>_<amd64|arm64>.deb` にもする。本体は /usr/lib/kompou/（kompou、kompou-gui、
  esbuild）に置き、/usr/bin には kompou と kompou-gui へのリンクだけを置く（Debian には esbuild のパッケージがあり、
  /usr/bin/esbuild はそれのもの。kompou は /proc/self/exe で本当の場所を知り、その横の esbuild を使う）。
  /usr/share/applications と /usr/share/icons にデスクトップファイルとアイコン、/usr/share/kompou/ にプログラムやエディターが読む
  practices/・examples/・msi.d.ts・signing.schema.json（/usr/share/doc は dpkg の path-exclude で入らないことがあるため）、/usr/share/doc/kompou/ に
  copyright（Debian の書式。LICENSE の MIT の文）・README.md・docs/・licenses/・sbom.spdx.json と examples/・msi.d.ts・signing.schema.json へのリンク。
  Depends はビルドしたマシンの `dpkg-shlibdeps`（dpkg-dev）が出すもので、そのディストリビューションのパッケージ名と
  版になるので、対象のうち一番古いもの（Ubuntu 22.04）でビルドする。Maintainer は環境変数 `KOMPOU_DEB_MAINTAINER`
  （「名前 <アドレス>」。なければ `Kompou <https://github.com/cocotone/kompou>`）。`--incomplete` の版は
  `<版>~incomplete`（リリースの版より小さい）。
- `--rpm`（Linux、kompou-gui を入れたビルドだけ）: 同じものを Fedora 向けの `kompou-<版>-1.<x86_64|aarch64>.rpm` にもする。
  ファイルの配置は .deb と共通（package.mjs の makeTree）で、ライセンスの文だけは /usr/share/licenses/kompou/ に置く
  （Fedora のコンテナのイメージは文書を入れない設定なので、/usr/share/doc に置くと残らない）。`rpmbuild`（Debian / Ubuntu の
  パッケージ rpm）で作り、debug パッケージ・build-id のリンク・strip のやり直しはしない。Requires は rpmbuild が
  プログラムから拾う soname とシンボルの版（`libwebkit2gtk-4.1.so.0()(64bit)`、`libc.so.6(GLIBC_2.35)(64bit)` など）で、
  /usr/share の下からは拾わない。パッケージ名ではないので、Ubuntu 22.04 でビルドしたものが Fedora で解決する。Release は
  1 のままで、`%{?dist}` は付けない（1 つの .rpm を対象の Fedora すべてで使う）。Packager は環境変数
  `KOMPOU_RPM_PACKAGER`（なければ付けない）。署名は linux/common/sign-rpm.sh が後から付ける（ファイルが変わるので、
  SHA256SUMS と .asc はその後に作る）。
- gnome では LGPL のソースの添付物（kompou_gnome_sources）を `<名前>-sources.tar.gz` として隣に置く。
- リリースに要るもの（Windows のジョブが作るもの）: 3 つの CA ホストの埋め込みと、common/data の lcid.tsv と
  fonts/*.txt。なければ失敗する。`--incomplete` を付けると、それでも作る（名前に `-incomplete` が付く。手元で形を確かめる
  とき）。
- macOS の署名（macos/common/sign.sh）: 内側から順に署名する（ライブラリ、.app の中の esbuild、.app、bin/esbuild、
  bin/kompou）。Developer ID では hardened runtime と時刻印を付ける。利用者が LGPL のライブラリを差し替えられるように、
  gnome では kompou と kompou-gui に `com.apple.security.cs.disable-library-validation`
  （replaceable-libraries.entitlements）を付ける（同じ Team ID の署名でないライブラリを、ライブラリの検証が拒むため）。
  macOS の配布物は、パッケージのフォルダーを入れたディスクイメージ（.dmg、UDZO、APFS。HFS+ はファイル名を NFD にするので、
  NFC のまま署名された .app のファイル名が合わなくなる）。`--sign` のときは、作った .dmg を読み取り専用でマウントし、
  中のコード（lib/*.dylib、bin/esbuild、bin/kompou、kompou-gui.app は --deep）を `codesign --verify --strict` で
  確かめてから先に進む（公証に送る前に、イメージのファイルシステムが壊した署名を見つける。通らなければ .dmg を消して止まる）。
  Developer ID のときは .dmg にも署名する。`--sign -` は ad-hoc（.dmg には署名しない）。`--notarize` は公証を 2 回行う。まず中身を zip にして
  notarytool に送り（公開しない）、.app に staple する。次に、それを入れた .dmg を作って署名し、送って .dmg に staple
  する。bin/kompou と bin/esbuild は単体のプログラムなので staple できない（.dmg の中にある間は .dmg のチケットが効き、
  取り出した後は Gatekeeper がオンラインで確かめる）。notarytool の資格情報は
  環境変数で渡す。次のどれか 1 つを使う。
  - キーチェーンのプロファイル: `KOMPOU_NOTARY_PROFILE`
  - App Store Connect の API キー: `KOMPOU_NOTARY_KEY`・`KOMPOU_NOTARY_KEY_ID`・`KOMPOU_NOTARY_ISSUER`
  - Apple ID とアプリ用パスワード: `KOMPOU_NOTARY_APPLE_ID`・`KOMPOU_NOTARY_TEAM_ID`・`KOMPOU_NOTARY_PASSWORD`
- CI は .github/workflows/release-macos.yml と release-linux.yml。main から手動で起動し、バージョンを指定する
  （docs/releasing.md）。ふつうは release.yml が release-windows.yml とあわせて 3 つを同時に呼び、OS ごとにも単独で
  起動できる（macOS のランナーが確保できなかったときなど）。各ワークフローの中では、すべてのジョブが同時に始まる。cahosts のジョブ（cahosts.yml）が 3 つの CA ホストを作り、common/data の表を
  Windows で作り直して比べる（違えば止まる。フォント幅の表は数十分かかるので、入力 `font-tables` を選んだときだけ作り直し、
  選ばなければコミット済みの表をそのまま使う）。macOS は macos-universal を、Linux は x64 と arm64 を Alpine（Docker）の musl で完全に静的に、それぞれビルドし
  （linux/common/build-static.sh。test.yml の linux-musl と同じ）、package.mjs で作る。macOS と linux-gui は CA ホストを
  待たずにビルドを始め、届いてから埋め込む。テストは入力 `tests` による（既定の `smoke` は ctest を回さず、同じコミットで
  Test (full) が通っていることを求める。macOS は macOS のジョブを含む Test (full)、Linux は macOS なしの
  Test (full, without macOS) でもよい。`minimum` は `ctest -L minimum`、`full` は全部）。Linux は作った tar.gz を Alpine の外のランナーの Ubuntu で展開し、bin/kompou が
  インタープリターも共有ライブラリも求めないこと、隣の bin/esbuild で examples/hello をビルドできることを確かめる
  （linux/common/check-static.sh。strip してあることも）。linux-gui のジョブは kompou-gui を入れた x64 と arm64 を
  Ubuntu 22.04 のランナーの glibc（g++ 12）でビルド・テストし、`--deb --rpm` で -gui の tar.gz と .deb と .rpm を作って、tar.gz と .deb を
  その場で動かす（linux/common/check-gui.sh: ライブラリの解決、隣の esbuild での examples/hello のビルド、Xvfb での
  kompou-gui の起動とウィンドウの画素。.deb は apt で入れて、/usr/bin の kompou でのビルドと削除も確かめる）。
  linux-deb のジョブは、その .deb を Ubuntu 24.04（x64・arm64）と、Docker の Ubuntu 26.04・Debian 12・Debian 13（x64）に
  apt で入れて同じく動かす。linux-rpm のジョブは、.rpm を Docker の Fedora 44（x64）と Fedora 45（x64・arm64）に dnf で
  入れて同じく動かし、削除も確かめる。キャプチャー（PPM）は成果物 capture-* に上げる。.deb の Maintainer と .rpm の Packager は
  リポジトリの変数 `KOMPOU_DEB_MAINTAINER` と `KOMPOU_RPM_PACKAGER`（Settings → Secrets and variables → Actions → Variables。
  どちらも省ける。フォークには引き継がれない）。gnome は test.yml の full でビルドとテストを続ける（クロステストの相手、予備）。
  - macOS の署名と公証は、シークレット（docs/releasing.md）があるときだけ行う。なければ、公開する実行は止まる
    （`allow-unsigned` を選んだときと、公開しない実行では、ad-hoc の署名にして警告を出す）。
    macOS の署名と公証は scripts/workflow-macos.sh が行う（手元と同じスクリプト）。
  - Linux は、linux-sign のジョブが SHA256SUMS-linux.txt を作る。GPG の鍵があれば、その前に .rpm に署名して
    ルートの公開鍵 kompou.asc で確かめ（違う鍵なら止まる）、後で SHA256SUMS-linux.txt と各パッケージの .asc も作る。
  - macOS は package.mjs が SHA256SUMS-macos.txt を作る（手元の build.sh `--package` でも同じ名前。Linux は
    SHA256SUMS-linux.txt）。Windows の zip の SHA256SUMS-windows.txt と並ぶ名前。
  - その OS のジョブが通ったら、publish のジョブがタグの GitHub リリースに上げる（なければ下書きのリリースを作る）。
    3 つの OS のチェックサムのファイルがそろった時点で下書きを公開し、タグができる。
    macOS と Linux の publish は、cahosts.yml が表を Windows と比べ終えた印（成果物 `tables-checked`）も待つ。

手元（arm64 の Mac）では、macos-universal と macos-gnome を `--incomplete --sign -` で作り、展開したものの
bin/kompou が隣の esbuild で定義をコンパイルすること、gnome の kompou が lib/ のライブラリを読むこと、署名の検証、
kompou-gui の起動までを確かめました。Developer ID の署名と公証は手元では確かめていません（release-macos.yml が行う）。

Linux の -gui の tar.gz と .deb は、手元の WSL2（Ubuntu 26.04、x64）で `--deb --incomplete` で作り、`dpkg-deb` で
中身と control を見て、展開した tar.gz と、`dpkg-deb -x` で展開した .deb の木のそれぞれに check-gui.sh を通し
（WSLg の X11 で kompou-gui のウィンドウの画素まで）、/usr/bin のリンクからの kompou が esbuild を見つけて
.msi を作ることを確かめました（2026-12-10）。apt での導入と削除、Ubuntu 22.04 の g++ 12 でのビルド、Xvfb、
ほかのディストリビューションは、release-linux.yml の linux-gui・linux-deb・linux-rpm のジョブが確かめます。

### 署名と公証のシークレット

release-macos.yml は、環境 `signing-macos` のシークレットで署名と公証をし、.app と .dmg に staple します。用意する手順と
シークレットの名前は docs/releasing.md の「macOS: KOMPOU_MACOS_* and KOMPOU_NOTARY_*」にあります。公証は
App Store Connect の API キーか、Apple ID とアプリ用パスワードのどちらかです。シークレットがないときは、公開する実行は
止まります。`allow-unsigned`（release.yml では `macos-allow-unsigned`）を選ぶと、ad-hoc の署名で公証なしのものを公開します。

## Phase 6 の状態（2026-12-10）

- macOS の kompou-gui.app ができた（上の「GUI（macOS）」）。rust・gnome・ユニバーサルの 3 つの入口でビルドし、
  手元で、起動、定義を開くこと、⌘B のビルドで .msi ができること、⌘2 で Previewer に切り替わることまでを確かめた
  （ウィンドウの中身の画面は確かめていない）。CI（test.yml の macOS のジョブ）は kompou-gui.app もビルドして
  porting.install で確かめる。
- choc の macOS の WebView は `webviewIsReady` を WebView のコンストラクターの中から呼ぶ（WebView2 は後でメッセージ
  ループから呼ぶ）ので、ルートの GuiApp.cpp のハンドラーが App のまだ空のメンバーを使い、起動するとすぐ落ちた。
  ユーザーの許可を得て、ハンドラーが受け取る WebView を `bindAll` に渡すようにルートを直した（下の「ルートへの
  提案」）。
- Linux の kompou-gui ができた（上の「GUI（Linux）」。2026-12-10）。ディストリビューションの WebKitGTK の
  共有ライブラリにリンクするという判断に従い、rust の入口でビルドする。choc の Linux の WebView も `webviewIsReady` を
  コンストラクターの中から呼ぶが、上のルートの修正で足りた。choc の DesktopWindow は Linux で GTK のヘッダーを自分で
  読まない（GuiApp.cpp はウィンドウを先に読む）ので、強制インクルードの SystemWebView.h が先に `<gtk/gtk.h>` を読む。
  CI（test.yml の full の Linux の rust のジョブ）は GTK と WebKitGTK の開発パッケージを入れて kompou-gui もビルドし、
  porting.install で確かめる。配布物は musl の静的な kompou とは別の、-gui の tar.gz と .deb（下の「配布物」。
  Phase 7）。
- ページへの追加のうちパス・文言・アイコン・フォントの仕組みを、macos.js から common/gui/posix.js に移して Linux と
  共有した（OS ごとのファイルは設定と、macOS の ⌘ だけ）。RootSources.cmake は、1 つのルートのファイルに OS ごとの
  置き換え（`macos:…`・`linux:…`）を書けるようにした。

## Phase 5 の状態（2026-12-09）

- `inspect` が、ターゲット環境のプロファイル（`--target`。上の「CLI の Windows との違い」）から答えるように
  なった（winapi/src/System.cpp、common/data/known-folders.tsv）。
- `preview` とビルドのダイアログの検査が、Windows で作ったフォントの文字幅の表（common/data/fonts/）から測り
  （winapi/src/Gdi.cpp、FontTable.cpp）、画像を PNG にする（winapi/src/Wic.cpp）ようになった（上の
  「CLI の Windows との違い」）。互換層の仮の実装（Unimplemented.cpp）はなくなった（表がないときの 1 行は Notes.cpp）。
- 表（common/data/fonts/*.txt）は、当時の porting.yml の windows のジョブの成果物 windows-tables の tables/fonts/ から
  入れた（2026-12-09。lcid.tsv も同じとき）。今は表が Windows と一致するかを test.yml の full の porting-windows の
  ジョブの gdi_compare で、`preview` の SVG が一致するかを test.yml のクロステストで確かめる。

## Phase 3 の状態（2026-12-09）

- gnome バックエンドができた。msi.h / msiquery.h（26 関数）、fci.h / fdi.h（7 関数）、UTF-8 以外のコードページの
  変換（2 つのフック）を、libmsi（msitools 0.106 に gnome/deps/patches/ の 6 個のパッチ）・libgcab 1.6・iconv の
  上に実装した（gnome/src/）。ハンドル・レコード・最後のエラーと SQL の解釈は rust と共有する（common/backend/）。
  `IsDBCSLeadByteEx` はバックエンドから互換層（Text.cpp。932・936・949・950 の表）に移した。
- 動くもの（gnome）: rust と同じ。porting.backend・cli.package・cli.typescript は両方のバックエンドで同じテストを
  回す。macOS（arm64）で porting のテスト 17 件が通る。
- 依存は configure のときにソースからビルドし（gnome/deps/build-deps.sh）、`cmake --install` で kompou の横に置く
  （bundle.sh）。ライセンス文と SBOM に動的リンクとして載り、LGPL のソースの添付物を作れる（source-offer.sh）。
- Linux の glibc の iconv の補正の表（common/data/codepages-iconv-glibc.tsv）は、CI の linux-gnome（Ubuntu 24.04）の
  コードページのステップの出力から入れた（950 の 4 文字）。

### gnome バックエンドの範囲（msi.dll との違い）

範囲は rust バックエンドと同じ（上の「rust バックエンドの範囲」の DB を開くモード、SQL、`MsiViewModify`、
`MsiDatabaseImportW`、`MsiFormatRecordW` の範囲）で、範囲外はエラーにします。rust と違うところは次のとおりです。

- SQL の文は common/backend/Sql.cpp で確かめてから libmsi に渡す（受ける文は rust と同じ）。`SELECT` は実行の
  ときに行を読む（スナップショット）。ストリームの列は最初に読むときに取る。
- `MSIMODIFY_INSERT` は、パラメーター付きの `INSERT` にして libmsi に渡す（libmsi に `MsiViewModify` はない）。
  ストリームの列はファイルから読む。別の DB のストリームの写しは範囲外。
- 行の並び・文字列プールの参照カウント・DBCS の文字列の印・64 KB 以上の文字列は、msitools へのパッチ 0002〜0005
  で msi.dll と同じ形にする（Phase 0 で、全 153 個の書き直しを msi.dll が読み、ICE とインストールの往復が元と
  同じ結果になったもの）。0006 は `libmsi_database_get_primary_keys` が失敗したときの初期化していないポインターの修正。
  どれも upstream に送る下書きがある。
- サマリー情報は libmsi のプロパティ（1〜19）。PID 1（コードページ）は VT_I2、ほかの整数は VT_I4。
- DB のコードページが 0（中立）のとき、libmsi は ASCII でない文字列を書けない。ルートもコードページ 0 の DB には
  ASCII でない文字列を書かない（src/core/Text.cpp の `representable` で KOMPOU3001）ので、Kompou では違いにならない。
- FCI は無圧縮と MSZIP だけで、1 つの CAB は 1 つのフォルダー（libgcab の制約。ルートは CAB ごとに 1 つの圧縮を
  使う）。違う圧縮のファイルを足すと `FCIERR_BAD_COMPR_TYPE`。CAB のファイルは libgcab が書くので、呼び出し側の
  `pfnopen`・`pfnwrite` と一時ファイルは使わない。日付と属性は `pfnfcigoi` のもの（cabinet.dll と同じ）。LZX は
  標準エラーに `(gnome backend, libgcab)` の 1 行を書いて失敗する。FDI は Quantum のフォルダーを読めない。
- コードページは iconv の `CP<n>`。変換して戻すと元に戻る文字だけを「表せる」とする（iconv が知らせずに置き換える
  文字を受けないため）。iconv が表せて Windows が表せない文字・バイト列が違う文字は、互換層が「表せない」と答える
  （KOMPOU3001）。表は common/data/codepages-iconv-macos.tsv（7 文字: 936 の U+01F9・U+20AC、949 の U+327E、
  950 の U+256D〜U+2570）と codepages-iconv-glibc.tsv（4 文字: 950 の U+2550・U+255E・U+2561・U+256A）。
  macOS の 936 の `€`（U+20AC）は、Windows は 0x80 に変えるが、macOS の iconv は違うバイト列にするので、gnome の
  macOS 版では KOMPOU3001 になる（Windows より狭い）。
- サマリー情報の文字列はサマリーのコードページ（PID 1）のバイト列にして libmsi に渡し、読むときも戻す
  （libmsi は受け取ったバイト列をそのまま書き、そのまま返す。msi.dll と msi crate はコードページで読み書きする）。
  PID 1 がないときは UTF-8、0 は windows-1252（rust と同じ）。この点は OS とバックエンドをまたぐテストで見つけた（932 の
  .msi のサマリーが UTF-8 で書かれ、rust と msi.dll では文字化けしていた）。
- エラーの説明は libmsi の GError のメッセージ（`MsiGetLastErrorRecord`）。

## Phase 2 の状態（2026-12-09）

- rust バックエンドができた。msi.h / msiquery.h（26 関数）、fci.h / fdi.h（7 関数）、UTF-8 以外のコードページの変換
  （3 つのフック）を、ラッパー crate kompou-native（msi・cab・cfb・encoding_rs crate）の C の ABI の上に実装した
  （rust/src/）。gnome の入口は同じ関数の仮の実装（gnome/src/Unimplemented.cpp）のまま（Phase 3）。
- 動くもの（rust）: `build`（.json の定義。TypeScript は esbuild を起動するので Phase 4 から）、`dump`、`diff`、
  `import`、`inspect`（システムの情報の部分は Phase 5 の警告が出る）。macOS ではユニバーサルバイナリ
  （`macos-universal`）を作れて、依存は libc++ と libSystem だけ。
- まだのもの: カルチャー（`product.language` などから LCID を引く部分。Phase 4）。定義に `product.codepage` と
  `product.language` を書けば通る。`MsiGetFileHashW`（バージョンのないファイルの MsiFileHash の行。Phase 4）。

### rust バックエンドの範囲（msi.dll との違い）

ルートが使う範囲だけを実装し、範囲外はエラーにします（規則 4）。エラーの説明は `MsiGetLastErrorRecord` で取れます。

- `MsiOpenDatabaseW` は `MSIDBOPEN_READONLY` と `MSIDBOPEN_CREATE` だけ。既存の DB は読むだけ。コミットしないで
  閉じた新しい DB は消す（msi.dll と同じ）。
- SQL は `CREATE TABLE`（`TEMPORARY` の列は除く）と `SELECT * | 列 FROM 表` だけ。`WHERE`・`ORDER BY`・`?` の
  パラメーターはない。行の並びは主キーの格納値の順（文字列は文字列プールの番号の順。msi.dll と同じ。Phase 0）。
- `MsiViewModify` は `MSIMODIFY_INSERT` だけで、ビューは表のすべての列を表の順に選んだもの。msi.dll と同じく、
  型・NOT NULL・主キーの重複だけを確かめる（_Validation の区分などは確かめない）。行はまとめて書き、別の操作の
  前に書き出す（crate は行を足すたびに表のストリーム全体を書き直すため）。
- `MsiDatabaseImportW` は `_ForceCodepage.idt`（Writer.cpp が DB のコードページを決めるもの）だけ。
- `MsiFormatRecordW` はインストールのハンドルなし（0）で、`[n]` を置き換えるだけ。
- サマリー情報はプロパティ 1〜9、11〜16、18、19。
- 新しい DB には、ルートが書かなくても空の `_Validation` 表がある（msi crate が必ず作る）。文字列プールの番号の
  並びは msi.dll と違う（crate が `_Validation` の文字列を先に入れる）。
- 文字列が 65535 個を超えると crate が panic する。ラッパーはすべての入口で `catch_unwind` してエラーにし、その DB
  は以後使えない。
- FCI は無圧縮と MSZIP だけ。LZX と Quantum は `FCIERR_BAD_COMPR_TYPE`（標準エラーに `mszip` か `none` を使うように
  1 行書く）。複数の CAB への分割（`fGetNextCab`）と予約領域はなく、進み具合のコールバックは呼ばない。FDI は
  Quantum のフォルダーを読めない。
- コードページは 874、932、936、949、950、1250〜1258（と互換層の UTF-8）。`WideCharToMultiByte` は
  `WC_NO_BEST_FIT_CHARS` だけ（Windows の best fit の対応はない）で、既定の文字は `?`。encoding_rs が表せて
  Windows が表せない文字（936 の 99 文字、950 の HKSCS の 870 文字）と、バイト列が違う文字（950 の U+4EDD）は、
  互換層（winapi/src/Text.cpp）が「表せない」と答えるので、kompou は KOMPOU3001 で止まる（Windows と同じ）。
  表は common/data/codepages-encoding_rs.tsv で、common/tools/codepages.py が Microsoft の表（unicode.org の
  WindowsBestFit）と比べて作る。CI の rust のジョブが、表がいまの encoding_rs に合っているかと、補正したあとの
  互換層が Microsoft の表と一致するかを確かめ、windows のジョブが Microsoft の表と Windows 自身を比べる。
  `MultiByteToWideChar`（読む側）は補正しない（ルートが UTF-8 以外を読むのは Phase 5 の Preview.cpp だけ）。
- msi crate への修正（rust/patches/msi/。upstream に取り込まれるまで `[patch.crates-io]` の形で使う）:
  0001 KeyTable の列のリスト、0002 文字列プールに同じ文字列を 2 度入れない、0003 文字列プールのマルチバイトの
  印、0004 サマリー情報の文字列の長さ、0005 表を消すときに文字列を放す、0006 コードページ 874 と 0（中立）、
  0007 サマリー情報の文字列のプロパティを番号で読み書き、0008 バイナリの列の NULL、0009 文字列プールの索引（文字列を
  入れるたびにプール全体を調べない。番号の付け方は同じ）。

## Phase 1 の状態（2026-12-08）

- 4 つの入口から kompou（CLI）がビルドできる。両方のバックエンドとも中身はまだなく（common/<backend>/Backend.cmake は
  空のターゲット）、MSI・CAB・コードページの変換は仮の実装のエラーで止まる。
- 動くもの: `--version`、`--help`、`guid`、`init`、IR（定義の読み込み）とテーブルへの変換（ルートの単体テストで
  確かめている）。lint もビルドに入っているが、テスト（tests/lint）は esbuild が要るので Phase 4 から。
- 止まるもの: `build` は esbuild を探して起動する部分（core/Process.cpp。Phase 4 で置き換え）で KOMPOU0203 になり、
  `dump`・`diff`・`import` などは `MsiOpenDatabaseW` で止まる。
- 仮の実装（common/winapi/src/Unimplemented.cpp）は、最初に呼ばれたときに、どの段階で実装するかを標準エラーに 1 行
  書いて `ERROR_CALL_NOT_IMPLEMENTED` などで失敗する。

## 互換層の関数（互換層が大きくなりすぎないための一覧）

| 置き場所 | 関数 |
|---|---|
| winapi/src/Text.cpp | `MultiByteToWideChar`・`WideCharToMultiByte`（UTF-8。ほかのコードページはバックエンドへ。Windows が表せない文字の補正は common/data/codepages-<変換器>.tsv から）、`IsDBCSLeadByteEx` |
| winapi/src/Kernel32.cpp | `GetLastError`・`SetLastError`、`GetCurrentProcessId`・`GetCurrentProcess`、`GetTickCount64`、`GetSystemTimeAsFileTime`、`FileTimeToSystemTime`・`FileTimeToLocalFileTime`・`FileTimeToDosDateTime`、`MulDiv`、`GetEnvironmentVariableW`、`GetTempPathW`、`SetConsoleOutputCP`、`LocalFree`、`CreateFileW`・`ReadFile`・`WriteFile`・`SetFilePointer`・`GetFileInformationByHandle`・`CloseHandle`・`DeleteFileW`、`CoInitializeEx`・`CoUninitialize`・`CoTaskMemFree` |
| winapi/src/Crypto.cpp | `BCryptHash`（SHA-1 だけ）、`BCryptGenRandom`、`MsiGetFileHashW`（MD5） |
| winapi/src/Resources.cpp（PE の形は Pe.cpp） | `LoadLibraryExW`（リソースとしてだけ）・`FreeLibrary`、`FindResourceW`・`LoadResource`・`LockResource`・`SizeofResource`、`BeginUpdateResourceW`・`UpdateResourceW`・`EndUpdateResourceW`、`GetFileVersionInfoSizeW`・`GetFileVersionInfoW`・`VerQueryValueW`（バイナリの値だけ） |
| rust/src/Database.cpp | msi.h / msiquery.h の 26 関数（`MsiOpenDatabaseW`・`MsiDatabaseOpenViewW`・`MsiViewModify`・`MsiRecord*`・`MsiSummaryInfo*` など） |
| rust/src/Cabinet.cpp | `FCICreate`・`FCIAddFile`・`FCIFlushCabinet`・`FCIDestroy`、`FDICreate`・`FDICopy`・`FDIDestroy` |
| rust/src/CodePage.cpp | コードページの変換の 2 つのフック（Text.cpp から呼ばれる） |
| gnome/src/Database.cpp | msi.h / msiquery.h の関数（rust/src/Database.cpp と同じ範囲。libmsi の上） |
| gnome/src/Cabinet.cpp | `FCICreate`・`FCIAddFile`・`FCIFlushCabinet`・`FCIDestroy`、`FDICreate`・`FDICopy`・`FDIDestroy`（libgcab の上） |
| gnome/src/CodePage.cpp | コードページの変換の 2 つのフック（iconv） |
| common/backend/Records.cpp、Sql.cpp | 両方のバックエンドで共有: `MsiCloseHandle`・`MsiCreateRecord`・`MsiRecord*`・`MsiFormatRecordW`・`MsiGetLastErrorRecord`、SQL の解釈 |
| winapi/src/Locale.cpp | `LocaleNameToLCID`・`LCIDToLocaleName`・`GetLocaleInfoEx`（`LOCALE_INEUTRAL` と `LOCALE_IDEFAULTANSICODEPAGE` だけ）。答えは common/data/lcid.tsv（Windows で作った表）。表のないビルドでは未実装として失敗する |
| winapi/src/Security.cpp（SDDL の形は Sddl.cpp） | `ConvertStringSecurityDescriptorToSecurityDescriptorW`（`SDDL_REVISION_1`）。O:・G:・D:・S: と ACE の型 A・D・AU・AL・OA・OD・OU・OL・ML。条件つきの ACE と資源属性の ACE、ドメインやマシンの SID の別名（DA・LA など。パッケージを作るマシンでは意味がない）は範囲外で失敗する |
| winapi/src/System.cpp | ターゲット環境のプロファイル（kompou_target.h）、`SHGetKnownFolderPath`（common/data/known-folders.tsv から）、`GetModuleHandleW`・`GetProcAddress`（ntdll の `RtlGetVersion` だけ）、`GetNativeSystemInfo`（アーキテクチャーだけ）、`GetComputerNameW`、`GetUserNameW`、`GetUserDefaultLangID`・`GetSystemDefaultLangID` |
| winapi/src/Gdi.cpp（表の読み取りは FontTable.cpp） | `CreateCompatibleDC`（メモリーの DC だけ）・`DeleteDC`、`CreateFontIndirectW`（負の `lfHeight`、`FW_NORMAL` か `FW_BOLD`、`DEFAULT_CHARSET`）・`SelectObject`・`DeleteObject`、`GetTextMetricsW`、`GetTextExtentExPointW`（`lpnFit` なし）、`GetGlyphIndicesW`（表が調べた文字だけ）。答えは common/data/fonts/（Windows の GDI で作った表） |
| winapi/src/Wic.cpp | `CoCreateInstance`（`CLSID_WICImagingFactory` だけ）、WIC の .bmp の読み取りと PNG の書き込み、`CreateStreamOnHGlobal`（新しいメモリーのストリームだけ） |
| winapi/src/Notes.cpp | 互換層が Windows と違う答え方をしたときの、標準エラーへの 1 行（1 度だけ） |
| macos/common/src/gui/MessageBox.cpp、linux/common/src/gui/MessageBox.cpp | `MessageBoxW`（kompou-gui だけ。`MB_OK` か `MB_YESNO`、`MB_ICONERROR`。macOS は NSAlert、Linux は GtkMessageDialog で出す） |

- `wchar_t` は 32 ビット（UTF-32）。互換層の UTF-8 の変換はワイド文字列の中のサロゲートの組（RTF の `\uN` などで
  ルートが UTF-16 の単位を入れる）を 1 文字にまとめ、組にならないサロゲートは U+FFFD にする。
- `HANDLE` はファイル記述子 + 1。`GetCurrentProcess()` は Windows と同じ疑似ハンドル `(HANDLE)-1`。
- fcntl.h はシステムのものに MSVC の `_O_*`（値も MSVC のもの）を足す。FCI / FDI のコールバックはそれを互換層の
  `CreateFileW` に渡すだけで、`open(2)` には渡さない。
- PE の書き込み（`EndUpdateResourceW`）は、リソースの節が節の始まりにあり、その後ろが .reloc だけ（MSVC の DLL の
  並び）で、署名（証明書の表）も最後の節の後ろのデータもないものだけ。ほかは `ERROR_NOT_SUPPORTED` で、ファイルは
  変えない。kompou が書き込むのは署名の前の CA ホストの私用コピーなので、これで足りる。CheckSum は、元が 0 でなければ
  計算し直す。型と名前の文字列は、`UpdateResourceW` と同じく大文字で書く（ローダーは探す名前を大文字にして、
  大文字・小文字を区別して比べるので、小文字の名前は見つからない）。

## ルートへの提案

ルートを変えれば porting が簡単になる点を書きためます。この計画では変えず、次の計画（ポータブル実装）で扱います。

- src/frontend/Frontend.cpp の `readText`（`importRegFile` が読む UTF-16LE の .reg）は、バイト列を `wstring` に
  `w.size() * 2` バイトだけ `memcpy` する。`wchar_t` が 2 バイトであることを前提にしていて、macOS / Linux では
  文字化けする。Frontend.cpp は Phase 4 で置き換えるので、置き換えたファイルで UTF-16LE を正しく読む。ルートでは
  `char16_t` で読んでから変換すれば OS に依らなくなる。
- src/msi/Cabinet.cpp は FDI に渡すフォルダーと FCI の `szCabPath` の末尾に `\` を付ける。互換層の FCI / FDI
  （バックエンド）は、cabinet.dll と同じくこれを名前とつなぐので、`\` を区切りとして受ける必要がある。
  ルートが `fs::path` の区切りを使えば要らなくなる。
- src/gui/web/ のページはパスの区切りを `\` に、絶対パスをドライブの文字で決めている。`kompou_init` がパスの
  区切りを渡し、ページがそれを使えば、common/gui/posix.js のパスの変換は要らなくなる。
- （ルートを直したもの）src/ir/FromJson.cpp:100 の標準の C++ でないキャスト（Phase 0）と、src/core/JsonWriter.h の
  `value(long)`・`value(unsigned long)`（Phase 1。size_t が `unsigned long` の macOS / Linux で
  src/msi/Inspect.cpp:1679 の `field("rows", size())` が曖昧になった）、src/core/Uuid.cpp の `<algorithm>` と
  src/msi/Preview.cpp の `<cstring>`（Phase 1。libstdc++ では別のヘッダー経由で入らない）。どれもユーザーの許可を
  得た（2026-12-08）。
- （ルートを直したもの）src/gui/GuiApp.cpp の `webviewIsReady` のハンドラーが、`bindAll()` の中で App のメンバーの
  `webview` を使っていた。WebView2 は準備ができたことを後で知らせるので動くが、choc の macOS（WKWebView）と
  Linux（WebKitGTK）は WebView のコンストラクターの中で知らせるので、まだ空のメンバーを参照して落ちた。
  ハンドラーが受け取る `wv` を `bindAll(wv)` と渡すようにした（Phase 6。Windows の振る舞いは変わらない）。
  ユーザーの許可を得た（2026-12-09）。
- （ルートを直したもの）定義の評価中にホストの関数が `choc::javascript::Error` を投げると（`importRegFile` で .reg が
  見つからないときなど）、C++ の例外が QuickJS のインタープリターを飛び越え、スタックの値の参照が残った。Release で
  ない（assert が有効な）ビルドでは `JS_FreeRuntime` の assert（`list_empty(&rt->gc_obj_list)`）で止まる。
  src/js/QuickJS.cpp がホストの関数の例外を JavaScript の Error に変えるようにした（CA ホストも同じ）。診断
  （KOMPOU0202）のメッセージには、ほかの JavaScript のエラーと同じくスタックが付く。

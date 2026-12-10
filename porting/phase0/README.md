# porting/phase0/ — Phase 0 の確認の道具（一時的なもの）

macOS / Linux 版の Phase 0 で使った試作です。
製品のコードではありません。patches/ のパッチ（upstream に送るもの）と、codepages/・lcid/ の生成の手順は、
Phase 2〜4 で porting/common/ に移します。移し終えたら、このディレクトリを消します。lcid/ は Phase 4 で
porting/common/tools/gen-lcid.py に、gnome/（libmsi・libgcab をビルドするスクリプトと msitools へのパッチ）は
Phase 3 で porting/common/gnome/deps/ に移しました。

| ディレクトリ | 中身 |
|---|---|
| msi-probe/ | rust バックエンドの試作（msi crate）。.msi の書き直し（`copy`）、決まった形の出力（`dump`）、文字列の多い .msi（`strings`）、コードページの比較（`codepage`、`codepage-list`）。`sh build.sh` で、rust-msi の main の固定したコミットに porting/common/rust/patches/msi の 0001〜0005 を当ててビルドする（パッチは Phase 2 でそこへ移した） |
| libmsi-probe/ | gnome バックエンドの試作（libmsi）。kompou と同じ手順（`CREATE TABLE` と、パラメーター付きの `INSERT`）で .msi を書き直す。porting/common/gnome/deps/build-deps.sh で作った prefix の libmsi にリンクする |
| codepages/ | コードページの全文字の比較（Windows の `WideCharToMultiByte`、iconv、Microsoft の WindowsBestFit の表） |

Windows と Linux での確認に使ったワークフロー（.github/workflows/porting-phase0.yml）は、Phase 0 が終わったので
消しました（2026-12-08）。Windows でルートの kompou が作った .msi を両方の試作で書き直し、msi.dll で読んだ
`kompou dump --all` の比較、ICE 検証、ci.yml のインストールの往復を行うものでした。git の履歴から読めます。

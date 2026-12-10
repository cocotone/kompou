{{PRODUCT}}
==========

To install: double-click install.cmd. Windows asks for administrator rights.

It installs, in this order:
  1. The Microsoft Visual C++ Redistributable ({{ARCH}}), version {{MIN_VERSION}} or later, which
     {{PRODUCT}} needs (redist\{{REDIST}}). It is skipped when that version or a newer one is
     already installed.
  2. {{PRODUCT}} ({{MSI}}).

To remove: double-click uninstall.cmd, or use Settings > Apps. The Visual C++ Redistributable stays:
other programs use it too.

For administrators: install.ps1 -Quiet installs without questions or dialogs, and
install.ps1 -Properties 'NAME=value' passes properties to the package. Logs go to
%TEMP%\<package>-setup-<time>. Exit code 0 = installed, 3010 = installed, restart Windows to finish,
otherwise the exit code of the step that failed.

----------------------------------------------------------------------------------------------------

インストール: install.cmd をダブルクリックしてください。管理者の権限を求められます。

次の順にインストールします:
  1. {{PRODUCT}} が必要とする Microsoft Visual C++ 再頒布可能パッケージ（{{ARCH}}）バージョン
     {{MIN_VERSION}} 以降（redist\{{REDIST}}）。同じか新しい版がすでに入っていれば省きます。
  2. {{PRODUCT}}（{{MSI}}）。

削除: uninstall.cmd をダブルクリックするか、設定の「アプリ」から削除してください。Visual C++
再頒布可能パッケージは他のプログラムも使うので残ります。

管理者の方へ: install.ps1 -Quiet で質問やダイアログなしにインストールします。
install.ps1 -Properties 'NAME=value' でパッケージにプロパティを渡せます。ログは
%TEMP%\<パッケージ>-setup-<時刻> にあります。終了コードは 0 = 完了、3010 = 完了（Windows の再起動で
仕上がる）、それ以外は失敗した手順の終了コードです。

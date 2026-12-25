<#
The install / uninstall round trips of the test workflow (.github/workflows/test.yml) and of scripts\test.bat
--install-tests: each package installed with msiexec, what it installs checked (files, shortcuts, registry, services,
ACLs, firewall rules, scheduled tasks, the log), then uninstalled and checked for leftovers (tests/smoke/roundtrip.ps1).
It installs on this PC: run it in a throwaway machine (a CI runner, Windows Sandbox: docs/build.md, "Clean
environments") or accept the changes.

  pwsh tests/smoke/roundtrip-all.ps1 [-Level minimum|full|cross] [-Out build/x64/tests/out] [-LogDir smoke-logs]

  minimum  the packages ctest -L minimum builds: per machine with registry values, per user, script custom actions,
           the x86 package (its CA host in the WOW64 custom action server), and the tampered CustomActionData of the
           x64 and x86 packages (tests/security/tamper.ps1)
  full     every package of ctest (the full level): also services, file types, COM, permissions, fonts, media,
           native actions, the cookbook products, Japanese and German names, hidden data
  cross    the packages of another kompou (-Out: the msi folder of a producer of the cross test, written on macOS or
           Linux): some of them installed by msi.dll as Windows' own (scripts/test/cross.mjs, check --install-tests)

The packages are those of the x64 tests (-Out). The calls of roundtrip.ps1 stay at the top of the script or in an if:
ctest extras.ci-parity (tests/extras/ci-parity.ps1) reads them from here and checks that the sandbox E2E test expects
what they check. Saved as UTF-8 with a BOM (Windows PowerShell 5.1 reads the Japanese names).
#>
param(
    [ValidateSet("minimum", "full", "cross")] [string] $Level = "full",
    [string] $Out = "build/x64/tests/out",
    [string] $LogDir = "smoke-logs"
)
$ErrorActionPreference = "Stop"
$out = (Resolve-Path $Out).Path
$LogDir = (New-Item -ItemType Directory -Force -Path $LogDir).FullName
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))

$menu = "$env:APPDATA\Microsoft\Windows\Start Menu\Programs"

if ($Level -ne "cross") {
    # Per-machine packages (the runner is elevated).
    ./tests/smoke/roundtrip.ps1 -Msi "$out/01-minimal.msi" -LogDir $LogDir `
      -Paths "$env:ProgramFiles\Sample Minimal\app.txt", "$env:ProgramFiles\Sample Minimal"
    # The key an "older version" left behind is removed by the install (removeRegistry).
    $old = "HKLM:\Software\Kompou samples\Registry (old)"
    New-Item -Path $old -Force | Out-Null
    New-ItemProperty -Path $old -Name "Leftover" -Value "1" | Out-Null
    # payload/defaults.reg removes "Defaults (old)" and writes the values checked below.
    $oldDefaults = "HKLM:\Software\Kompou samples\Registry\Defaults (old)"
    New-Item -Path $oldDefaults -Force | Out-Null
    $defaults = "HKLM:\Software\Kompou samples\Registry\Defaults"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/03-registry-env.msi" -LogDir $LogDir `
      -AbsentRegistryKeys $old, $oldDefaults `
      -RegistryValues "$defaults|^Server=https://example\.com/\[api\]$", "$defaults|^DataPath=C:\\Data\\$", `
                      "$defaults|^Retries=3$", "$defaults|^Hosts=alpha beta$", "$defaults|^Home=.*\\Sample$", `
                      "$defaults|^=Imported from defaults\.reg$" `
      -RegistryKeys "HKLM:\Software\Kompou samples\Registry\Plugins", "HKLM:\Software\Kompou samples\Registry", "HKLM:\Software\Kompou samples" `
      -EnvironmentVariables "Machine:SAMPLE_HOME" `
      -PathEntries "Machine:$env:ProgramFiles\Sample Registry"
}

if ($Level -eq "full") {
    # Service, file association and COM class (HKCR = HKLM\Software\Classes for per-machine installs).
    $classes = "HKLM:\Software\Classes"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/09-service-file-types.msi" -LogDir $LogDir `
      -Paths "$env:ProgramFiles\Sample Service\sample-service.exe", "$env:ProgramFiles\Sample Service" `
      -Services "KompouSampleService" -RunningServices "KompouSampleService" `
      -RegistryKeys "$classes\.kompoudoc", "$classes\KompouSample.Document\shell\open\command", `
                    "$classes\CLSID\{A40B910E-08E8-41A4-8887-BAC986C6556D}\LocalServer32", `
                    "$classes\KompouSample.Object.1", "$classes\KompouSample.Object" `
      -Acls "service:KompouSampleService|\(A;;LCRPWP;;;BU\)"
}

if ($Level -eq "full") {
    # Start menu folder of all users with shortcuts to the program and its README.
    $commonMenu = "$env:ProgramData\Microsoft\Windows\Start Menu\Programs"
    $sm = "$env:ProgramFiles\Kompou Start Menu Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/start-menu.msi" -LogDir $LogDir `
      -Paths "$sm\app.cmd", "$sm\README.txt", "$sm", `
             "$commonMenu\Kompou Start Menu Example\Kompou Start Menu Example.lnk", `
             "$commonMenu\Kompou Start Menu Example\README.lnk", "$commonMenu\Kompou Start Menu Example" `
      -RegistryKeys "HKCU:\Software\Kompou examples\StartMenu"
}

if ($Level -eq "full") {
    # examples/desktop-app: the program and a shortcut directly in the Start menu of all users.
    $de = "$env:ProgramFiles\Kompou Desktop Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/desktop-app-example.msi" -LogDir $LogDir `
      -Paths "$de\app.cmd", "$de", "$env:ProgramData\Microsoft\Windows\Start Menu\Programs\Kompou Desktop Example.lnk" `
      -RegistryKeys "HKCU:\Software\Kompou examples\Desktop"
}

if ($Level -eq "full") {
    # One package, three folders: Program Files, Common Files (shared DLL) and ProgramData (assets).
    $mf = "$env:ProgramFiles\Kompou Multi-Folder Example"
    $mfShared = "$env:CommonProgramFiles\Kompou examples"
    $mfData = "$env:ProgramData\Kompou Multi-Folder Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/multi-folder.msi" -LogDir $LogDir `
      -Paths "$mf\app.cmd", "$mf", "$mfShared\Shared\kompou-example-shared.dll", "$mfShared\Shared", "$mfShared", `
             "$mfData\assets\manifest.json", "$mfData\assets\levels\level1.txt", "$mfData\assets\text\ja.txt", `
             "$mfData\assets\levels", "$mfData\assets", "$mfData" `
      -RegistryKeys "HKLM:\Software\Kompou examples\MultiFolder", "HKLM:\Software\Kompou examples"
}

if ($Level -eq "full") {
    # AppSearch results end up in the .ini file (IniFile table).
    ./tests/smoke/roundtrip.ps1 -Msi "$out/10-ini-search.msi" -LogDir $LogDir `
      -Paths "$env:ProgramFiles\Sample Ini Search\settings.ini", "$env:ProgramFiles\Sample Ini Search" `
      -LogPatterns "Property\(S\): WINDOWS_PRODUCT_NAME = Windows", "Property\(S\): NOTEPAD_EXE = .*notepad\.exe", `
                   "Property\(S\): FONTS_DIR = .*Fonts"
}

if ($Level -eq "full") {
    # Feature and component conditions, twice: the defaults, then server mode with the extras
    # and without the docs. The permanent FirstInstall value survives the uninstall.
    $cond = "$env:ProgramFiles\Sample Conditions"
    $condKey = "HKLM:\Software\Kompou samples\Conditions"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/11-conditions.msi" -LogDir $LogDir `
      -Paths "$cond\app.txt", "$cond\settings.ini", "$cond\readme.txt", "$cond" `
      -RegistryKeys "$condKey\Client", "$condKey" -AbsentPaths "$cond\extras.txt" -AbsentRegistryKeys "$condKey\Server" `
      -KeptRegistryKeys "$condKey (kept)"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/11-conditions.msi" -LogDir $LogDir `
      -Properties "MODE=server", "EXTRAS=1", "NODOCS=1" `
      -Paths "$cond\app.txt", "$cond\settings.ini", "$cond\extras.txt", "$cond" `
      -RegistryKeys "$condKey\Server", "$condKey" -AbsentPaths "$cond\readme.txt" -AbsentRegistryKeys "$condKey\Client" `
      -KeptRegistryKeys "$condKey (kept)"
}

if ($Level -eq "full") {
    # Permissions (MsiLockPermissionsEx): users may write the log folder and the settings key; only
    # administrators (and SYSTEM) can read the notes, which no longer inherit from ProgramData.
    $perm = "$env:ProgramData\Sample Permissions"
    $permKey = "HKLM:\Software\Kompou samples\Permissions"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/12-permissions.msi" -LogDir $LogDir `
      -Paths "$env:ProgramFiles\Sample Permissions\app.txt", "$env:ProgramFiles\Sample Permissions", `
             "$perm\Logs", "$perm\admin-notes.txt", "$perm" `
      -RegistryKeys $permKey `
      -Acls "$perm\Logs|\(A;OICI;0x1301bf;;;BU\)", `
            "$perm\admin-notes.txt|D:P[^(]*\(A;;FA;;;(SY|BA)\)\(A;;FA;;;(SY|BA)\)$", `
            "$permKey|\(A;CI;[^;]+;;;BU\)"
}

if ($Level -eq "full") {
    # A font (RegisterFonts) and a type library with its interface (RegisterTypeLibraries).
    ./tests/smoke/roundtrip.ps1 -Msi "$out/13-fonts-typelib.msi" -LogDir $LogDir `
      -Paths "$env:windir\Fonts\kompou-sample.ttf", "$env:ProgramFiles\Sample Fonts and Type Library\kompou-sample.tlb", `
             "$env:ProgramFiles\Sample Fonts and Type Library" `
      -RegistryValues "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts|=kompou-sample\.ttf$" `
      -RegistryKeys "HKLM:\SOFTWARE\Classes\TypeLib\{58525714-16CE-4CB2-862B-243D75498D1E}", `
                    "HKLM:\SOFTWARE\Classes\Interface\{955D0305-2609-426F-9093-8C815FDA2D2D}"
}

if ($Level -eq "full") {
    # A copy of an installed file (DuplicateFile), and the settings an "older version" left in
    # ProgramData moved into the new data folder (MoveFile); removeFiles deletes them on uninstall.
    $cm = "$env:ProgramFiles\Sample Copy Move"
    $cmData = "$env:ProgramData\Sample Copy Move"
    $cmOld = "$env:ProgramData\Sample Copy Move (old)"
    New-Item -ItemType Directory -Force -Path $cmOld | Out-Null
    Set-Content -LiteralPath "$cmOld\user.cfg" -Value "theme=dark"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/14-copy-move-files.msi" -LogDir $LogDir `
      -Paths "$cm\readme.txt", "$cm\Docs\README (copy).txt", "$cm\Docs", "$cm", "$cmData\user.cfg", "$cmData" `
      -AbsentPaths "$cmOld\user.cfg"
    Remove-Item -LiteralPath $cmOld -Recurse -Force
}

if ($Level -eq "full") {
    # Files outside the package: two external cabinets next to the .msi (readme and app in
    # the first, the imported tree in the second), then an uncompressed source image.
    $sm = "$env:ProgramFiles\Sample Media"
    $smPaths = "$sm\readme.txt", "$sm\app.txt", "$sm\a.txt", "$sm\sub\b.txt", "$sm\sub", "$sm"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/15-media.msi" -LogDir $LogDir -Paths $smPaths
    ./tests/smoke/roundtrip.ps1 -Msi "$out/loose/15-media.msi" -LogDir "$LogDir/uncompressed" -Paths $smPaths
}

if ($Level -eq "full") {
    # Native actions of the CA host, per machine: a firewall rule for the program on the port
    # given on the command line, a nightly task as LocalSystem and a logon task for all users.
    $fw = "$env:ProgramFiles\Sample Firewall Tasks"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/17-firewall-tasks.msi" -LogDir $LogDir -Properties "PORT=9000" `
      -Paths "$fw\sample-server.exe", "$fw" `
      -FirewallRules "Kompou Sample Server" `
      -ScheduledTasks "\Kompou samples\Sample Server Maintenance", "\Kompou samples\Sample Server Check" `
      -LogPatterns "kompou: added firewall rule 'Kompou Sample Server'", `
                   "kompou: registered scheduled task \\Kompou samples\\Sample Server Maintenance \(runs as [^)]*SYSTEM\)"
}

if ($Level -eq "full") {
    # Representative products (docs/cookbook.md, "Product shapes"); the per-user one is below.
    # Desktop application: Start menu and desktop shortcuts, its own file type; then again
    # without the desktop shortcut (DESKTOP_SHORTCUT=0).
    $da = "$env:ProgramFiles\Cookbook Desktop App"
    $daMenu = "$commonMenu\Cookbook Desktop App"
    $daCommon = @("$da\cookbook-desktop-app.exe", "$da\readme.txt", "$da",
                  "$daMenu\Cookbook Desktop App.lnk", "$daMenu\Read me.lnk", $daMenu)
    $daKeys = "$classes\.kompounote", "$classes\KompouCookbook.Note.1\shell\open\command", "HKCU:\Software\Kompou cookbook\Desktop App"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/desktop-app.msi" -LogDir $LogDir `
      -Paths ($daCommon + "$env:PUBLIC\Desktop\Cookbook Desktop App.lnk") -RegistryKeys $daKeys
    ./tests/smoke/roundtrip.ps1 -Msi "$out/desktop-app.msi" -LogDir $LogDir -Properties "DESKTOP_SHORTCUT=0" `
      -Paths $daCommon -RegistryKeys $daKeys -AbsentPaths "$env:PUBLIC\Desktop\Cookbook Desktop App.lnk"
}

if ($Level -eq "full") {
    # Service: running as LocalService, users may start and stop it; a data folder in ProgramData.
    $cs = "$env:ProgramFiles\Cookbook Service"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/service-product.msi" -LogDir $LogDir `
      -Paths "$cs\sample-service.exe", "$cs\settings.ini", "$cs", "$env:ProgramData\Cookbook Service" `
      -Services "KompouCookbookService" -RunningServices "KompouCookbookService" `
      -Acls "service:KompouCookbookService|\(A;;LCRPWP;;;BU\)", "$env:ProgramData\Cookbook Service|\(A;OICI;0x1301bf;;;LS\)"
}

if ($Level -eq "full") {
    # In-process COM server: another process creates the class by CLSID and by ProgId.
    $com = "$env:ProgramFiles\Cookbook COM Server"
    $clsid = "{6E0F2B4A-93D1-4C57-8A2E-5B1D7C3F9E60}"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/com-server.msi" -LogDir $LogDir `
      -Paths "$com\sample-com-server.dll", "$com\readme.txt", "$com" `
      -RegistryValues "$classes\CLSID\$clsid\InprocServer32|^ThreadingModel=Both$" `
      -RegistryKeys "$classes\CLSID\$clsid", "$classes\KompouCookbook.Greeter.1", "$classes\KompouCookbook.Greeter" `
      -ComClasses $clsid, "KompouCookbook.Greeter"
}

if ($Level -eq "full") {
    # Several features: the defaults (no samples), then only some of them, with the tools
    # in another folder (ADDLOCAL, TOOLSFOLDER).
    $mfp = "$env:ProgramFiles\Cookbook Multi-Feature"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/multi-feature-product.msi" -LogDir $LogDir `
      -Paths "$mfp\app.txt", "$mfp\Documentation\readme.txt", "$mfp\Documentation", "$mfp\Plug-ins\client-plugin.txt", `
             "$mfp\Plug-ins\plugins.ini", "$mfp\Plug-ins", "$mfp\Tools\tool.txt", "$mfp\Tools", "$mfp" `
      -AbsentPaths "$mfp\Samples"
    $mfpTools = "$env:SystemDrive\Cookbook Tools"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/multi-feature-product.msi" -LogDir $LogDir `
      -Properties "ADDLOCAL=Core,Samples,Tools", "TOOLSFOLDER=$mfpTools" `
      -Paths "$mfp\app.txt", "$mfp\Samples\a.txt", "$mfp\Samples\b.txt", "$mfp\Samples", "$mfp", `
             "$mfpTools\tool.txt", "$mfpTools" `
      -AbsentPaths "$mfp\Documentation", "$mfp\Plug-ins", "$mfp\Tools"
}

if ($Level -ne "cross") {
    # Per-user packages: Start menu shortcuts with HKCU key paths.
    if ($Level -eq "full") {
        ./tests/smoke/roundtrip.ps1 -Msi "$out/per-user-product.msi" -LogDir $LogDir `
          -Paths "$env:LOCALAPPDATA\Programs\Cookbook Per-User\app.txt", "$env:LOCALAPPDATA\Programs\Cookbook Per-User", `
                 "$menu\Cookbook Per-User\Cookbook Per-User.lnk", "$menu\Cookbook Per-User" `
          -RegistryKeys "HKCU:\Software\Kompou cookbook\Per-User"
    }
    ./tests/smoke/roundtrip.ps1 -Msi "$out/02-per-user-shortcut.msi" -LogDir $LogDir `
      -Paths "$env:LOCALAPPDATA\Programs\Sample Per-User\app.txt", "$env:LOCALAPPDATA\Programs\Sample Per-User", `
             "$menu\Sample Per-User\Sample App.lnk", "$menu\Sample Per-User" `
      -RegistryKeys "HKCU:\Software\Kompou samples\PerUser", "HKCU:\Software\Kompou samples"
}

if ($Level -eq "full") {
    # Edited XML and JSON configuration files (PORT from the command line).
    $ce = "$env:LOCALAPPDATA\Programs\Sample Config Edits"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/16-config-edits.msi" -LogDir $LogDir -Properties "PORT=9000" `
      -Paths "$ce\app.config", "$ce\appsettings.json", "$ce" `
      -FileContents "$ce\app.config|<add key=`"Port`" value=`"9000`" />", `
                    "$ce\app.config|<add key=`"DataFolder`" value=`"[^`"]*\\Sample Config Edits\\data`"", `
                    "$ce\appsettings.json|`"Default`": `"Information`"", "$ce\appsettings.json|`"Port`": 9000"
    # Edits of files the package does not install (undone on uninstall), a task of the
    # installing user, closeApplications, and the rollback of all of them.
    ./tests/smoke/native.ps1 -Msi "$out/native-per-user.msi" -LogDir "$LogDir/native"
    if ($LASTEXITCODE -ne 0) { throw "native.ps1 failed (logs in $LogDir/native)" }
}

if ($Level -eq "full") {
    # Japanese names in a code page 932 package.
    $jp = "$env:LOCALAPPDATA\Programs\Kompou 日本語テスト"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/japanese-932.msi" -LogDir $LogDir `
      -Paths "$jp\資料\説明書.txt", "$jp", "$menu\Kompou 日本語テスト\説明書.lnk", "$menu\Kompou 日本語テスト" `
      -RegistryKeys "HKCU:\Software\Kompou tests\日本語", "HKCU:\Software\Kompou tests"
}

if ($Level -eq "full") {
    # The German build of examples/localized-msi (--culture de-DE): names from strings/de-DE.json.
    $de = "$env:ProgramFiles\Kompou Lokalisierungsbeispiel"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/localized-msi-de-DE.msi" -LogDir $LogDir `
      -Paths "$de\Übersicht\LIESMICH.txt", "$de\Übersicht", "$de\app.cmd", "$de"
}

if ($Level -ne "cross") {
    # Per-user package with script custom actions.
    $app = "$env:LOCALAPPDATA\Programs\Kompou Full Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/full.msi" -LogDir $LogDir `
      -Paths "$app\bin\hello.cmd", "$app\bin", "$app\Documentation\guide.md", "$app\Documentation", "$app\README.txt", "$app", `
             "$menu\Kompou Full Example\Kompou Hello.lnk", "$menu\Kompou Full Example" `
      -RegistryKeys "HKCU:\Software\Kompou examples\Full\Empty", "HKCU:\Software\Kompou examples\Full", "HKCU:\Software\Kompou examples" `
      -EnvironmentVariables "User:KOMPOU_FULL_EXAMPLE_HOME" `
      -LogPatterns "kompou: \[CheckEnvironment\] installing into", "kompou: \[RecordInstall\] recorded install of version 1.0.0"
}

if ($Level -eq "full") {
    # Hidden properties and hidden CustomActionData never reach the log; deferred scripts still
    # get their data (the script logs only its length).
    ./tests/smoke/roundtrip.ps1 -Msi "$out/hidden-data.msi" -LogDir $LogDir `
      -Paths "$env:LOCALAPPDATA\Programs\Kompou hidden data test\hello.txt", "$env:LOCALAPPDATA\Programs\Kompou hidden data test" `
      -LogPatterns "kompou: \[Visible\] deferred: \d+ characters", "kompou: \[Secret\] deferred: 17 characters", `
                   "kompou: \[Explicit\] deferred: 44 characters", "Property\(S\): DB_PASSWORD = \*{10}", `
                   "Action=Secret,.*CustomActionData=\*{10}" `
      -AbsentLogPatterns "not-a-real-secret", "token=\{", "defineCustomAction"
}

if ($Level -ne "cross") {
    # x86 package: the 32-bit CA host runs in the WOW64 custom action server. (ARM64 packages
    # cannot be installed on an x64 runner; platform.arm64 builds and ICE-validates them.)
    ./tests/smoke/roundtrip.ps1 -Msi "$out/platform-x86.msi" -LogDir $LogDir `
      -Paths "$env:LOCALAPPDATA\Programs\Kompou platform test\hello.txt", "$env:LOCALAPPDATA\Programs\Kompou platform test" `
      -LogPatterns "kompou: \[Detect\] first install", "kompou: \[Note\] deferred: "
}

# A user who controls the immediate phase forges the CustomActionData of a deferred script action: a forged script must
# be ignored, and an action without embedded code refused.
if ($Level -ne "cross") {
    ./tests/security/tamper.ps1 -Msi "$out/platform-x64.msi" -WorkDir "$LogDir/tamper-x64"
    ./tests/security/tamper.ps1 -Msi "$out/platform-x86.msi" -WorkDir "$LogDir/tamper-x86"
}

# The packages of another kompou (macOS, Linux), installed by msi.dll as Windows' own: the files, the shortcuts, the
# registry, and the script custom actions with the CA hosts embedded there.
if ($Level -eq "cross") {
    $commonMenu = "$env:ProgramData\Microsoft\Windows\Start Menu\Programs"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/01-minimal.msi" -LogDir $LogDir `
        -Paths "$env:ProgramFiles\Sample Minimal\app.txt", "$env:ProgramFiles\Sample Minimal"
    $sm = "$env:ProgramFiles\Kompou Start Menu Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/start-menu.msi" -LogDir $LogDir `
        -Paths "$sm\app.cmd", "$sm\README.txt", "$sm", `
               "$commonMenu\Kompou Start Menu Example\Kompou Start Menu Example.lnk", `
               "$commonMenu\Kompou Start Menu Example\README.lnk", "$commonMenu\Kompou Start Menu Example" `
        -RegistryKeys "HKCU:\Software\Kompou examples\StartMenu"
    $mf = "$env:ProgramFiles\Kompou Multi-Folder Example"
    $mfShared = "$env:CommonProgramFiles\Kompou examples"
    $mfData = "$env:ProgramData\Kompou Multi-Folder Example"
    ./tests/smoke/roundtrip.ps1 -Msi "$out/multi-folder.msi" -LogDir $LogDir `
        -Paths "$mf\app.cmd", "$mf", "$mfShared\Shared\kompou-example-shared.dll", "$mfShared\Shared", "$mfShared", `
               "$mfData\assets\manifest.json", "$mfData\assets\levels\level1.txt", "$mfData\assets\text\ja.txt", `
               "$mfData\assets\levels", "$mfData\assets", "$mfData" `
        -RegistryKeys "HKLM:\Software\Kompou examples\MultiFolder", "HKLM:\Software\Kompou examples"
    # Built only where the CA hosts were embedded (build-all.mjs skips them otherwise).
    if (Test-Path "$out/platform-x64.msi") {
        ./tests/smoke/roundtrip.ps1 -Msi "$out/platform-x64.msi" -LogDir $LogDir `
            -Paths "$env:LOCALAPPDATA\Programs\Kompou platform test\hello.txt", "$env:LOCALAPPDATA\Programs\Kompou platform test" `
            -LogPatterns "kompou: \[Detect\] first install", "kompou: \[Note\] deferred: "
    }
    if (Test-Path "$out/platform-x86.msi") {
        ./tests/smoke/roundtrip.ps1 -Msi "$out/platform-x86.msi" -LogDir $LogDir `
            -Paths "$env:LOCALAPPDATA\Programs\Kompou platform test\hello.txt", "$env:LOCALAPPDATA\Programs\Kompou platform test" `
            -LogPatterns "kompou: \[Detect\] first install", "kompou: \[Note\] deferred: "
    }
}
Write-Host "roundtrip-all: $Level passed"

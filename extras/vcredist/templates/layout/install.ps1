<#
.SYNOPSIS
Installs the product of this folder and, before it, the Visual C++ runtime it needs.

.DESCRIPTION
The setup folder that extras\vcredist\make-template.bat of Kompou writes:

  install.cmd     double-click: runs this script and waits for a key
  install.ps1     this script
  uninstall.cmd   removes the product (not the runtime, which other programs use too)
  setup.json      the product: its .msi, the runtime's architecture and minimum version
  <product>.msi   the package, with a prerequisite check of the runtime
  redist\         vc_redist.<arch>.exe, the Visual C++ v14 Redistributable

Steps:
  1. Without administrator rights, starts itself again elevated (the runtime and per-machine
     packages need them).
  2. Reads the installed runtime's Version (HKLM, 32-bit registry view). When it is the minimum
     version or newer, vc_redist is skipped, as Microsoft recommends.
  3. Runs vc_redist /install /quiet /norestart. 0 and 1638 (the same or a newer version is
     installed) go on; 3010 goes on and asks for a restart at the end; anything else stops.
  4. Installs the .msi with msiexec (/qb, or /qn with -Quiet), with the -Properties given.

Logs go to -LogDir (default %TEMP%\<product>-setup-<time>).
Exit code: 0 = installed, 3010 = installed and Windows must restart, otherwise the exit code of
the step that failed (1603 = a fatal error; see the log it names), 1602 = cancelled.
Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File install.ps1 -Quiet -Properties 'INSTALLFOLDER=D:\Apps\Demo\'
#>
param(
    # msiexec /qn instead of /qb, and no questions: for deployment tools.
    [switch] $Quiet,
    # Windows Installer properties for the .msi, e.g. 'INSTALLFOLDER=D:\Apps\Demo\'.
    [string[]] $Properties = @(),
    # Remove the product instead (uninstall.cmd). The runtime stays.
    [switch] $Uninstall,
    [string] $LogDir,
    # Do not start again elevated (a deployment tool that runs it elevated, or tests).
    [switch] $NoElevate,
    # Another vc_redist or msiexec (tests).
    [string] $RedistPath,
    [string] $MsiexecPath = (Join-Path $env:SystemRoot "System32\msiexec.exe"),
    # Set when this script started itself elevated: wait for a key before the window closes.
    [switch] $Relaunched
)
$ErrorActionPreference = "Stop"
$Here = $PSScriptRoot
$Japanese = ($PSUICulture -like "ja*") -and -not $env:KOMPOU_E2E_ENGLISH
function T([string] $en, [string] $ja) { if ($Japanese) { return $ja } else { return $en } }
function Say([string] $text, [string] $color = "") { if ($color) { Write-Host $text -ForegroundColor $color } else { Write-Host $text } }

$setup = Get-Content -LiteralPath (Join-Path $Here "setup.json") -Raw -Encoding UTF8 | ConvertFrom-Json
$msi = Join-Path $Here $setup.msi
if (-not $RedistPath) { $RedistPath = Join-Path $Here $setup.redist }
if (-not $LogDir) { $LogDir = Join-Path $env:TEMP ("{0}-setup-{1}" -f [IO.Path]::GetFileNameWithoutExtension($setup.msi), (Get-Date -Format "yyyyMMdd-HHmmss")) }
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null

Say "$($setup.product)" "Cyan"

# 1. Elevation
$admin = ([Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin -and -not $NoElevate) {
    Say (T "Asking for administrator rights..." "管理者の権限を求めています...")
    # The same parameters as a command (-File cannot pass a list), encoded so that no quoting is lost.
    $q = { param($s) "'" + $s.Replace("'", "''") + "'" }
    $command = "& $(& $q $PSCommandPath) -LogDir $(& $q $LogDir) -Relaunched"
    if ($Quiet) { $command += " -Quiet" }
    if ($Uninstall) { $command += " -Uninstall" }
    if ($Properties.Count) { $command += " -Properties @(" + (($Properties | ForEach-Object { & $q $_ }) -join ",") + ")" }
    $command += "; exit `$LASTEXITCODE"
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))
    try { $p = Start-Process -FilePath powershell.exe -ArgumentList "-NoProfile -ExecutionPolicy Bypass -EncodedCommand $encoded" -Verb RunAs -Wait -PassThru }
    catch { Say (T "Administrator rights were not given; nothing was installed." "管理者の権限が得られなかったため、何もインストールしていません。") "Red"; exit 1602 }
    Say ((T "Finished with exit code {0}. Logs: {1}" "終了コード {0} で終わりました。ログ: {1}") -f $p.ExitCode, $LogDir)
    exit $p.ExitCode
}

function Finish([int] $code) {
    if ($Relaunched -and -not $Quiet) { [void] (Read-Host (T "Press Enter to close this window" "Enter キーでこのウィンドウを閉じます")) }
    exit $code
}

# msiexec with the command line as Windows Installer wants it: paths and values in quotes.
function Invoke-Msiexec([string[]] $arguments, [string] $log) {
    $line = @($arguments) + @($(if ($Quiet) { "/qn" } else { "/qb" }), "/l*v", "`"$log`"")
    foreach ($p in $Properties) {
        $name, $value = $p -split "=", 2
        $line += "$name=`"$($value.Trim('"'))`""
    }
    $p = Start-Process -FilePath $MsiexecPath -ArgumentList ($line -join " ") -Wait -PassThru
    return $p.ExitCode
}

function Show-MsiResult([int] $code, [string] $log) {
    switch ($code) {
        0 { Say (T "  done" "  完了") "Green" }
        3010 { Say (T "  done; Windows must restart to finish" "  完了。完了には Windows の再起動が必要です") "Yellow" }
        1602 { Say (T "  cancelled" "  取り消されました") "Yellow" }
        default { Say ((T "  failed with exit code {0}; see {1}" "  終了コード {0} で失敗しました。ログ: {1}") -f $code, $log) "Red" }
    }
}

if ($Uninstall) {
    Say ((T "Removing {0} (the Visual C++ runtime stays: other programs use it too)" "{0} を削除します（Visual C++ ランタイムは他のプログラムも使うので残します）") -f $setup.msi)
    $log = Join-Path $LogDir "uninstall.log"
    $code = Invoke-Msiexec @("/x", "`"$msi`"") $log
    Show-MsiResult $code $log
    Finish $code
}

# 2. The installed runtime
$restart = $false
$installed = $null
$base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry32)
try {
    $key = $base.OpenSubKey($setup.registryKey)
    if ($key) { try { $installed = $key.GetValue("Version") } finally { $key.Dispose() } }
} finally { $base.Dispose() }
$min = [version] "$($setup.minVersion).0.0"
$have = $null
if ($installed -match '^v?(\d+)\.(\d+)\.(\d+)') { $have = [version] "$($Matches[1]).$($Matches[2]).$($Matches[3])" }
Say ((T "Visual C++ runtime ({0}), {1} or later" "Visual C++ ランタイム（{0}）、{1} 以降") -f $setup.arch, $setup.minVersion)
if ($have -and $have -ge $min) {
    Say ((T "  {0} is installed: skipped" "  {0} が入っています: 省きます") -f $installed) "Green"
} else {
    if ($have) { Say ((T "  {0} is installed, which is older" "  {0} が入っていますが古い版です") -f $installed) }
    if (-not (Test-Path -LiteralPath $RedistPath)) {
        Say ((T "  {0} is missing; get it from {1}" "  {0} がありません。{1} から入手してください") -f $RedistPath, $setup.url) "Red"
        Finish 2
    }
    $log = Join-Path $LogDir "vc_redist.log"
    Say ((T "  installing {0}..." "  {0} をインストールしています...") -f (Split-Path -Leaf $RedistPath))
    $p = Start-Process -FilePath $RedistPath -ArgumentList "/install /quiet /norestart /log `"$log`"" -Wait -PassThru
    $code = $p.ExitCode
    if (@($setup.successCodes) -contains $code) {
        Say ((T "  done (exit code {0})" "  完了（終了コード {0}）") -f $code) "Green"
    } elseif (@($setup.restartCodes) -contains $code) {
        Say ((T "  done; Windows must restart to finish (exit code {0})" "  完了。完了には Windows の再起動が必要です（終了コード {0}）") -f $code) "Yellow"
        $restart = $true
    } else {
        Say ((T "  failed with exit code {0}; the product was not installed. See {1}" "  終了コード {0} で失敗しました。製品はインストールしていません。ログ: {1}") -f $code, $log) "Red"
        Finish $code
    }
}

# 4. The product
Say ((T "Installing {0}" "{0} をインストールします") -f $setup.msi)
$log = Join-Path $LogDir "install.log"
$code = Invoke-Msiexec @("/i", "`"$msi`"") $log
Show-MsiResult $code $log
if ($code -eq 0 -and $restart) { $code = 3010 }
if ($code -eq 3010) { Say (T "Restart Windows to finish the installation." "インストールを終えるには Windows を再起動してください。") "Yellow" }
Finish $code

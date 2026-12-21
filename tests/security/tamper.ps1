# Tampering test for deferred script custom actions. Run by test.yml and release-windows.yml for the
# x64, x86 and ARM64 CA hosts, and by scripts/build-release.bat --install-tests.
#
# Simulates someone who controls the CustomActionData of a deferred script action: the Type 51
# action X_Schedule, which sets property X (= the CustomActionData of deferred action X) to
# "X|~|<data>", is changed to set a forged value. Then the package is installed per-user and the
# verbose log is checked.
#
#   A  code in CustomActionData  -> must not run; the embedded script runs with it as its data
#   B  CustomActionData names an action that has no embedded script -> the install must fail
#
# Use a per-user package with a deferred script action, e.g. tests/platforms/custom-actions.ts
# (deferred action "Note", whose script logs "<mode>: <data>"), built by ctest as platform-x64.msi:
#
#   pwsh tests/security/tamper.ps1 -Msi build/x64/tests/out/platform-x64.msi
#
# Packages built by a kompou older than CA host protocol 2 ran code that CustomActionData carried
# (JSON with a "script" member then); this test guards against that hole coming back.
#
# The copies are changed, never the original. Each install is undone (A: uninstalled, B: rolled back).
param(
    [Parameter(Mandatory)] [string] $Msi,
    [string] $Action = "Note",
    [string] $WorkDir = (Join-Path $env:TEMP "kompou-tamper")
)
$ErrorActionPreference = "Stop"
$Msi = (Resolve-Path $Msi).Path
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$installer = New-Object -ComObject WindowsInstaller.Installer
# The Windows Installer objects have no type information for PowerShell, so they are called through
# IDispatch. Arguments are unwrapped first: a PowerShell value (e.g. a path from Join-Path) is
# wrapped in a PSObject, which COM rejects with DISP_E_TYPEMISMATCH.
function ComArgs($arguments) {
    if ($null -eq $arguments) { return , $null }
    $raw = New-Object object[] $arguments.Count
    for ($i = 0; $i -lt $arguments.Count; $i++) { $raw[$i] = $arguments[$i].psobject.BaseObject }
    return , $raw
}
function Invoke($o, [string] $method, $arguments = $null) {
    $o = $o.psobject.BaseObject
    $o.GetType().InvokeMember($method, 'InvokeMethod', $null, $o, (ComArgs $arguments))
}
function SetProperty($o, [string] $name, $arguments) {
    $o = $o.psobject.BaseObject
    [void] $o.GetType().InvokeMember($name, 'SetProperty', $null, $o, (ComArgs $arguments))
}

# Copy of $Msi in which <Action>_Schedule sets property <Action> to $value.
function New-TamperedMsi([string] $name, [string] $value) {
    $out = [string] (Join-Path $WorkDir "$name.msi")
    Copy-Item -LiteralPath $Msi -Destination $out -Force
    $db = Invoke $installer 'OpenDatabase' @($out, 1)  # msiOpenDatabaseModeTransact
    $view = Invoke $db 'OpenView' @("SELECT * FROM ``CustomAction`` WHERE ``Action`` = '${Action}_Schedule'")
    Invoke $view 'Execute' | Out-Null
    $rec = Invoke $view 'Fetch'
    if (-not $rec) { throw "$Msi has no ${Action}_Schedule action (is '$Action' a deferred script action?)" }
    SetProperty $rec 'IntegerData' @(2, 51)                       # Type 51: set a property
    SetProperty $rec 'StringData' @(3, $Action)                   # Source: the property = CustomActionData of $Action
    SetProperty $rec 'StringData' @(4, '[KompouTamperedData]')     # Target: formatted text, so the value is not written here
    Invoke $view 'Modify' @(2, $rec) | Out-Null                   # msiViewModifyUpdate
    Invoke $view 'Close' | Out-Null
    # The forged value lives in a property: [Property] expands to the value as is, while braces and
    # brackets written in the formatted text itself can be interpreted.
    $insert = Invoke $db 'OpenView' @('INSERT INTO `Property` (`Property`, `Value`) VALUES (?, ?)')
    $prop = Invoke $installer 'CreateRecord' @(2)
    SetProperty $prop 'StringData' @(1, 'KompouTamperedData')
    SetProperty $prop 'StringData' @(2, $value)
    Invoke $insert 'Execute' @($prop) | Out-Null
    Invoke $insert 'Close' | Out-Null
    [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($insert)
    Invoke $db 'Commit' | Out-Null
    [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($view)
    [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($db)
    return $out
}

function Install([string] $path) {
    $log = [IO.Path]::ChangeExtension($path, ".log")
    $p = Start-Process msiexec.exe -ArgumentList "/i", "`"$path`"", "/qn", "/l*v", "`"$log`"" -Wait -PassThru
    return [pscustomobject]@{ ExitCode = $p.ExitCode; Log = (Get-Content -LiteralPath $log -Raw -Encoding Unicode); LogPath = $log }
}

$failures = 0
function Check([bool] $ok, [string] $what) {
    if ($ok) { Write-Host "  PASS  $what" -ForegroundColor Green }
    else { Write-Host "  FAIL  $what" -ForegroundColor Red; $script:failures++ }
}

# A: the forged code must not run.
Write-Host "A: CustomActionData carries code"
$a = New-TamperedMsi "tamper-a" ($Action + "|~|module.exports = (s) => s.log('INJECTED');")
$r = Install $a
Check ($r.ExitCode -eq 0) "install succeeds (exit code $($r.ExitCode))"
Check ($r.Log -notmatch "kompou: \[$Action\] INJECTED") "the forged code did not run"
Check ($r.Log -match "kompou: \[$Action\] deferred: module\.exports") "the embedded script ran with the forged code as its data"
Write-Host "  log: $($r.LogPath)"
if ($r.ExitCode -eq 0) { Start-Process msiexec.exe -ArgumentList "/x", "`"$a`"", "/qn" -Wait | Out-Null }

# B: an action without embedded code must be refused.
Write-Host "B: CustomActionData names an action without an embedded script"
$b = New-TamperedMsi "tamper-b" "Evil|~|x"
$r = Install $b
Check ($r.ExitCode -eq 1603) "install fails and rolls back (exit code $($r.ExitCode))"
Check ($r.Log -match "no embedded script for deferred action 'Evil'") "the host refused the unknown action"
Write-Host "  log: $($r.LogPath)"
if ($r.ExitCode -eq 0) { Start-Process msiexec.exe -ArgumentList "/x", "`"$b`"", "/qn" -Wait | Out-Null }

if ($failures) { throw "$failures tampering check(s) failed (logs in $WorkDir)" }
Write-Host "all checks passed" -ForegroundColor Green

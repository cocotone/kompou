# Install -> verify -> uninstall -> verify no leftovers. Used by CI (the runner is elevated).
#
# Everything listed must exist after the install and be gone after the uninstall:
#   -Paths                files and folders
#   -RegistryKeys         registry keys (PowerShell paths, e.g. "HKCU:\Software\Me\App")
#   -EnvironmentVariables "User:NAME" or "Machine:NAME"
#   -PathEntries          "User:C:\dir" or "Machine:C:\dir" (an entry of the PATH variable)
#   -Services             Windows service names (after install they must also be running when
#                         listed in -RunningServices)
#   -FirewallRules        display names of Windows Firewall rules
#   -ScheduledTasks       scheduled tasks with their folder, e.g. "\My Company\Nightly cleanup"
#   -ComClasses           CLSIDs ("{...}") or ProgIds of COM classes that a program can create
#                         (checked in another PowerShell process, so that this one does not keep an
#                         in-process server loaded during the uninstall)
# -AbsentPaths and -AbsentRegistryKeys must not exist after the install (a condition left them out).
# -KeptRegistryKeys must exist after the install and still exist after the uninstall (permanent
# components); the script deletes them at the end.
# -RegistryValues ("<key>|<regex>") must exist after the install and be gone after the uninstall:
# a value of the key whose "name=data" matches the regex.
# -Properties ("NAME=value") are passed to the install.
# -Acls ("<target>|<regex>") checks permissions after the install: the SDDL of a file, folder or
# registry key (a PowerShell path), or of a service ("service:<name>"), must match the regex.
# -LogPatterns are regexes that the verbose install log must match; -AbsentLogPatterns are regexes
# it must not match (e.g. the value of a hidden property).
# -FileContents ("<file>|<regex>") checks the text of a file after the install (e.g. an edited
# configuration file).
#
#   pwsh tests/smoke/roundtrip.ps1 -Msi out/full.msi -Paths "$env:LOCALAPPDATA\Programs\Kompou Full Example" `
#        -RegistryKeys "HKCU:\Software\Kompou examples" -EnvironmentVariables "User:KOMPOU_FULL_EXAMPLE_HOME"
param(
    [Parameter(Mandatory)] [string] $Msi,
    [string[]] $Paths = @(),
    [string[]] $RegistryKeys = @(),
    [string[]] $EnvironmentVariables = @(),
    [string[]] $PathEntries = @(),
    [string[]] $Services = @(),
    [string[]] $RunningServices = @(),
    [string[]] $FirewallRules = @(),
    [string[]] $ScheduledTasks = @(),
    [string[]] $ComClasses = @(),
    [string[]] $FileContents = @(),
    [string[]] $LogPatterns = @(),
    [string[]] $AbsentLogPatterns = @(),
    [string[]] $AbsentPaths = @(),
    [string[]] $AbsentRegistryKeys = @(),
    [string[]] $KeptRegistryKeys = @(),
    [string[]] $Properties = @(),
    [string[]] $Acls = @(),
    [string[]] $RegistryValues = @(),
    [string] $LogDir = "."
)
$ErrorActionPreference = "Stop"
$name = [IO.Path]::GetFileNameWithoutExtension($Msi)
$msiFull = (Resolve-Path $Msi).Path
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null

function Invoke-Msiexec([string[]] $arguments) {
    $p = Start-Process msiexec.exe -ArgumentList $arguments -Wait -PassThru
    return $p.ExitCode
}

# The checks are shared with the sandbox E2E test of the release zip (extras\sandbox-e2e).
. (Join-Path $PSScriptRoot "..\..\extras\sandbox-e2e\guest\Checks.ps1")
$expected = ConvertTo-ExpectItems @{
    Paths = $Paths; RegistryKeys = $RegistryKeys; RegistryValues = $RegistryValues
    EnvironmentVariables = $EnvironmentVariables; PathEntries = $PathEntries; Services = $Services
    FirewallRules = $FirewallRules; ScheduledTasks = $ScheduledTasks; ComClasses = $ComClasses
    RunningServices = $RunningServices
}

# Several round trips of one package (with different -Properties) get their own logs.
$tag = if ($Properties) { "." + (($Properties -join "_") -replace '[^A-Za-z0-9_=-]', '') } else { "" }
$installLog = Join-Path $LogDir "$name$tag.install.log"
$propertyArgs = @($Properties | ForEach-Object { $n, $v = $_ -split "=", 2; "$n=`"$v`"" })
$rc = Invoke-Msiexec (@("/i", "`"$msiFull`"", "/qn", "/l*v", "`"$installLog`"") + $propertyArgs)
if ($rc -ne 0) { throw "install of $Msi failed with $rc (see $installLog)" }

$missing = @(Get-Mismatches $expected $true)
foreach ($k in $KeptRegistryKeys) { if (-not (Test-Path -LiteralPath $k)) { $missing += "registry key $k" } }
foreach ($p in $AbsentPaths) { if (Test-Path -LiteralPath $p) { $missing += "path $p (must not be installed)" } }
foreach ($k in $AbsentRegistryKeys) { if (Test-Path -LiteralPath $k) { $missing += "registry key $k (must not be installed)" } }
foreach ($spec in $Acls) { $m = Get-AclMismatch $spec; if ($m) { $missing += $m } }
foreach ($spec in $FileContents) { $m = Get-FileContentMismatch $spec; if ($m) { $missing += $m } }
if ($missing) { throw "wrong state after installing ${Msi}:`n  " + ($missing -join "`n  ") }
$logProblems = @(Get-LogPatternMismatches (Read-MsiLog $installLog) $LogPatterns $AbsentLogPatterns)
if ($logProblems) { throw "install log of ${Msi}:`n  " + ($logProblems -join "`n  ") }
Write-Host "installed $Msi"

$uninstallLog = Join-Path $LogDir "$name$tag.uninstall.log"
$rc = Invoke-Msiexec @("/x", "`"$msiFull`"", "/qn", "/l*v", "`"$uninstallLog`"")
if ($rc -ne 0) { throw "uninstall of $Msi failed with $rc (see $uninstallLog)" }

$left = @(Get-Mismatches $expected $false)
$gone = @($KeptRegistryKeys | Where-Object { -not (Test-Path -LiteralPath $_) })
foreach ($k in $KeptRegistryKeys) { Remove-Item -LiteralPath $k -Recurse -Force -ErrorAction SilentlyContinue }
if ($left) { throw "left behind after uninstalling ${Msi}:`n  " + ($left -join "`n  ") }
if ($gone) { throw "removed by uninstalling ${Msi}, but permanent:`n  " + ($gone -join "`n  ") }
Write-Host "uninstalled $Msi, no leftovers"

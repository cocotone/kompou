# Native actions of the CA host (cahost/Native.cpp) in a real installation, per-user package
# (tests/integration/native-per-user.ts): configuration edits of files outside the package, a
# scheduled task of the installing user, closeApplications and the rollback of all of them.
#
#   pwsh tests/smoke/native.ps1 -Msi build/x64/tests/out/native-per-user.msi -LogDir native-logs
#
# 1. A running kompou-close-test.exe is closed (terminated) before the installation starts.
# 2. FAIL=1: the installation fails at its end; the files must be byte for byte as before, the
#    task must not exist, and no backup or record may be left.
# 3. Installation: the edits and the task are there.
# 4. Uninstallation: the files are byte for byte as before, the task and the records are gone.
param(
    [Parameter(Mandatory)] [string] $Msi,
    [string] $LogDir = "."
)
$ErrorActionPreference = "Stop"
$msiFull = (Resolve-Path $Msi).Path
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$dir = Join-Path $env:LOCALAPPDATA "kompou-native-test"
$settings = Join-Path $dir "settings.json"
$webConfig = Join-Path $dir "web.config"
$records = "HKCU:\Software\Kompou\ConfigEdits\{2A92275E-4E16-4690-A4AA-909C6670DD2F}"
$taskPath = "\Kompou tests\"
$taskName = "kompou native test"
$failures = @()

function Invoke-Msiexec([string[]] $arguments) {
    $p = Start-Process msiexec.exe -ArgumentList $arguments -Wait -PassThru
    return $p.ExitCode
}
function Fail([string] $what) {
    Write-Host "FAIL: $what"
    $script:failures += $what
}
function Get-Task { Get-ScheduledTask -TaskPath $taskPath -TaskName $taskName -ErrorAction SilentlyContinue }
function Test-Unchanged([string] $file, [byte[]] $before) {
    $now = [IO.File]::ReadAllBytes($file)
    if ([Convert]::ToBase64String($now) -ne [Convert]::ToBase64String($before)) {
        Fail "$file changed:`n$([Text.Encoding]::UTF8.GetString($now))"
    }
    # The copies for the rollback live in the records (registry), never next to the file.
    if (Test-Path -LiteralPath "$file.kompou-backup") { Fail "$file.kompou-backup was made" }
}

# Files the package edits but does not install.
New-Item -ItemType Directory -Force -Path $dir | Out-Null
[IO.File]::WriteAllText($settings, "{`r`n  `"mode`": `"none`",`r`n  `"legacy`": true,`r`n  `"port`": 80`r`n}`r`n")
[IO.File]::WriteAllText($webConfig, "<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<configuration>`r`n  <appSettings>`r`n" +
    "    <add key=`"Mode`" value=`"none`" />`r`n  </appSettings>`r`n  <system.web>`r`n" +
    "    <compilation debug=`"true`" />`r`n  </system.web>`r`n</configuration>`r`n")
$settingsBefore = [IO.File]::ReadAllBytes($settings)
$webConfigBefore = [IO.File]::ReadAllBytes($webConfig)

# 1 + 2. A program to close, then an installation that fails at its end.
$closeTest = Join-Path $env:TEMP "kompou-close-test.exe"
Copy-Item -LiteralPath "$env:windir\System32\PING.EXE" -Destination $closeTest -Force
$running = Start-Process -FilePath $closeTest -ArgumentList "-n", "600", "127.0.0.1" -WindowStyle Hidden -PassThru
$log = Join-Path $LogDir "native-fail.log"
$code = Invoke-Msiexec @("/i", "`"$msiFull`"", "/qn", "/l*v", "`"$log`"", "FAIL=1")
if ($code -ne 1603) { Fail "the failing installation returned $code, expected 1603" }
if (-not $running.WaitForExit(5000)) { Fail "kompou-close-test.exe is still running"; $running.Kill() }
$text = Get-Content -LiteralPath $log -Raw -Encoding Unicode
foreach ($pattern in "kompou: closing kompou-close-test\.exe", "kompou: \[FailRollback\] rolling back") {
    if ($text -notmatch $pattern) { Fail "the log does not match '$pattern'" }
}
Test-Unchanged $settings $settingsBefore
Test-Unchanged $webConfig $webConfigBefore
if (Get-Task) { Fail "the task is left after the rollback" }
if (Test-Path -LiteralPath $records) { Fail "records are left after the rollback: $records" }

# 3. Installation.
$log = Join-Path $LogDir "native-install.log"
$code = Invoke-Msiexec @("/i", "`"$msiFull`"", "/qn", "/l*v", "`"$log`"", "MODE=tested")
if ($code -ne 0) { Fail "the installation returned $code" }
$json = Get-Content -LiteralPath $settings -Raw | ConvertFrom-Json
if ($json.mode -ne "tested") { Fail "settings.json: mode is '$($json.mode)'" }
if ($json.folders.app -notlike "*\Kompou native test\") { Fail "settings.json: folders.app is '$($json.folders.app)'" }
if ($null -ne $json.legacy) { Fail "settings.json: legacy was not removed" }
if ($json.port -ne 80) { Fail "settings.json: port changed" }
$xml = [xml](Get-Content -LiteralPath $webConfig -Raw)
if ($xml.configuration.appSettings.add.value -ne "tested") { Fail "web.config: Mode is '$($xml.configuration.appSettings.add.value)'" }
# By XPath: without its attribute, <compilation /> is empty and PowerShell gives it as a string.
if ($xml.SelectSingleNode("/configuration/system.web/compilation/@debug")) { Fail "web.config: debug was not removed" }
foreach ($file in $settings, $webConfig) {
    if (Test-Path -LiteralPath "$file.kompou-backup") { Fail "$file.kompou-backup was made" }
}
$task = Get-Task
if (-not $task) { Fail "the task was not registered" }
else {
    if ($task.Actions[0].Execute -notlike "*\cmd.exe") { Fail "task program: $($task.Actions[0].Execute)" }
    if ($task.Principal.UserId -notlike "*$env:USERNAME") { Fail "task user: $($task.Principal.UserId)" }
    if ($task.Triggers.Count -ne 2) { Fail "task triggers: $($task.Triggers.Count)" }
}
if (-not (Test-Path -LiteralPath $records)) { Fail "no records of the edits: $records" }
else {
    $copies = (Get-Item -LiteralPath $records).Property | Where-Object { $_ -like "*.copy*" -or $_ -like "*.kept-*" }
    if ($copies) { Fail "the commit left copies of the edited files: $($copies -join ', ')" }
    $states = (Get-Item -LiteralPath $records).Property | Where-Object { $_ -like "*.state" }
    foreach ($s in $states) {
        $v = (Get-ItemProperty -LiteralPath $records -Name $s).$s
        if ($v -ne "done") { Fail "record $s is '$v'" }
    }
}

# 4. Uninstallation.
$log = Join-Path $LogDir "native-uninstall.log"
$code = Invoke-Msiexec @("/x", "`"$msiFull`"", "/qn", "/l*v", "`"$log`"")
if ($code -ne 0) { Fail "the uninstallation returned $code" }
Test-Unchanged $settings $settingsBefore
Test-Unchanged $webConfig $webConfigBefore
if (Get-Task) { Fail "the task is left after the uninstallation" }
if (Get-ScheduledTask -TaskPath $taskPath -ErrorAction SilentlyContinue) { Fail "the task folder $taskPath is not empty" }
if (Test-Path -LiteralPath $records) { Fail "records are left after the uninstallation: $records" }

Remove-Item -LiteralPath $dir -Recurse -Force
Remove-Item -LiteralPath $closeTest -Force -ErrorAction SilentlyContinue
if ($failures.Count) {
    Write-Host "$($failures.Count) failure(s)"
    exit 1
}
Write-Host "native actions: OK"

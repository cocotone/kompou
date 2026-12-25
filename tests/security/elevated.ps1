# What the CA host does as LocalSystem (cahost/Native.cpp, ConfigEdit.cpp), in real per-machine installations of
# tests/security/elevated.ts. Not part of CI. It installs packages, adds a firewall rule and a scheduled task, and with
# -StandardUser a local user, and removes them again: run it elevated, in a throwaway Windows only.
#
#   build\x64\src\Release\kompou.exe build tests\security\elevated.ts -o elevated.msi
#   powershell -ExecutionPolicy Bypass -File tests\security\elevated.ps1 -Msi elevated.msi -LogDir elevated-logs [-StandardUser]
#
# 1. Installation and uninstallation: the edits are made and undone byte for byte, the rule has its remote address, and
#    the value of the password field is not in the logs.
# 2. An installation that fails at its end: everything is as before.
# 3. Without a value for the remote addresses, the installation fails and there is no rule (it would apply to everyone).
# 4. The folder of the edited files is a junction: refused, and the files it leads to are not changed.
# 5. The folder is swapped with a junction again and again during the installation: whatever the installation returns,
#    the files the junction leads to are not changed. (By chance: a pass is no proof. The unit test cahost covers the
#    state after a swap.)
# 6. -StandardUser: a task that a standard user registered before the installation under the same name must not stay
#    theirs to change afterwards. What a repair by that user does to the password property is printed as a note.
param(
    [Parameter(Mandatory)] [string] $Msi,
    [string] $LogDir = "elevated-logs",
    [int] $Swaps = 8,
    [switch] $StandardUser
)
$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $identity.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw "run this from an elevated prompt" }
$msiFull = (Resolve-Path $Msi).Path
$LogDir = (New-Item -ItemType Directory -Force -Path $LogDir).FullName
$root = Join-Path $env:ProgramData "kompou-elevated-test"
if (Test-Path -LiteralPath $root) { throw "$root is there already: look at it, and remove it before running this" }
$conf = Join-Path $root "conf"
$victim = Join-Path $root "victim"
$secret = "s3cret-" + [Guid]::NewGuid().ToString("N")
$ruleName = "Kompou elevated test"
$taskPath = "\Kompou tests\"
$taskName = "kompou elevated test"
$failures = @()

function Pass([string] $what) { Write-Host "PASS: $what" }
function Fail([string] $what) { Write-Host "FAIL: $what"; $script:failures += $what }
function Check([bool] $ok, [string] $what) { if ($ok) { Pass $what } else { Fail $what } }
function Invoke-Msi([string] $verb, [string] $name, [string[]] $properties = @()) {
    $log = Join-Path $LogDir "$name.log"
    $p = Start-Process msiexec.exe -ArgumentList (@($verb, "`"$msiFull`"", "/qn", "/norestart", "/l*v", "`"$log`"") + $properties) -Wait -PassThru
    return $p.ExitCode
}
function Read-Log([string] $name) { Get-Content -LiteralPath (Join-Path $LogDir "$name.log") -Raw -Encoding Unicode }
function New-ConfigFolder([string] $dir) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    [IO.File]::WriteAllText("$dir\settings.json", "{`r`n  `"key`": `"none`",`r`n  `"port`": 80`r`n}`r`n")
    [IO.File]::WriteAllText("$dir\web.config", "<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<configuration>`r`n  <appSettings>`r`n" +
        "    <add key=`"Mode`" value=`"none`" />`r`n  </appSettings>`r`n</configuration>`r`n")
}
function Get-Content64([string] $dir) {
    "settings.json", "web.config" | ForEach-Object { [Convert]::ToBase64String([IO.File]::ReadAllBytes("$dir\$_")) }
}
function Test-Same([string] $dir, $before) { (@(Get-Content64 $dir) -join "|") -eq (@($before) -join "|") }
function Get-Rule { Get-NetFirewallRule -DisplayName $ruleName -ErrorAction SilentlyContinue }
function Get-Task { Get-ScheduledTask -TaskPath $taskPath -TaskName $taskName -ErrorAction SilentlyContinue }

$user = $null
try {
    New-ConfigFolder $conf
    New-ConfigFolder $victim
    # The owner that the host asks for, whatever the policy of this PC for new objects of administrators.
    & icacls.exe $root /setowner "*S-1-5-32-544" /T /Q | Out-Null
    $before = Get-Content64 $conf
    $victimBefore = Get-Content64 $victim

    Write-Host "== 1. installation and uninstallation"
    $code = Invoke-Msi "/i" "1-install" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
    Check ($code -eq 0) "the installation returned $code"
    Check ((Get-Content -LiteralPath "$conf\settings.json" -Raw | ConvertFrom-Json).key -eq $secret) "settings.json has the value"
    Check (([xml](Get-Content -LiteralPath "$conf\web.config" -Raw)).configuration.appSettings.add.value -eq "edited") "web.config is edited"
    $rule = Get-Rule
    Check ($rule -and ($rule | Get-NetFirewallAddressFilter).RemoteAddress -eq "192.0.2.1") "the firewall rule is for 192.0.2.1 only"
    Check ([bool](Get-Task)) "the task is registered"
    Check (-not (Read-Log "1-install").Contains($secret)) "the password is not in the installation log"
    $code = Invoke-Msi "/x" "1-uninstall"
    Check ($code -eq 0) "the uninstallation returned $code"
    Check (Test-Same $conf $before) "the files are as before, byte for byte"
    Check (-not (Get-Rule)) "the firewall rule is gone"
    Check (-not (Get-Task)) "the task is gone"
    Check (-not (Read-Log "1-uninstall").Contains($secret)) "the password is not in the uninstallation log"

    Write-Host "== 2. an installation that fails at its end"
    $code = Invoke-Msi "/i" "2-fail" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1", "FAIL=1")
    Check ($code -eq 1603) "the installation returned $code (expected 1603)"
    Check (Test-Same $conf $before) "the files are as before, byte for byte"
    Check (-not (Get-Rule)) "no firewall rule is left"
    Check (-not (Read-Log "2-fail").Contains($secret)) "the password is not in the log"

    Write-Host "== 3. no value for the remote addresses"
    $code = Invoke-Msi "/i" "3-no-peers" @("ACCOUNTKEY=$secret")
    Check ($code -eq 1603) "the installation returned $code (expected 1603)"
    Check ((Read-Log "3-no-peers") -match "remoteAddresses.{1,3}resolved to an empty value") "the log gives the reason"
    Check (-not (Get-Rule)) "there is no firewall rule"
    Check (Test-Same $conf $before) "the files are as before, byte for byte"

    Write-Host "== 4. the folder is a junction"
    Rename-Item -LiteralPath $conf -NewName "conf-real"
    & cmd.exe /c mklink /J "$conf" "$victim" | Out-Null
    $code = Invoke-Msi "/i" "4-junction" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
    Check ($code -eq 1603) "the installation returned $code (expected 1603)"
    Check ((Read-Log "4-junction") -match "has a link \(junction or symbolic link\)") "the log gives the reason"
    Check (Test-Same $victim $victimBefore) "the files behind the junction are not changed"
    & cmd.exe /c rmdir "$conf"
    Rename-Item -LiteralPath "$root\conf-real" -NewName "conf"

    Write-Host "== 5. the folder is swapped during $Swaps installations"
    $stop = Join-Path $root "stop"
    $swapper = @"
while (-not [IO.File]::Exists('$stop')) {
  try { [IO.Directory]::Move('$conf', '$root\conf-real') } catch { Start-Sleep -Milliseconds 1; continue }
  cmd.exe /c mklink /J "$conf" "$victim" | Out-Null
  Start-Sleep -Milliseconds 5
  cmd.exe /c rmdir "$conf"
  while (-not [IO.Directory]::Exists('$conf')) { try { [IO.Directory]::Move('$root\conf-real', '$conf') } catch { Start-Sleep -Milliseconds 1 } }
  Start-Sleep -Milliseconds 5
}
"@
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($swapper))
    $codes = @()
    $changed = 0
    for ($i = 1; $i -le $Swaps; $i++) {
        $p = Start-Process powershell.exe -ArgumentList "-NoProfile", "-EncodedCommand", $encoded -WindowStyle Hidden -PassThru
        $code = Invoke-Msi "/i" "5-swap-$i" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        New-Item -ItemType File -Path $stop | Out-Null
        if (-not $p.WaitForExit(20000)) { throw "the swapping process does not end" }
        Remove-Item -LiteralPath $stop
        $codes += $code
        if (-not (Test-Same $victim $victimBefore)) { $changed++ ; New-ConfigFolder $victim }
        if ($code -eq 0) { Invoke-Msi "/x" "5-swap-$i-uninstall" | Out-Null }
    }
    Check ($changed -eq 0) "the files behind the junction were changed in $changed of $Swaps installations (they returned $($codes -join ', '))"

    if ($StandardUser) {
        Write-Host "== 6. a standard user"
        New-ConfigFolder $conf
        & icacls.exe $root /setowner "*S-1-5-32-544" /T /Q | Out-Null
        $name = "kompoutest" + (Get-Random -Maximum 9999)
        $password = ConvertTo-SecureString ("Aa1!" + [Guid]::NewGuid().ToString("N")) -AsPlainText -Force
        $user = New-LocalUser -Name $name -Password $password -Description "tests/security/elevated.ps1, removed at its end"
        Add-LocalGroupMember -SID "S-1-5-32-545" -Member $name
        $credential = New-Object Management.Automation.PSCredential("$env:COMPUTERNAME\$name", $password)
        $as = {
            param([string] $program, [string] $arguments)
            $p = Start-Process $program -ArgumentList $arguments -Credential $credential -WorkingDirectory $env:SystemRoot -WindowStyle Hidden -PassThru
            $null = $p.Handle  # keeps the exit code
            if (-not $p.WaitForExit(120000)) { $p.Kill(); return "no answer (a prompt?)" }
            return $p.ExitCode
        }
        $tn = "`"$taskPath$taskName`""
        $code = & $as "schtasks.exe" "/create /tn $tn /tr `"cmd.exe /c exit 0`" /sc once /st 00:00 /f"
        Write-Host "NOTE: the standard user registered the task first: exit code $code"
        $planted = $code -eq 0
        $code = Invoke-Msi "/i" "6-install" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        Write-Host "NOTE: the installation returned $code"
        if ($code -eq 0) {
            $task = Get-Task
            Write-Host "NOTE: the task runs as '$($task.Principal.UserId)'"
            if ($planted) {
                $code = & $as "schtasks.exe" "/change /tn $tn /disable"
                Check ($code -ne 0) "the standard user cannot change the installed task (schtasks /change returned $code)"
            } else {
                Write-Host "NOTE: not checked who can change the installed task: the user could not register it first"
            }
            $product = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*" -ErrorAction SilentlyContinue |
                Where-Object { $_.DisplayName -eq "Kompou elevated test" } | Select-Object -First 1).PSChildName
            $code = & $as "msiexec.exe" "/fa $product /qn ACCOUNTKEY=from-the-user PEERS=192.0.2.2"
            $key = (Get-Content -LiteralPath "$conf\settings.json" -Raw | ConvertFrom-Json).key
            $what = if ($key -eq "from-the-user") { "the user's value" } elseif ($key -eq $secret) { "the installed value" } else { "another value" }
            Write-Host "NOTE: a repair by the standard user returned $code; settings.json has $what; the rule is for $((Get-Rule | Get-NetFirewallAddressFilter).RemoteAddress)"
            Invoke-Msi "/x" "6-uninstall" | Out-Null
        }
    }
} finally {
    Get-Task | Unregister-ScheduledTask -Confirm:$false -ErrorAction SilentlyContinue
    if ($user) { Remove-LocalUser -SID $user.SID }
    foreach ($dir in $conf, "$root\conf-real") {
        # A junction goes without what it leads to.
        if ((Test-Path -LiteralPath $dir) -and ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { & cmd.exe /c rmdir "$dir" }
    }
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
if ($failures.Count) {
    Write-Host "$($failures.Count) failure(s); the logs are in $LogDir"
    exit 1
}
Write-Host "elevated native actions: OK"

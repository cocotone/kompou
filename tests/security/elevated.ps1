# What the CA host does as LocalSystem (cahost/Native.cpp, ConfigEdit.cpp), in real per-machine installations of
# tests/security/elevated.ts. Not part of CI. It installs packages, adds a firewall rule and a scheduled task, and with
# -StandardUser a local user, and removes them again: run it elevated, in a throwaway Windows only.
#
#   build\x64\src\Release\kompou.exe build tests\security\elevated.ts -o elevated.msi
#   set KOMPOU_ELEVATED_VERSION=2.0.0
#   build\x64\src\Release\kompou.exe build tests\security\elevated.ts -o elevated2.msi
#   powershell -ExecutionPolicy Bypass -File tests\security\elevated.ps1 -Msi elevated.msi [-Upgrade elevated2.msi]
#       -LogDir elevated-logs [-StandardUser]
#
# 1. Installation and uninstallation: the edits are made and undone byte for byte, the rule has its remote address, the
#    value of the password field is not in the logs, and only SYSTEM and Administrators can open the key of the records.
# 2. An installation that fails at its end: everything is as before.
# 3. Without a value for the remote addresses, the installation fails and there is no rule (it would apply to everyone).
# 4. The folder of the edited files is a junction: refused, and the files it leads to are not changed.
# 5. The folder is swapped with a junction again and again during the installation: whatever the installation returns,
#    the files the junction leads to are not changed. (By chance: a pass is no proof. The unit test cahost covers the
#    state after a swap.)
# 6. What fails over an installed product (a repair without the remote addresses, a reinstallation, an uninstallation)
#    leaves its firewall rule and task as they were, with the changes an administrator made to them; so does a failed
#    first installation with a rule of the same name that was there before. A task that a rollback could not put back (it
#    runs with a password) makes the installation fail before anything changes. -Upgrade: the same for a failed upgrade,
#    and the uninstallation after a successful one puts the files back as they were before the first version.
# 7. -StandardUser: the user cannot change the installed task. A task, or only its folder, that the user made before the
#    installation makes it fail and stays theirs. A repair by the user leaves the rule and the task as they were; what it
#    does to the password property is printed as a note.
param(
    [Parameter(Mandatory)] [string] $Msi,
    [string] $Upgrade,
    [string] $LogDir = "elevated-logs",
    [int] $Swaps = 8,
    [switch] $StandardUser
)
$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $identity.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw "run this from an elevated prompt" }
$msiFull = (Resolve-Path $Msi).Path
$upgradeFull = if ($Upgrade) { (Resolve-Path $Upgrade).Path }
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
function Invoke-Msi([string] $verb, [string] $name, [string[]] $properties = @(), [string] $package = $msiFull) {
    $log = Join-Path $LogDir "$name.log"
    $p = Start-Process msiexec.exe -ArgumentList (@($verb, "`"$package`"", "/qn", "/norestart", "/l*v", "`"$log`"") + $properties) -Wait -PassThru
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
# The settings of the rule and the task, to compare before and after.
function Get-Settings {
    $r = @(Get-Rule)
    $t = Get-Task
    $rules = $r | ForEach-Object {
        $a = $_ | Get-NetFirewallAddressFilter; $p = $_ | Get-NetFirewallPortFilter; $x = $_ | Get-NetFirewallApplicationFilter
        "$($_.Enabled) $($_.Direction) $($_.Action) $($_.Profile) '$($_.Description)' '$($_.Group)' $($_.EdgeTraversalPolicy) " +
            "$($a.LocalAddress) $($a.RemoteAddress) $($p.Protocol) $($p.LocalPort) $($p.RemotePort) $($x.Program)"
    }
    $task = if ($t) { "$(Get-TaskAccess) $($t.State) $($t.Principal.UserId) $($t.Principal.LogonType) $(Export-ScheduledTask -TaskPath $taskPath -TaskName $taskName)" }
    "rules=$($r.Count): $($rules -join '; ')`ntask: $task"
}
function Get-TaskAccess {
    $service = New-Object -ComObject Schedule.Service
    $service.Connect()
    $service.GetFolder($taskPath.TrimEnd("\")).GetTask($taskName).GetSecurityDescriptor(4)
}
function Test-Kept([string] $before, [string] $what) {
    $now = Get-Settings
    if ($now -ne $before) { Write-Host "-- before`n$before`n-- now`n$now" }
    Check ($now -eq $before) $what
}
function Get-Kept {
    $key = Get-Item -LiteralPath "HKLM:\SOFTWARE\Kompou\ConfigEdits\{E1B7C5A3-46D2-4F98-9C0E-73A85D1F2B64}" -ErrorAction SilentlyContinue
    if ($key) { @($key.Property | Where-Object { $_ -like "*.kept-*" -or $_ -like "*.copy*" }) } else { @() }
}
# Who has rights on the key of the records, and whether it inherits none (the key above it does).
# Get-Acl with -Path, here and below: in Windows PowerShell 5.1, -LiteralPath finds no registry key at all ("Cannot find
# path ... because it does not exist"), and the script would stop. PowerShell 7 takes both.
function Get-RecordsAccess {
    $acl = Get-Acl -Path "HKLM:\SOFTWARE\Kompou\ConfigEdits\{E1B7C5A3-46D2-4F98-9C0E-73A85D1F2B64}"
    $sids = $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier]) | ForEach-Object { $_.IdentityReference.Value }
    "protected=$($acl.AreAccessRulesProtected) $(($sids | Sort-Object -Unique) -join ' ')"
}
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
    $access = Get-RecordsAccess
    Check ($access -eq "protected=True S-1-5-18 S-1-5-32-544") "only SYSTEM and Administrators can open the records ($access)"
    Check (-not (Get-Acl -Path "HKLM:\SOFTWARE\Kompou\ConfigEdits").AreAccessRulesProtected) "the key above has the usual rights"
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

    Write-Host "== 6. failures over an installed product"
    New-ConfigFolder $conf
    & icacls.exe $root /setowner "*S-1-5-32-544" /T /Q | Out-Null
    New-NetFirewallRule -DisplayName $ruleName -Direction Outbound -Action Block -Protocol UDP -RemotePort 7, 9 -RemoteAddress 198.51.100.0/24 `
        -Profile Private -Description "made before" | Out-Null
    $settings = Get-Settings
    $code = Invoke-Msi "/i" "6-fail-first" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1", "FAIL=1")
    Check ($code -eq 1603) "the first installation returned $code (expected 1603)"
    Test-Kept $settings "the rule that was there before is as it was"
    Get-Rule | Remove-NetFirewallRule
    $code = Invoke-Msi "/i" "6-install" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
    Check ($code -eq 0) "the installation returned $code"
    Check ((Get-Kept).Count -eq 0) "the successful installation left nothing that was kept for a rollback"
    Get-Rule | Set-NetFirewallRule -Description "changed by an administrator" -Profile Domain, Private
    Get-Task | Disable-ScheduledTask | Out-Null
    $service = New-Object -ComObject Schedule.Service
    $service.Connect()
    $service.GetFolder($taskPath.TrimEnd("\")).GetTask($taskName).SetSecurityDescriptor("D:P(A;;FA;;;SY)(A;;FA;;;BA)", 0x10)
    $settings = Get-Settings
    $code = Invoke-Msi "/fa" "6-repair"
    Check ($code -eq 1603) "a repair without the remote addresses returned $code (expected 1603)"
    Test-Kept $settings "the rule and the task are as before the repair"
    $code = Invoke-Msi "/i" "6-reinstall" @("REINSTALL=ALL", "REINSTALLMODE=a", "ACCOUNTKEY=other", "PEERS=192.0.2.9", "FAIL=1")
    Check ($code -eq 1603) "a failing reinstallation returned $code (expected 1603)"
    Check ((Read-Log "6-reinstall") -match "kompou: put back scheduled task") "it had changed the rule and the task"
    Test-Kept $settings "the rule and the task are as before the reinstallation"
    $code = Invoke-Msi "/x" "6-uninstall-fail" @("FAIL=1")
    Check ($code -eq 1603) "a failing uninstallation returned $code (expected 1603)"
    Check ((Read-Log "6-uninstall-fail") -match "kompou: deleted scheduled task") "it had removed the task"
    Test-Kept $settings "the rule and the task are as before the uninstallation"
    Check ((Get-Content -LiteralPath "$conf\settings.json" -Raw | ConvertFrom-Json).key -eq $secret) "settings.json still has the installed value"
    Check ((Get-Kept).Count -eq 0) "the rollbacks left nothing behind that was kept"
    if ($Upgrade) {
        $installed = Get-Content64 $conf
        $code = Invoke-Msi "/i" "6-upgrade-fail" @("ACCOUNTKEY=other", "PEERS=192.0.2.9", "FAIL=1") $upgradeFull
        Check ($code -eq 1603) "a failing upgrade returned $code (expected 1603)"
        Test-Kept $settings "the rule and the task are as before the upgrade"
        Check (Test-Same $conf $installed) "the files are as before the upgrade, byte for byte"
        Check ((Get-Kept).Count -eq 0) "it left nothing behind that was kept"
        $code = Invoke-Msi "/i" "6-upgrade" @("ACCOUNTKEY=other", "PEERS=192.0.2.9") $upgradeFull
        Check ($code -eq 0) "the upgrade returned $code"
        Check ((Get-Content -LiteralPath "$conf\settings.json" -Raw | ConvertFrom-Json).key -eq "other") "settings.json has the new value"
        Check ((Get-Rule | Get-NetFirewallAddressFilter).RemoteAddress -eq "192.0.2.9") "the rule has the new address"
        Check ((Get-Kept).Count -eq 0) "the upgrade left nothing that was kept for a rollback"
    } else {
        Write-Host "NOTE: no -Upgrade package: the upgrades are not checked"
    }
    $code = Invoke-Msi "/x" "6-uninstall" @() $(if ($Upgrade) { $upgradeFull } else { $msiFull })
    Check ($code -eq 0 -and -not (Get-Rule) -and -not (Get-Task)) "the uninstallation returned $code and removed the rule and the task"
    Check (Test-Same $conf $before) "the files are as before the first installation, byte for byte"
    Check (-not (Test-Path "HKLM:\SOFTWARE\Kompou\ConfigEdits\{E1B7C5A3-46D2-4F98-9C0E-73A85D1F2B64}")) "no records are left"

    if ($StandardUser) {
        Write-Host "== 7. a standard user"
        $before = Get-Content64 $conf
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
        $create = "/create /tn $tn /tr `"cmd.exe /c exit 0`" /sc once /st 00:00 /f"

        # The user's task first.
        $code = & $as "schtasks.exe" $create
        Check ($code -eq 0) "the standard user registered a task under the name first (schtasks returned $code)"
        $settings = Get-Settings
        $code = Invoke-Msi "/i" "7-planted-task" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        Check ($code -eq 1603) "the installation returned $code (expected 1603)"
        Check ((Read-Log "7-planted-task") -match "is there already and is owned by [^\r\n]*$name") "the log names the owner"
        Test-Kept $settings "the user's task is not changed, and there is no rule"
        Check (Test-Same $conf $before) "the files are as before, byte for byte"

        # An administrator's task that runs with the password of a user.
        $service = New-Object -ComObject Schedule.Service
        $service.Connect()
        $service.GetFolder($taskPath.TrimEnd("\")).DeleteTask($taskName, 0)
        $service.GetFolder("\").DeleteFolder($taskPath.Trim("\"), 0)
        $folder = $service.GetFolder("\").CreateFolder($taskPath.Trim("\"))
        $definition = $service.NewTask(0)
        $definition.Actions.Create(0).Path = "cmd.exe"
        $folder.RegisterTaskDefinition($taskName, $definition, 2, "$env:COMPUTERNAME\$name", $credential.GetNetworkCredential().Password, 1) | Out-Null
        $settings = Get-Settings
        $code = Invoke-Msi "/i" "7-password-task" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        Check ($code -eq 1603) "with a task that runs with a password, the installation returned $code (expected 1603)"
        Check ((Read-Log "7-password-task") -match "a rollback could not put it back without the password") "the log gives the reason"
        Test-Kept $settings "that task is not changed, and there is no rule"
        $folder.DeleteTask($taskName, 0)
        $service.GetFolder("\").DeleteFolder($taskPath.Trim("\"), 0)
        $code = & $as "schtasks.exe" $create

        # Only the user's folder.
        $service = New-Object -ComObject Schedule.Service
        $service.Connect()
        $service.GetFolder($taskPath.TrimEnd("\")).DeleteTask($taskName, 0)
        $code = Invoke-Msi "/i" "7-planted-folder" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        Check ($code -eq 1603) "with only the user's folder, the installation returned $code (expected 1603)"
        Check ((Read-Log "7-planted-folder") -match "the task folder [^\r\n]* is there already and is owned by [^\r\n]*$name") "the log names the folder and its owner"
        Check (-not (Get-Task)) "there is no task"
        $service.GetFolder("\").DeleteFolder($taskPath.Trim("\"), 0)

        # Nothing of the user's: installed, and not theirs to change.
        $code = Invoke-Msi "/i" "7-install" @("ACCOUNTKEY=$secret", "PEERS=192.0.2.1")
        Check ($code -eq 0) "without them, the installation returned $code"
        $settings = Get-Settings
        $code = & $as "schtasks.exe" "/change /tn $tn /disable"
        Check ($code -ne 0) "the standard user cannot change the installed task (schtasks /change returned $code)"
        $code = & $as "schtasks.exe" $create
        Check ($code -ne 0) "the standard user cannot replace the installed task (schtasks /create returned $code)"
        $code = & $as "schtasks.exe" "/delete /tn $tn /f"
        Check ($code -ne 0) "the standard user cannot delete the installed task (schtasks /delete returned $code)"
        $product = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*" -ErrorAction SilentlyContinue |
            Where-Object { $_.DisplayName -eq "Kompou elevated test" } | Select-Object -First 1).PSChildName
        $code = & $as "msiexec.exe" "/fa $product /qn ACCOUNTKEY=from-the-user PEERS=192.0.2.2"
        $key = (Get-Content -LiteralPath "$conf\settings.json" -Raw | ConvertFrom-Json).key
        $what = if ($key -eq "from-the-user") { "the user's value" } elseif ($key -eq $secret) { "the installed value" } else { "another value" }
        Write-Host "NOTE: a repair by the standard user returned $code; settings.json has $what"
        Test-Kept $settings "after it, the rule and the task are as before"
        $code = Invoke-Msi "/x" "7-uninstall"
        Check ($code -eq 0 -and -not (Get-Rule) -and -not (Get-Task)) "the uninstallation returned $code and removed the rule and the task"
    }
} finally {
    Get-Task | Unregister-ScheduledTask -Confirm:$false -ErrorAction SilentlyContinue
    Get-Rule | Remove-NetFirewallRule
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

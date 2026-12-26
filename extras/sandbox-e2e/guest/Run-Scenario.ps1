# The sandbox side of the sandbox E2E test. Windows Sandbox runs it at logon (the LogonCommand of
# the .wsb that Invoke-SandboxE2E.ps1 writes):
#
#   C:\kompou-e2e\in      (read-only)  run.json and the packages
#   C:\kompou-e2e\guest   (read-only)  this folder
#   C:\kompou-e2e\kompou   (read-only)  the folder of kompou.exe, for `kompou inspect`
#   C:\kompou-e2e\out     (writable)   status.json, progress.jsonl, steps\, result.json, then "done"
#
# It turns Smart App Control off (in the sandbox only; in evaluation mode it makes every msiexec /i
# wait two minutes), runs the steps of each scenario, checks the state after each step, compares
# snapshots for leftovers, writes result.json and "done", and shuts the sandbox down unless it is
# to stay open. Runs on Windows PowerShell 5.1. Saved as UTF-8 with a BOM.
param(
    [string] $Root = "C:\kompou-e2e"
)
$ErrorActionPreference = "Stop"
$In = Join-Path $Root "in"
$Out = Join-Path $Root "out"
$Kompou = Join-Path $Root "kompou\kompou.exe"
. (Join-Path $PSScriptRoot "Checks.ps1")
. (Join-Path $PSScriptRoot "Expect.ps1")
. (Join-Path $PSScriptRoot "Snapshot.ps1")

# No error dialogs for the programs the steps start (they inherit the mode): a program whose DLL is
# missing ends with 0xC0000135 instead of waiting for a click on "The code execution cannot proceed".
if (-not ("KompouE2E.ErrorMode" -as [type])) {
    Add-Type -Namespace KompouE2E -Name ErrorMode -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);'
}
# SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX
[void] [KompouE2E.ErrorMode]::SetErrorMode(0x8003)

$Utf8 = New-Object Text.UTF8Encoding $false
function Write-JsonFile([string] $path, $value) {
    $tmp = "$path.tmp"
    [IO.File]::WriteAllText($tmp, ($value | ConvertTo-Json -Depth 12), $Utf8)
    Move-Item -LiteralPath $tmp -Destination $path -Force
}
function Add-Progress($value) {
    $value | Add-Member -NotePropertyName at -NotePropertyValue (Get-Date).ToString("o") -Force
    $line = ($value | ConvertTo-Json -Depth 6 -Compress) + "`n"
    # The host reads the file meanwhile; try again for a moment when it holds it.
    for ($try = 1; ; $try++) {
        try { [IO.File]::AppendAllText((Join-Path $Out "progress.jsonl"), $line, $Utf8); return }
        catch [IO.IOException] { if ($try -ge 50) { throw }; Start-Sleep -Milliseconds 100 }
    }
}
function Set-Status([string] $scenario, [int] $step, [int] $of, [string] $action, [string] $phase) {
    Write-JsonFile (Join-Path $Out "status.json") ([ordered]@{ scenario = $scenario; step = $step; of = $of; action = $action; phase = $phase; at = (Get-Date).ToString("o") })
}

# "0xC0000135", "-1073741515" or 1603 -> int.
function ConvertTo-ExitCode($value) {
    if ($value -is [int] -or $value -is [long]) { return [int] $value }
    $s = "$value".Trim()
    if ($s -match '^0x([0-9a-f]+)$') { return [BitConverter]::ToInt32([BitConverter]::GetBytes([Convert]::ToUInt32($Matches[1], 16)), 0) }
    return [int] $s
}

function Get-PropertyList($properties) {
    $list = @()
    if ($properties) { foreach ($p in $properties.PSObject.Properties) { $list += "$($p.Name)=$($p.Value)" } }
    return $list
}

function Invoke-Msiexec([string[]] $arguments, $properties, [string] $ui, [string] $log) {
    $q = switch ($ui) { "basic" { "/qb" } "full" { $null } default { "/qn" } }
    $line = @($arguments)
    if ($q) { $line += $q }
    $line += "/l*vx"; $line += "`"$log`""
    foreach ($p in (Get-PropertyList $properties)) { $n, $v = $p -split "=", 2; $line += "$n=`"$v`"" }
    $p = Start-Process -FilePath msiexec.exe -ArgumentList ($line -join " ") -Wait -PassThru
    return $p.ExitCode
}

# The inspect report of a package with properties, cached.
$InspectCache = @{}
function Get-PackageInspect([string] $msi, $properties, [string] $dir) {
    $props = @(Get-PropertyList $properties)
    $key = "$msi|" + ($props -join "|")
    if (-not $InspectCache.ContainsKey($key)) {
        $file = Join-Path $dir ("inspect-" + [IO.Path]::GetFileNameWithoutExtension($msi) + "-" + $InspectCache.Count + ".json")
        $InspectCache[$key] = Get-E2EInspect $Kompou (Join-Path $In $msi) $props $file
    }
    return $InspectCache[$key]
}

function Test-ArpKey($inspect) {
    if (-not $inspect.arp.visible) { return $null }
    # The key names WOW6432Node itself for a 32-bit package, so it is opened in the 64-bit view.
    $hive, $key = $inspect.arp.registryKey -split "\\", 2
    $k = Open-RegistryKey $hive $key 64
    if ($k) { $k.Dispose(); return $true }
    return $false
}

# Checks of an explicit "expect" object. -Removed: the step removes the product, so the lists name
# what must be gone.
function Get-ExplicitProblems($expect, [bool] $removed, [string] $log) {
    $problems = @()
    $items = ConvertTo-ExpectItems $expect
    $problems += Get-Mismatches $items (-not $removed)
    foreach ($p in @($expect.absentPaths)) { if ($p -and (Test-Path -LiteralPath $p)) { $problems += "path $p (must not exist)" } }
    foreach ($k in @($expect.absentRegistryKeys)) { if ($k -and (Test-Path -LiteralPath $k)) { $problems += "registry key $k (must not exist)" } }
    foreach ($k in @($expect.keptRegistryKeys)) { if ($k -and -not (Test-Path -LiteralPath $k)) { $problems += "registry key $k (must stay)" } }
    if (-not $removed) {
        foreach ($s in @($expect.acls)) { if ($s) { $m = Get-AclMismatch $s; if ($m) { $problems += $m } } }
        foreach ($s in @($expect.fileContents)) { if ($s) { $m = Get-FileContentMismatch $s; if ($m) { $problems += $m } } }
    }
    $problems += Get-LogPatternMismatches (Read-MsiLog $log) $expect.logPatterns $expect.absentLogPatterns
    return $problems
}

function Get-AutoProblems($inspect, [string] $state, $existing) {
    $e = Get-E2EAutoExpectation $inspect $state $existing
    $problems = @()
    if ($state -eq "installed") {
        $problems += Get-Mismatches $e.present $true | ForEach-Object { "missing: $_" }
        $problems += Get-Mismatches $e.absent $false | ForEach-Object { "installed although its component is not: $_" }
    } else {
        $problems += Get-Mismatches $e.absent $false | ForEach-Object { "left behind: $_" }
        $problems += Get-Mismatches $e.kept $true | ForEach-Object { "removed although permanent: $_" }
    }
    return @{ problems = $problems; checked = ($e.present.Count + $e.absent.Count + $e.kept.Count); kept = @($e.kept | ForEach-Object { Format-ExpectItem $_ }) }
}

# Whether the package removes the earlier version inside its own transaction (RemoveExistingProducts
# after InstallInitialize), so that a failure rolls the removal back.
function Test-UpgradeInTransaction($inspect) {
    $seq = @($inspect.sequences.InstallExecuteSequence)
    $rep = $seq | Where-Object { $_.action -eq "RemoveExistingProducts" } | Select-Object -First 1
    $ini = $seq | Where-Object { $_.action -eq "InstallInitialize" } | Select-Object -First 1
    return [bool]($rep -and $ini -and $rep.sequence -gt $ini.sequence)
}

$DefaultExitCode = @{ install = 0; repair = 0; modify = 0; upgrade = 0; uninstall = 0; downgrade = 1603; exec = 0; run = 0 }

# Runs one step; returns its result. $state: the scenario's current product (.msi, .inspect,
# .properties, .existing), updated by the step.
function Invoke-Step($step, [int] $index, [string] $dir, $state) {
    $action = $step.action
    $log = Join-Path $dir "msiexec.log"
    $result = [ordered]@{ index = $index; action = $action; msi = $step.msi; description = $step.description; exitCode = $null; expectedExitCodes = @(); seconds = 0; passed = $false; checked = 0; problems = @(); notes = @(); log = $null; output = $null }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $expected = @()
    if ($null -ne $step.expectExitCode) { $expected = @($step.expectExitCode | ForEach-Object { ConvertTo-ExitCode $_ }) }
    elseif ($step.allowedExitCodes) { $expected = @($step.allowedExitCodes | ForEach-Object { ConvertTo-ExitCode $_ }) }
    else { $expected = @($DefaultExitCode[$action]) }
    $result.expectedExitCodes = $expected
    $expect = $step.expect
    $auto = ($null -eq $expect) -or ("$expect" -eq "auto") -or ($expect.PSObject.Properties.Name -contains "auto" -and $expect.auto)
    $explicit = $expect -and -not ($expect -is [string])
    $problems = @()
    $code = $null

    switch ($action) {
        { $_ -in @("install", "upgrade", "downgrade") } {
            $inspect = Get-PackageInspect $step.msi $step.properties $dir
            $existing = Get-E2EExistingContainers $inspect
            $code = Invoke-Msiexec @("/i", "`"$(Join-Path $In $step.msi)`"") $step.properties $step.ui $log
            $result.log = "msiexec.log"
            if ($action -eq "downgrade") {
                if ((Get-E2EProductState $inspect.package.productCode) -eq 5 -and $state.inspect -and $inspect.package.productCode -ne $state.inspect.package.productCode) {
                    $problems += "the refused package $($step.msi) is installed"
                }
                if (-not $explicit -or -not $expect.logPatterns) {
                    if ((Read-MsiLog $log) -notmatch 'newer version') { $problems += "the log has no downgrade message (""newer version"")" }
                }
                if ($state.inspect -and $auto) {
                    $a = Get-AutoProblems $state.inspect "installed" $state.existing
                    $problems += $a.problems; $result.checked += $a.checked
                }
            } else {
                $old = $state.inspect
                if ($code -in @(0, 3010)) {
                    $state.msi = $step.msi; $state.inspect = $inspect; $state.properties = $step.properties; $state.existing = $existing
                    if ((Get-E2EProductState $inspect.package.productCode) -ne 5) { $problems += "the product $($inspect.package.productCode) is not registered" }
                    if ((Test-ArpKey $inspect) -eq $false) { $problems += "no Add/Remove Programs entry $($inspect.arp.registryKey)" }
                    if ($action -eq "upgrade" -and $old -and $old.package.productCode -ne $inspect.package.productCode) {
                        if ((Get-E2EProductState $old.package.productCode) -eq 5) { $problems += "the old version $($old.package.productVersion) is still installed" }
                    }
                    if ($auto) { $a = Get-AutoProblems $inspect "installed" $existing; $problems += $a.problems; $result.checked += $a.checked }
                } elseif ($code -in $expected) {
                    # A failure the scenario expects: the rollback must leave the package's product
                    # unregistered and what it installed gone. An earlier version stays when the
                    # package removes it inside its own transaction (RemoveExistingProducts after
                    # InstallInitialize); otherwise it was removed before the failure.
                    $samePc = $old -and $old.package.productCode -eq $inspect.package.productCode
                    if (-not $samePc -and (Get-E2EProductState $inspect.package.productCode) -eq 5) { $problems += "the product $($inspect.package.productCode) is registered after the rollback" }
                    if ($old -and -not $samePc) {
                        if (Test-UpgradeInTransaction $inspect) {
                            $result.notes += "the package removes $($old.package.productVersion) inside its transaction, so the rollback keeps it"
                            if ((Get-E2EProductState $old.package.productCode) -ne 5) { $problems += "the old version $($old.package.productVersion) is gone after the rollback" }
                            if ($auto) { $a = Get-AutoProblems $old "installed" $state.existing; $problems += $a.problems; $result.checked += $a.checked }
                        } else {
                            $result.notes += "the package removes $($old.package.productVersion) before its transaction, so it is gone after the rollback"
                            if ((Get-E2EProductState $old.package.productCode) -eq 5) { $problems += "the old version $($old.package.productVersion) is still installed" }
                            if ($auto) { $a = Get-AutoProblems $old "removed" $state.existing; $problems += $a.problems; $result.checked += $a.checked }
                            $state.msi = $null; $state.inspect = $null
                        }
                    } elseif (-not $old -and $auto) {
                        $a = Get-AutoProblems $inspect "rolledBack" $existing; $problems += $a.problems; $result.checked += $a.checked
                    }
                }
            }
        }
        { $_ -in @("repair", "modify") } {
            if (-not $state.inspect) { throw "step $index ($action): no product is installed by an earlier step" }
            $pc = $state.inspect.package.productCode
            if ($action -eq "repair") {
                foreach ($target in @($step.removeFirst)) {
                    if (-not $target) { continue }
                    if ($target -match '^(HK\w+:\\.+)\|(.*)$') { Remove-ItemProperty -LiteralPath $Matches[1] -Name $Matches[2] -ErrorAction SilentlyContinue }
                    else { Remove-Item -LiteralPath $target -Recurse -Force -ErrorAction SilentlyContinue }
                    if ($target -notmatch '\|' -and (Test-Path -LiteralPath $target)) { $problems += "could not remove $target before the repair" }
                }
                $mode = if ($step.mode) { $step.mode } else { "amus" }
                $code = Invoke-Msiexec @("/f$mode", $pc) $step.properties $step.ui $log
            } else {
                $code = Invoke-Msiexec @("/i", $pc) $step.properties $step.ui $log
            }
            $result.log = "msiexec.log"
            if ($auto -and $code -in @(0, 3010)) {
                $a = Get-AutoProblems $state.inspect "installed" $state.existing
                $problems += $a.problems; $result.checked += $a.checked
            }
        }
        "uninstall" {
            if (-not $state.inspect) { throw "step $index (uninstall): no product is installed by an earlier step" }
            $inspect = $state.inspect
            $code = Invoke-Msiexec @("/x", $inspect.package.productCode) $step.properties $step.ui $log
            $result.log = "msiexec.log"
            if ($code -in @(0, 3010)) {
                if ((Get-E2EProductState $inspect.package.productCode) -eq 5) { $problems += "the product $($inspect.package.productCode) is still registered" }
                if ((Test-ArpKey $inspect) -eq $true) { $problems += "the Add/Remove Programs entry $($inspect.arp.registryKey) is still there" }
                if ($auto) {
                    $a = Get-AutoProblems $inspect "removed" $state.existing
                    $problems += $a.problems; $result.checked += $a.checked
                    if ($a.kept) { $result.notes += "kept (permanent): " + ($a.kept -join ", ") }
                }
                $state.inspect = $null; $state.msi = $null
            }
        }
        "exec" {
            $argsText = if ($step.arguments) { @($step.arguments) -join " " } else { "" }
            $p = if ($argsText) { Start-Process -FilePath $step.command -ArgumentList $argsText -Wait -PassThru } else { Start-Process -FilePath $step.command -Wait -PassThru }
            $code = $p.ExitCode
        }
        "run" {
            # Redirected by Start-Process, not by cmd, so that the command's own ">" keeps working.
            # /s with quotes around the whole line: cmd removes just those, so a quoted program path
            # with "(" or "&" in it stays quoted.
            $p = Start-Process -FilePath cmd.exe -ArgumentList "/d /s /c `"$($step.command)`"" -Wait -PassThru -WindowStyle Hidden `
                -RedirectStandardOutput (Join-Path $dir "output.txt") -RedirectStandardError (Join-Path $dir "errors.txt")
            $code = $p.ExitCode
            $result.log = "output.txt"
            $output = ""
            foreach ($f in "output.txt", "errors.txt") {
                $file = Join-Path $dir $f
                if (-not (Test-Path -LiteralPath $file)) { continue }
                # Console programs write in the console's code page (932 in a Japanese sandbox) unless
                # they write UTF-8: take UTF-8 when the bytes are valid UTF-8, the code page otherwise.
                $bytes = [IO.File]::ReadAllBytes($file)
                try { $output += (New-Object Text.UTF8Encoding $false, $true).GetString($bytes).TrimStart([char] 0xFEFF) }
                catch { $output += [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage).GetString($bytes) }
            }
            $result.output = if ($output.Length -gt 4000) { $output.Substring(0, 4000) + "..." } else { $output }
            foreach ($pat in @($step.outputPatterns)) { if ($pat -and $output -notmatch $pat) { $problems += "the output does not match '$pat'" } }
            foreach ($pat in @($step.absentOutputPatterns)) { if ($pat -and $output -match $pat) { $problems += "the output matches '$pat', which must not appear" } }
        }
        default { throw "step ${index}: unknown action '$action'" }
    }

    $result.exitCode = $code
    if ($code -notin $expected -and -not ($code -eq 3010 -and $expected -contains 0)) {
        $problems += "exit code $code, expected $($expected -join ' or ')"
    }
    if ($code -eq 3010) { $result.notes += "Windows Installer asks for a restart (3010)" }
    if ($explicit) {
        $problems += Get-ExplicitProblems $expect ($action -eq "uninstall") $log
        $result.checked += @(ConvertTo-ExpectItems $expect).Count
    }
    $result.problems = @($problems)
    $result.passed = ($problems.Count -eq 0)
    $result.seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1)
    return $result
}

# --- main ---
New-Item -ItemType Directory -Force -Path $Out | Out-Null
try { Start-Transcript -Path (Join-Path $Out "guest-transcript.txt") -Force | Out-Null } catch { }
$run = Get-Content -LiteralPath (Join-Path $In "run.json") -Raw -Encoding UTF8 | ConvertFrom-Json

# %LOCALAPPDATA% and the like in the steps resolve for the sandbox's user; %KOMPOU_E2E_IN% is the
# folder of the packages and the scenario's "files".
$env:KOMPOU_E2E_IN = $In
function Expand-Strings($value) {
    if ($value -is [string]) { return [Environment]::ExpandEnvironmentVariables($value) }
    if ($value -is [array]) { return @($value | ForEach-Object { Expand-Strings $_ }) }
    if ($value -is [Management.Automation.PSCustomObject]) {
        foreach ($p in $value.PSObject.Properties) { $p.Value = Expand-Strings $p.Value }
    }
    return $value
}
foreach ($sc in @($run.scenarios)) { foreach ($st in @($sc.steps)) { [void] (Expand-Strings $st) } }
$started = Get-Date
$result = [ordered]@{
    format = "kompou-sandbox-result/1"; passed = $false; environmentProblem = $null; preconditionProblem = $null; error = $null
    startedAt = $started.ToString("o"); finishedAt = $null; scenarios = @()
}
try {
    # Smart App Control off, in this sandbox only.
    $ciKey = "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy"
    $sacBefore = (Get-ItemProperty -LiteralPath $ciKey -Name VerifiedAndReputablePolicyState -ErrorAction SilentlyContinue).VerifiedAndReputablePolicyState
    $sacTurnedOff = $false
    if (-not $run.keepSmartAppControl -and $sacBefore -and $sacBefore -ne 0) {
        Set-ItemProperty -LiteralPath $ciKey -Name VerifiedAndReputablePolicyState -Value 0 -Type DWord
        $citool = Join-Path $env:SystemRoot "System32\CiTool.exe"
        if (Test-Path -LiteralPath $citool) { & $citool --refresh 2>&1 | Out-Null }
        $sacTurnedOff = $true
    }
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $elevated = ([Security.Principal.WindowsPrincipal] $identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    $os = Get-CimInstance Win32_OperatingSystem
    Write-JsonFile (Join-Path $Out "environment.json") ([ordered]@{
        osBuild = "$($os.Version)"; osCaption = "$($os.Caption)"; architecture = $env:PROCESSOR_ARCHITECTURE
        user = $identity.Name; elevated = $elevated; powershell = "$($PSVersionTable.PSVersion)"
        smartAppControlBefore = $sacBefore; smartAppControlTurnedOff = $sacTurnedOff
    })
    if (-not $elevated) { throw [System.Security.SecurityException] "the logon command does not run elevated, so per-machine packages cannot be installed" }

    $noise = Get-E2ENoise (Join-Path $PSScriptRoot "noise.json")
    $allPassed = $true
    $snapDir = Join-Path $Out "snapshots"
    New-Item -ItemType Directory -Force -Path $snapDir | Out-Null
    foreach ($scenario in @($run.scenarios)) {
        $name = $scenario.name
        $steps = @($scenario.steps)
        $sr = [ordered]@{ name = $name; passed = $true; steps = @(); leftovers = @(); snapshotSeconds = 0 }
        Set-Status $name 0 $steps.Count "" "snapshot"
        Add-Progress ([pscustomobject]@{ event = "scenario"; scenario = $name; steps = $steps.Count })
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $before = Get-E2ESnapshot
        $sr.snapshotSeconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1)
        Save-E2ESnapshot $before (Join-Path $snapDir "$name-before.txt")
        $state = [pscustomobject]@{ msi = $null; inspect = $null; properties = $null; existing = @() }
        for ($i = 0; $i -lt $steps.Count; $i++) {
            $step = $steps[$i]
            $dir = Join-Path $Out ("steps\{0}\{1:D2}-{2}" -f $name, ($i + 1), $step.action)
            New-Item -ItemType Directory -Force -Path $dir | Out-Null
            Set-Status $name ($i + 1) $steps.Count $step.action "running"
            Add-Progress ([pscustomobject]@{ event = "step"; scenario = $name; step = $i + 1; of = $steps.Count; action = $step.action; msi = $step.msi })
            try { $r = Invoke-Step $step ($i + 1) $dir $state }
            catch { $r = [ordered]@{ index = $i + 1; action = $step.action; msi = $step.msi; passed = $false; problems = @("$($_.Exception.Message)"); seconds = 0; checked = 0; notes = @() } }
            $r["directory"] = "steps\$name\" + (Split-Path -Leaf $dir)
            Write-JsonFile (Join-Path $dir "step.json") $r
            $sr.steps += $r
            Add-Progress ([pscustomobject]@{ event = "stepResult"; scenario = $name; step = $i + 1; action = $step.action; passed = $r.passed; exitCode = $r.exitCode; checked = $r.checked; seconds = $r.seconds; problems = @($r.problems) })
            if (-not $r.passed) {
                $sr.passed = $false
                # A step that checks what the scenarios assume about the sandbox: when it fails, the
                # results of the rest would mean nothing, so the run stops.
                if ($step.precondition) {
                    $result.preconditionProblem = "$name, step $($i + 1) ($($step.action)$(if ($step.description) { ': ' + $step.description })): $(@($r.problems) -join '; ')"
                    Add-Progress ([pscustomobject]@{ event = "precondition"; scenario = $name; step = $i + 1; problem = $result.preconditionProblem })
                    break
                }
                if ($scenario.stopOnFailure) { break }
            }
        }
        if ($result.preconditionProblem) { $allPassed = $false; $result.scenarios += $sr; break }
        Set-Status $name $steps.Count $steps.Count "" "leftovers"
        $after = Get-E2ESnapshot
        Save-E2ESnapshot $after (Join-Path $snapDir "$name-after.txt")
        $sr.leftovers = @(Compare-E2ESnapshot $before $after $noise)
        if ($sr.leftovers.Count -gt 0 -and $scenario.failOnLeftovers) { $sr.passed = $false }
        Add-Progress ([pscustomobject]@{ event = "leftovers"; scenario = $name; count = $sr.leftovers.Count; leftovers = @($sr.leftovers | Select-Object -First 20) })
        if (-not $sr.passed) { $allPassed = $false }
        $result.scenarios += $sr
    }
    $result.passed = $allPassed
} catch [System.Security.SecurityException] {
    $result.environmentProblem = $_.Exception.Message
} catch {
    $result.error = "$($_.Exception.Message)`n$($_.ScriptStackTrace)"
}
$result.finishedAt = (Get-Date).ToString("o")
Write-JsonFile (Join-Path $Out "result.json") $result
Add-Progress ([pscustomobject]@{ event = "done"; passed = $result.passed })
try { Stop-Transcript | Out-Null } catch { }
[IO.File]::WriteAllText((Join-Path $Out "done"), "", $Utf8)

$keep = "$($run.keepOpen)"
if ($keep -eq "always" -or ($keep -eq "onFailure" -and -not $result.passed)) { return }
& shutdown.exe /s /t 5

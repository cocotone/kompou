<#
Tests of extras\ that need no Windows Sandbox (ctest extras.*): every script parses and is saved
with a BOM, the .wsb of a Japanese folder, the messages for the PC's problems, the scenario checks,
the leftover comparison, the JSON reader for inspect, and the automatic expectation of a package.

  powershell -ExecutionPolicy Bypass -File tests\extras\extras-tests.ps1 [-Kompou kompou.exe -Msi full.msi]

Prints "PASS"/"FAIL" per check; exit code 1 when one fails. Saved as UTF-8 with a BOM.
#>
param([string] $Kompou, [string] $Msi)
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$Extras = Join-Path $Root "extras"
$env:KOMPOU_E2E_ENGLISH = "1"
$failures = 0
function Check([bool] $ok, [string] $what) {
    if ($ok) { Write-Host "PASS  $what" } else { Write-Host "FAIL  $what"; $script:failures++ }
}

# A folder of this run: the tests of another build may run at the same time.
$Temp = Join-Path ([IO.Path]::GetTempPath()) "kompou-extras-$PID"
New-Item -ItemType Directory -Force -Path $Temp | Out-Null

# 1. Every script parses (this PowerShell's parser) and starts with a BOM, which Windows PowerShell 5.1
#    needs for the Japanese texts.
foreach ($f in Get-ChildItem -LiteralPath $Extras -Recurse -File | Where-Object { $_.Extension -in ".ps1", ".psm1" }) {
    $bytes = [IO.File]::ReadAllBytes($f.FullName)
    $rel = $f.FullName.Substring($Root.Length + 1)
    Check ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) "$rel starts with a UTF-8 BOM"
    $tokens = $null; $errors = $null
    [void] [System.Management.Automation.Language.Parser]::ParseFile($f.FullName, [ref] $tokens, [ref] $errors)
    Check (@($errors).Count -eq 0) "$rel parses$(if ($errors) { ': ' + (@($errors | ForEach-Object { "line $($_.Extent.StartLineNumber): $($_.Message)" }) -join '; ') })"
}
foreach ($f in Get-ChildItem -LiteralPath $Extras -Recurse -File | Where-Object { $_.Extension -eq ".json" }) {
    $rel = $f.FullName.Substring($Root.Length + 1)
    $ok = $true
    try { [void] (Get-Content -LiteralPath $f.FullName -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { $ok = $false }
    Check $ok "$rel is valid JSON"
}
foreach ($f in Get-ChildItem -LiteralPath $Extras -Recurse -File -Filter *.bat) {
    $bat = [IO.File]::ReadAllText($f.FullName)
    Check ($bat -match "`r`n" -and $bat -notmatch "[^`r]`n") "$($f.Name) has CRLF line ends"
}

Import-Module (Join-Path $Extras "lib\Console.psm1") -Force
Import-Module (Join-Path $Extras "lib\Sandbox.psm1") -Force
Import-Module (Join-Path $Extras "sandbox-e2e\Scenario.psm1") -Force

# 2. The .wsb of folders with Japanese names, spaces and XML characters.
$mapped = @(
    [pscustomobject]@{ HostFolder = "C:\テスト フォルダ\in & out"; SandboxFolder = "C:\kompou-e2e\in"; ReadOnly = $true },
    [pscustomobject]@{ HostFolder = "D:\結果 <1>"; SandboxFolder = "C:\kompou-e2e\out"; ReadOnly = $false }
)
$xml = [xml] (New-E2EWsb $mapped "powershell.exe -File C:\kompou-e2e\guest\Run-Scenario.ps1" $false)
$folders = @($xml.Configuration.MappedFolders.MappedFolder)
Check ($folders.Count -eq 2 -and $folders[0].HostFolder -eq "C:\テスト フォルダ\in & out" -and $folders[1].HostFolder -eq "D:\結果 <1>") ".wsb keeps Japanese, spaces, & and < in the folders"
Check ($folders[0].ReadOnly -eq "true" -and $folders[1].ReadOnly -eq "false") ".wsb maps in read-only and out writable"
Check ($xml.Configuration.Networking -eq "Disable") ".wsb turns networking off by default"
Check ($xml.Configuration.LogonCommand.Command -eq "powershell.exe -File C:\kompou-e2e\guest\Run-Scenario.ps1") ".wsb has the logon command"
$xml = [xml] (New-E2EWsb $mapped "x" $true)
Check ($xml.Configuration.Networking -eq "Default") ".wsb turns networking on when asked"

# 3. The PC's problems, from made-up facts.
$good = [pscustomobject]@{ build = 26200; caption = "Microsoft Windows 11 Pro"; sku = 48; sandboxInstalled = $true; hypervisorPresent = $true; firmwareVirtualization = $true; running = $false }
function With($changes) { $f = $good.PSObject.Copy(); foreach ($k in $changes.Keys) { $f.$k = $changes[$k] }; return $f }
Check ($null -eq (Get-E2EHostProblem $good)) "no problem on a Pro PC with the feature"
Check ((Get-E2EHostProblem (With @{ caption = "Microsoft Windows 11 Home"; sku = 101 })).id -eq "home") "Home edition"
Check ((Get-E2EHostProblem (With @{ sandboxInstalled = $false })).id -eq "feature") "feature not turned on"
Check ((Get-E2EHostProblem (With @{ hypervisorPresent = $false; firmwareVirtualization = $false })).id -eq "virtualization") "virtualization off"
Check ((Get-E2EHostProblem (With @{ running = $true })).id -eq "running") "a sandbox is already running"
$p = Get-E2EHostProblem (With @{ sandboxInstalled = $false })
Check ([bool] $p.what -and [bool] $p.fix -and [bool] $p.alternative) "a problem says what, how to fix it and another way"
Check (@(Get-E2EHostWarnings (With @{ build = 19045 })).Count -eq 1 -and @(Get-E2EHostWarnings $good).Count -eq 0) "old Windows builds get a warning"

# 4. Scenario checks.
$any = { param($name) "C:\$name" }
foreach ($f in Get-ChildItem -LiteralPath (Join-Path $Extras "sandbox-e2e\scenarios") -Filter *.json) {
    $read = Read-E2EScenario $f.FullName
    $problems = @(Test-E2EScenario $read.scenario $f.DirectoryName $any)
    Check ($problems.Count -eq 0) "scenarios\$($f.Name) has no mistakes$(if ($problems) { ': ' + ($problems -join '; ') })"
}
$bad = @'
{ "stopOnFailur": true, "networking": "yes", "steps": [
  { "action": "instal", "msi": "a.msi" },
  { "action": "repair" },
  { "action": "install", "msi": "a.msi", "expect": { "path": ["C:\\x"], "auto": "yes" }, "removeFirst": ["x"] },
  { "action": "uninstall", "expectExitCode": "abc" },
  { "action": "run" }
] }
'@ | ConvertFrom-Json
$problems = @(Test-E2EScenario $bad "." $any)
$expected = @(
    'stopOnFailur: unknown key; did you mean "stopOnFailure"?',
    'networking: expected true or false',
    'steps[0].action: unknown action "instal"; did you mean "install"?',
    'steps[1]: "repair" needs an earlier install or upgrade step',
    'steps[2].removeFirst: not used by "install"',
    'steps[2].expect.path: unknown key; did you mean "paths"?',
    'steps[2].expect.auto: expected true or false',
    'steps[3].expectExitCode: "abc" is not an exit code (a number, or a string such as "0xC0000135")',
    'steps[4].command: missing; the program or command line to run'
)
foreach ($e in $expected) { Check ($problems -contains $e) "scenario mistake: $e" }
Check ($problems.Count -eq $expected.Count) "no other scenario mistakes ($($problems.Count) found)"
$none = { param($name) $null }
Check (@(Test-E2EScenario ('{ "steps": [{ "action": "install", "msi": "gone.msi" }] }' | ConvertFrom-Json) "C:\dir" $none) -contains 'steps[0].msi: "gone.msi" not found (relative to C:\dir)') "a missing .msi"
$tmp = Join-Path $Temp "kompou-extras-test.json"
[IO.File]::WriteAllText($tmp, '{ "steps": [ { "action": "install", } ')
$read = Read-E2EScenario $tmp
Remove-Item -LiteralPath $tmp
Check ($null -eq $read.scenario -and @($read.problems).Count -eq 1 -and $read.problems[0] -like "kompou-extras-test.json: not valid JSON: *" -and $read.problems[0] -notmatch "`n") "invalid JSON gives one line"
# files, precondition, the output patterns and the lists of run and exec steps.
$base = Join-Path $Temp "files"
New-Item -ItemType Directory -Force -Path (Join-Path $base "a\setup"), (Join-Path $base "b\setup") | Out-Null
$more = @'
{ "files": ["a\\setup", "b\\setup", "gone"], "steps": [
  { "action": "run", "command": "x", "precondition": "yes", "outputPatterns": ["(unclosed"], "expect": "auto" },
  { "action": "exec", "command": "x", "expect": { "auto": true, "paths": ["C:\\x"] } },
  { "action": "run", "command": "x", "precondition": true, "outputPatterns": ["ok"], "absentOutputPatterns": ["FAILED"], "expect": { "paths": ["C:\\x"] } }
] }
'@ | ConvertFrom-Json
$problems = @(Test-E2EScenario $more $base $any)
$expected = @(
    'files: "b\setup" and "a\setup" have the same name in the sandbox (%KOMPOU_E2E_IN%\setup)',
    "files: ""gone"" not found (relative to $base)",
    'steps[0].precondition: expected true or false',
    'steps[0].outputPatterns: "(unclosed" is not a valid regex',
    'steps[0].expect: "run" installs no package, so nothing is checked automatically; give lists such as { "paths": [...] }',
    'steps[1].expect: "exec" installs no package, so nothing is checked automatically; give lists such as { "paths": [...] }'
)
foreach ($e in $expected) { Check ($problems -contains $e) "scenario mistake: $e" }
Check ($problems.Count -eq $expected.Count) "no other mistakes with files and run steps ($($problems.Count) found)"
Remove-Item -LiteralPath $base -Recurse -Force
$generated = New-E2EMsiScenario "app.msi" "app"
Check (@(Test-E2EScenario $generated "." $any).Count -eq 0 -and @($generated.steps).Count -eq 2) "the scenario of a dropped .msi"

# 5. Leftovers: the new entries without the noise, only the topmost of a new tree.
. (Join-Path $Extras "sandbox-e2e\guest\Snapshot.ps1")
$noise = Get-E2ENoise (Join-Path $Extras "sandbox-e2e\guest\noise.json")
$before = @("file:C:\Users\U\AppData\Local\", "key:HKLM\SOFTWARE\Microsoft\Wbem")
$after = $before + @(
    "file:C:\Users\U\AppData\Local\Programs\",
    "file:C:\Users\U\AppData\Local\Programs\Common\",
    "file:C:\Users\U\AppData\Local\Programs\My App\",
    "file:C:\Users\U\AppData\Local\Programs\My App\app.exe",
    "file:C:\Users\U\AppData\Local\Temp\x.log",
    "key:HKLM\SOFTWARE\Microsoft\Wbem\CIMOM",
    "key:HKLM\SOFTWARE\Me",
    "value:HKLM\SOFTWARE\Me|Version",
    "value:HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\BITS|DatabaseVersion",
    "key:HKLM\SOFTWARE\WOW6432Node\Policies\Microsoft\Windows\BITS",
    "value:HKLM\SYSTEM\CurrentControlSet\Services\BITS|DelayedAutostart",
    "service:MyService"
)
$left = @(Compare-E2ESnapshot $before $after $noise)
$want = @("file:C:\Users\U\AppData\Local\Programs\My App\", "key:HKLM\SOFTWARE\Me", "service:MyService")
Check (($left -join "|") -eq ($want -join "|")) "leftovers: $($left -join ', ')"

# 6. The JSON reader for inspect: Windows Installer properties are case-sensitive.
. (Join-Path $Extras "sandbox-e2e\guest\Checks.ps1")
. (Join-Path $Extras "sandbox-e2e\guest\Expect.ps1")
$j = ConvertFrom-E2EJson '{"properties":{"FAIL":"1","Fail":"x"},"list":[1,{"a":true}],"n":2.5,"none":null}'
Check ($j.properties.FAIL -ceq "1" -and $j.properties.'Fail (2)' -ceq "x") "keys that differ only in case"
Check ($j.list.Count -eq 2 -and $j.list[0] -eq 1 -and $j.list[1].a -eq $true -and $j.n -eq 2.5 -and $null -eq $j.none) "arrays, numbers, booleans and null"

# 7. The permissions of a registry key, a folder and a service, right and wrong.
foreach ($target in "HKLM:\SOFTWARE\Microsoft", "Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft", $env:windir, "service:EventLog") {
    $m = try { Get-AclMismatch "$target|D:.*\(A;[^)]*;;;SY\)" } catch { "$_" }
    Check (-not $m) "the permissions of $target are read$(if ($m) { ": $m" })"
    $m = try { Get-AclMismatch "$target|\(A;[^)]*;;;S-1-5-21-1-2-3-4\)" } catch { "" }
    Check ($m -like "permissions of $target (*D:*) do not match *") "wrong permissions of $target are reported"
}

# The text of a file, whatever its encoding, and names with the characters of wildcards.
$text = Join-Path $Temp "text.ini"
$line = "Name=設定 é"
$ansi = [Text.Encoding]::GetEncoding(0)
foreach ($case in @(
        @("UTF-8", (New-Object Text.UTF8Encoding $false), $line), @("UTF-8 with a BOM", (New-Object Text.UTF8Encoding $true), $line),
        @("UTF-16", [Text.Encoding]::Unicode, $line), @("the ANSI code page", $ansi, $ansi.GetString($ansi.GetBytes($line))))) {
    [IO.File]::WriteAllText($text, "[A]`r`n$($case[2])`r`n", $case[1])
    $m = Get-FileContentMismatch "$text|(?m)^$([regex]::Escape($case[2]))\r?$"
    Check (-not $m) "the text of a file in $($case[0])$(if ($m) { ": $m" })"
}
Check ((Get-FileContentMismatch "$text|Name=other") -like "the text of * does not match *") "a wrong text of a file is reported"
[IO.File]::WriteAllText($text, "")
Check (-not (Get-FileContentMismatch "$text|^$")) "an empty file has an empty text"
Remove-Item -LiteralPath $text
Check ((Test-ExpectItem (New-ExpectItem "service" "EventLog")) -and (Test-ExpectItem (New-ExpectItem "runningService" "EventLog"))) "a service is found by its name"
foreach ($case in @("service", "*"), @("service", "[E]ventLog"), @("firewallRule", "*"), @("scheduledTask", "\Microsoft\Windows\Defrag\*")) {
    Check (-not (Test-ExpectItem (New-ExpectItem $case[0] $case[1]))) "$($case[0]) $($case[1]) is a name, not a wildcard"
}

# 8. The keys of createKey after an uninstallation, with keys that are there on every PC (not empty) or on none.
function Get-RemovedKeys([object[]] $registry, [string[]] $permanent = @(), [string] $state = "removed", [string[]] $existing = @()) {
    $rows = @($registry | ForEach-Object {
        $component, $action, $key = $_ -split " ", 3
        [pscustomobject]@{ component = $component; action = $action; key = $key; actualKey = "HKLM\$key"; name = "V" }
    })
    $ids = @($rows | ForEach-Object { $_.component } | Sort-Object -Unique)
    $made = [pscustomobject]@{
        components = @($ids | ForEach-Object { [pscustomobject]@{ id = $_; permanent = $permanent -contains $_ } })
        directories = @(); registry = $rows
        uninstall = [pscustomobject]@{ leftovers = @($rows | Where-Object { $_.action -eq "createKey" } |
            ForEach-Object { [pscustomobject]@{ kind = "registry"; component = $_.component; text = "Key $($_.key) is created" } }) }
    }
    foreach ($list in "files", "duplicateFiles", "fonts", "shortcuts", "createFolders", "environment", "services", "comClasses",
        "fileAssociations", "typeLibraries", "iniFiles") { $made | Add-Member -NotePropertyName $list -NotePropertyValue @() }
    $e = Get-E2EAutoExpectation $made $state $existing
    $list = { param($items) (@($items | Where-Object { $_.kind -eq "registryKey" } | ForEach-Object { $_.target } | Sort-Object -Unique) -join ", ") }
    "gone: $(& $list $e.absent); kept: $(& $list $e.kept)"
}
$no = "Software\kompou-extras-tests\App"
$gone = "gone: HKLM\Software\kompou-extras-tests, HKLM\$no"
$r = Get-RemovedKeys "A createKey $no", "A write $no"
Check ($r -eq "$gone; kept: ") "a created key with a value goes with it ($r)"
$r = Get-RemovedKeys "A createKey $no", "B write $no\Sub"
Check ($r -eq "$gone, HKLM\$no\Sub; kept: ") "a created key goes with the value of a key below it ($r)"
$r = Get-RemovedKeys "A createKey $no"
Check ($r -eq "gone: ; kept: HKLM\$no") "a created key without a value stays ($r)"
$r = Get-RemovedKeys "A createKey $no", "A write $($no)2"
Check ($r -like "*; kept: HKLM\$no") "the value of another key does not count ($r)"
$r = Get-RemovedKeys @("A createKey $no", "A write $no") "A"
Check ($r -eq "gone: ; kept: HKLM\$no") "a created key of a permanent component stays ($r)"
$r = Get-RemovedKeys "A createKey Software\Microsoft", "A write Software\Microsoft"
Check ($r -eq "gone: ; kept: HKLM\Software\Microsoft") "a created key that holds something else stays ($r)"
$r = Get-RemovedKeys @("A createKey $no", "B createKey $($no)2") "B" "rolledBack"
Check ($r -eq "$gone, HKLM\$($no)2; kept: ") "a rollback leaves no created key, also of a permanent component ($r)"
$r = Get-RemovedKeys @("A createKey $no") @() "rolledBack" @("k|HKLM\$no", "k|HKLM\Software\kompou-extras-tests")
Check ($r -eq "gone: ; kept: ") "a rollback may leave a key that was there before ($r)"

# 9. The automatic expectation of a package that is not installed: everything it installs is absent.
if ($Kompou -and $Msi) {
    $out = Join-Path $Temp "inspect.json"
    $inspect = Get-E2EInspect $Kompou $Msi @() $out
    Remove-Item -LiteralPath $out
    if ((Get-E2EProductState $inspect.package.productCode) -ne 5) {
        $e = Get-E2EAutoExpectation $inspect "installed" @()
        $names = @($e.absent | ForEach-Object { Format-ExpectItem $_ })
        Check ($e.present.Count -eq 0 -and $e.absent.Count -gt 0) "automatic expectation of $(Split-Path -Leaf $Msi): $($e.absent.Count) items, none installed"
        Check (@($names | Where-Object { $_ -like "path *README.txt" }).Count -eq 1) "the expectation has README.txt"
        Check ($inspect.arp.registryKey -like "HKLM\Software\*\Uninstall\{*}") "the Add/Remove Programs entry is under HKLM: $($inspect.arp.registryKey)"
    } else {
        Write-Host "SKIP  automatic expectation: $(Split-Path -Leaf $Msi) is installed on this PC"
    }
}

Remove-Item -LiteralPath $Temp -Recurse -Force
if ($failures) { Write-Host "$failures check(s) failed"; exit 1 }
Write-Host "all checks passed"

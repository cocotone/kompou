# Scenarios of the sandbox E2E test (format kompou-sandbox-scenario/1): reading, checking before the
# sandbox starts (with the place and a fix for each mistake), and the scenario for a dropped .msi.
# Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

$script:TopKeys = @('$schema', "format", "name", "description", "networking", "stopOnFailure", "failOnLeftovers", "files", "steps")
$script:Actions = @("install", "repair", "modify", "upgrade", "downgrade", "uninstall", "exec", "run")
$script:StepKeys = @{
    install   = @("msi", "properties", "expect", "expectExitCode", "ui", "precondition")
    upgrade   = @("msi", "properties", "expect", "expectExitCode", "ui", "precondition")
    downgrade = @("msi", "properties", "expect", "expectExitCode", "ui", "precondition")
    repair    = @("properties", "expect", "expectExitCode", "ui", "removeFirst", "mode", "precondition")
    modify    = @("properties", "expect", "expectExitCode", "ui", "precondition")
    uninstall = @("properties", "expect", "expectExitCode", "ui", "precondition")
    exec      = @("command", "arguments", "allowedExitCodes", "expect", "precondition")
    run       = @("command", "expectExitCode", "expect", "outputPatterns", "absentOutputPatterns", "precondition")
}
$script:ExpectKeys = @("auto", "paths", "absentPaths", "registryKeys", "absentRegistryKeys", "keptRegistryKeys",
    "registryValues", "environmentVariables", "pathEntries", "services", "runningServices", "firewallRules",
    "scheduledTasks", "comClasses", "fileContents", "acls", "logPatterns", "absentLogPatterns")
$script:Format = "kompou-sandbox-scenario/1"

function Get-EditDistance([string] $a, [string] $b) {
    $a = $a.ToLower(); $b = $b.ToLower()
    $d = New-Object 'int[,]' ($a.Length + 1), ($b.Length + 1)
    for ($i = 0; $i -le $a.Length; $i++) { $d[$i, 0] = $i }
    for ($j = 0; $j -le $b.Length; $j++) { $d[0, $j] = $j }
    for ($i = 1; $i -le $a.Length; $i++) {
        for ($j = 1; $j -le $b.Length; $j++) {
            $cost = if ($a[$i - 1] -eq $b[$j - 1]) { 0 } else { 1 }
            $up = $d[($i - 1), $j] + 1
            $left = $d[$i, ($j - 1)] + 1
            $diagonal = $d[($i - 1), ($j - 1)] + $cost
            $d[$i, $j] = [Math]::Min([Math]::Min($up, $left), $diagonal)
        }
    }
    return $d[$a.Length, $b.Length]
}

# "; did you mean "paths"?" for a key close to a known one, or "".
function Get-Suggestion([string] $key, [string[]] $known) {
    $best = $null; $bestDistance = 3
    foreach ($k in $known) {
        $dist = Get-EditDistance $key $k
        if ($k.StartsWith($key, [StringComparison]::OrdinalIgnoreCase) -or $key.StartsWith($k, [StringComparison]::OrdinalIgnoreCase)) { $dist = [Math]::Min($dist, 1) }
        if ($dist -lt $bestDistance) { $best = $k; $bestDistance = $dist }
    }
    if ($best) { return "; did you mean ""$best""?" }
    return ""
}

function Test-StringList($value) {
    foreach ($v in @($value)) { if ($null -ne $v -and -not ($v -is [string])) { return $false } }
    return $true
}

# The mistakes of a scenario (an object from ConvertFrom-Json), as "place: problem" texts.
# -BaseDir: the folder the .msi paths are relative to; -FindMsi: a script block that returns the full
# path of a .msi name or $null (defaults to the file relative to -BaseDir).
function Test-E2EScenario($Scenario, [string] $BaseDir = ".", [scriptblock] $FindMsi = $null) {
    $problems = @()
    if (-not $FindMsi) { $FindMsi = { param($name) $p = Join-Path $BaseDir $name; if (Test-Path -LiteralPath $p -PathType Leaf) { (Resolve-Path -LiteralPath $p).Path } else { $null } }.GetNewClosure() }
    if ($null -eq $Scenario -or $Scenario -is [string] -or $Scenario -is [array]) { return @("scenario: expected an object with ""steps""") }
    foreach ($p in $Scenario.PSObject.Properties) {
        if ($p.Name -notin $script:TopKeys) { $problems += "$($p.Name): unknown key$(Get-Suggestion $p.Name $script:TopKeys)" }
    }
    if ($Scenario.format -and $Scenario.format -ne $script:Format) { $problems += "format: ""$($Scenario.format)"" is not supported; expected ""$($script:Format)""" }
    foreach ($b in "networking", "stopOnFailure", "failOnLeftovers") {
        $v = $Scenario.$b
        if ($null -ne $v -and -not ($v -is [bool])) { $problems += "${b}: expected true or false" }
    }
    # Files and folders copied into the sandbox's %KOMPOU_E2E_IN% under their own names.
    if ($null -ne $Scenario.files) {
        if (-not (Test-StringList $Scenario.files)) { $problems += "files: expected a list of files or folders" }
        else {
            $leaves = @{}
            foreach ($f in @($Scenario.files)) {
                if (-not $f) { continue }
                if (-not (Test-Path -LiteralPath (Join-Path $BaseDir $f))) { $problems += "files: ""$f"" not found (relative to $BaseDir)" }
                $leaf = Split-Path -Leaf $f
                if ($leaves.ContainsKey($leaf)) { $problems += "files: ""$f"" and ""$($leaves[$leaf])"" have the same name in the sandbox (%KOMPOU_E2E_IN%\$leaf)" }
                $leaves[$leaf] = $f
            }
        }
    }
    $steps = $Scenario.steps
    if ($null -eq $steps -or -not ($steps -is [array] -or $steps -is [Collections.IList])) {
        if ($null -eq $steps) { return $problems + @("steps: missing; add a list of steps such as [{ ""action"": ""install"", ""msi"": ""app.msi"" }]") }
        if (-not ($steps -is [Management.Automation.PSCustomObject])) { return $problems + @("steps: expected a list") }
        $steps = @($steps)
    }
    $steps = @($steps)
    if ($steps.Count -eq 0) { $problems += "steps: the list is empty" }
    $installed = $false
    for ($i = 0; $i -lt $steps.Count; $i++) {
        $s = $steps[$i]
        $at = "steps[$i]"
        if (-not ($s -is [Management.Automation.PSCustomObject])) { $problems += "${at}: expected an object"; continue }
        $action = $s.action
        if (-not $action) { $problems += "${at}.action: missing; one of $($script:Actions -join ', ')"; continue }
        if ($action -notin $script:Actions) { $problems += "${at}.action: unknown action ""$action""$(Get-Suggestion $action $script:Actions)"; continue }
        $known = @("action", "description") + $script:StepKeys[$action]
        foreach ($p in $s.PSObject.Properties) {
            if ($p.Name -notin $known) {
                if ($p.Name -in ($script:StepKeys.Values | ForEach-Object { $_ })) {
                    $problems += "$at.$($p.Name): not used by ""$action"""
                } else {
                    $problems += "$at.$($p.Name): unknown key$(Get-Suggestion $p.Name $known)"
                }
            }
        }
        if ($action -in @("install", "upgrade", "downgrade")) {
            if (-not $s.msi) { $problems += "$at.msi: missing; the .msi to $action" }
            elseif (-not ($s.msi -is [string])) { $problems += "$at.msi: expected a file name" }
            elseif (-not (& $FindMsi $s.msi)) { $problems += "$at.msi: ""$($s.msi)"" not found (relative to $BaseDir)" }
            if ($action -ne "downgrade") { $installed = $true }
        }
        if ($action -in @("repair", "modify", "uninstall") -and -not $installed) {
            $problems += "${at}: ""$action"" needs an earlier install or upgrade step"
        }
        if ($action -eq "uninstall") { $installed = $false }
        if ($action -in @("exec", "run") -and -not ($s.command -is [string] -and $s.command)) { $problems += "$at.command: missing; the program or command line to run" }
        if ($null -ne $s.properties -and -not ($s.properties -is [Management.Automation.PSCustomObject])) { $problems += "$at.properties: expected an object such as { ""INSTALLFOLDER"": ""C:\\App\\"" }" }
        if ($null -ne $s.ui -and $s.ui -notin @("none", "basic", "full")) { $problems += "$at.ui: expected ""none"", ""basic"" or ""full""" }
        if ($null -ne $s.removeFirst -and -not (Test-StringList $s.removeFirst)) { $problems += "$at.removeFirst: expected a list of paths" }
        if ($null -ne $s.precondition -and -not ($s.precondition -is [bool])) { $problems += "$at.precondition: expected true or false" }
        foreach ($patKey in "outputPatterns", "absentOutputPatterns") {
            if ($null -eq $s.$patKey) { continue }
            if (-not (Test-StringList $s.$patKey)) { $problems += "$at.${patKey}: expected a list of regexes"; continue }
            foreach ($pat in @($s.$patKey)) { try { [void] [regex]::new($pat) } catch { $problems += "$at.${patKey}: ""$pat"" is not a valid regex" } }
        }
        if ($action -in @("exec", "run") -and $null -ne $s.expect -and ($s.expect -is [string] -or $s.expect.auto)) {
            $problems += "$at.expect: ""$action"" installs no package, so nothing is checked automatically; give lists such as { ""paths"": [...] }"
        }
        foreach ($codeKey in "expectExitCode", "allowedExitCodes") {
            foreach ($c in @($s.$codeKey)) {
                if ($null -eq $c) { continue }
                if (-not ($c -is [int] -or $c -is [long] -or ($c -is [string] -and $c -match '^(0x[0-9a-fA-F]+|-?\d+)$'))) { $problems += "$at.${codeKey}: ""$c"" is not an exit code (a number, or a string such as ""0xC0000135"")" }
            }
        }
        $e = $s.expect
        if ($null -ne $e) {
            if ($e -is [string]) {
                if ($e -notin @("auto", "none")) { $problems += "$at.expect: expected ""auto"", ""none"" or an object" }
            } elseif ($e -is [Management.Automation.PSCustomObject]) {
                foreach ($p in $e.PSObject.Properties) {
                    if ($p.Name -notin $script:ExpectKeys) { $problems += "$at.expect.$($p.Name): unknown key$(Get-Suggestion $p.Name $script:ExpectKeys)" }
                    elseif ($p.Name -eq "auto") { if (-not ($p.Value -is [bool])) { $problems += "$at.expect.auto: expected true or false" } }
                    elseif (-not (Test-StringList $p.Value)) { $problems += "$at.expect.$($p.Name): expected a list of strings" }
                }
            } else { $problems += "$at.expect: expected ""auto"", ""none"" or an object" }
        }
    }
    return $problems
}

# Reads a scenario file; returns @{ scenario; problems }.
function Read-E2EScenario([string] $Path) {
    try {
        $text = Get-Content -LiteralPath $Path -Raw -Encoding UTF8
        $scenario = $text | ConvertFrom-Json
    } catch {
        # Windows PowerShell 5.1 appends the whole text to the message; keep its first line.
        $message = ("$($_.Exception.Message)" -split "\r?\n")[0] -replace ':\s*\{?\s*$', ''
        return @{ scenario = $null; problems = @("$(Split-Path -Leaf $Path): not valid JSON: $message") }
    }
    return @{ scenario = $scenario; problems = @() }
}

# The scenario for a .msi without one: install it, check it, uninstall it, check for leftovers.
function New-E2EMsiScenario([string] $MsiName, [string] $Name) {
    return [pscustomobject]@{
        format = $script:Format
        name   = $Name
        steps  = @(
            [pscustomobject]@{ action = "install"; msi = $MsiName; expect = "auto" },
            [pscustomobject]@{ action = "uninstall"; expect = "auto" }
        )
    }
}

Export-ModuleMember -Function Test-E2EScenario, Read-E2EScenario, New-E2EMsiScenario, Get-Suggestion

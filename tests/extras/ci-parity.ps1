<#
The automatic expectation of the sandbox E2E test (extras\sandbox-e2e, a .msi without a scenario)
against the round trips of CI (ctest extras.ci-parity): for every call of tests/smoke/roundtrip.ps1
in .github/workflows/ci.yml, what the call expects to be installed must be part of what
`kompou inspect` says a default installation (with the call's -Properties) installs, and what it
expects to be absent must not be.

Nothing is installed: the components a default installation installs are predicted from inspect
(their features selected by default and their conditions). The calls are read from ci.yml with the
PowerShell parser: only variable assignments without commands and the roundtrip.ps1 calls are
evaluated, so the other commands of the CI steps do not run.

Not compared (the automatic expectation does not derive them): firewall rules and scheduled tasks
(native custom actions), ACLs, file contents and log patterns.

  powershell -ExecutionPolicy Bypass -File tests\extras\ci-parity.ps1 -Kompou kompou.exe -Out build\x64\tests\out

Exit code 1 when an expectation is missing. Saved as UTF-8 with a BOM.
#>
param([Parameter(Mandatory = $true)] [string] $Kompou, [Parameter(Mandatory = $true)] [string] $Out)
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$Out = (Resolve-Path $Out).Path
. (Join-Path $Root "extras\sandbox-e2e\guest\Checks.ps1")
. (Join-Path $Root "extras\sandbox-e2e\guest\Expect.ps1")

# The run blocks of ci.yml ("run: |" and the lines indented below it) that call roundtrip.ps1.
$lines = Get-Content -LiteralPath (Join-Path $Root ".github\workflows\ci.yml") -Encoding UTF8
$blocks = @()
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -notmatch '^(\s*)(- )?run: \|\s*$') { continue }
    $indent = $Matches[1].Length
    $body = New-Object System.Collections.Generic.List[string]
    $cut = -1
    for ($j = $i + 1; $j -lt $lines.Count; $j++) {
        $l = $lines[$j]
        if ($l.Trim() -eq "") { $body.Add(""); continue }
        $lead = $l.Length - $l.TrimStart().Length
        if ($lead -le $indent) { break }
        if ($cut -lt 0) { $cut = $lead }
        $body.Add($l.Substring([Math]::Min($cut, $lead)))
    }
    $text = $body -join "`n"
    if ($text -match 'roundtrip\.ps1') { $blocks += $text }
}
if (-not $blocks) { throw "no roundtrip.ps1 calls in ci.yml" }

# A function with roundtrip.ps1's parameters that records each call.
$rtAst = [System.Management.Automation.Language.Parser]::ParseFile((Join-Path $Root "tests\smoke\roundtrip.ps1"), [ref] $null, [ref] $null)
$script:Calls = New-Object System.Collections.ArrayList
Invoke-Expression "function Record-RoundTrip { $($rtAst.ParamBlock.Extent.Text) [void] `$script:Calls.Add(@{} + `$PSBoundParameters) }"

$out = $Out   # the folder of the built packages; ci.yml's own assignment of $out is left out
foreach ($block in $blocks) {
    $errors = $null
    $ast = [System.Management.Automation.Language.Parser]::ParseInput($block, [ref] $null, [ref] $errors)
    if ($errors) { throw "ci.yml: a run block does not parse: $($errors[0].Message)" }
    foreach ($st in $ast.EndBlock.Statements) {
        if ($st -is [System.Management.Automation.Language.AssignmentStatementAst]) {
            if ($st.Left.Extent.Text -eq '$out') { continue }
            $commands = $st.Right.FindAll({ param($n) $n -is [System.Management.Automation.Language.CommandAst] }, $true)
            if (@($commands).Count -gt 0) { continue }
            . ([scriptblock]::Create($st.Extent.Text))
        } elseif ($st -is [System.Management.Automation.Language.PipelineAst] -and @($st.PipelineElements).Count -eq 1 -and
                  $st.PipelineElements[0] -is [System.Management.Automation.Language.CommandAst] -and
                  $st.PipelineElements[0].GetCommandName() -eq "./tests/smoke/roundtrip.ps1") {
            $text = $st.Extent.Text -replace '^\./tests/smoke/roundtrip\.ps1', 'Record-RoundTrip'
            . ([scriptblock]::Create($text))
        }
    }
}
Write-Host "ci-parity: $($script:Calls.Count) round trip(s) in ci.yml"

# Registry keys compared as "HKLM\software\..." (HKLM:\Software\Classes is HKCR).
function Format-Key([string] $k) {
    $k = $k -replace '^Registry::', '' -replace '^(HK\w+):\\?', '$1\'
    $k = $k -replace '^HKEY_LOCAL_MACHINE\\', 'HKLM\' -replace '^HKEY_CURRENT_USER\\', 'HKCU\' -replace '^HKEY_CLASSES_ROOT\\', 'HKCR\'
    $k = $k -replace '^HKLM\\SOFTWARE\\Classes\\', 'HKCR\'
    return $k.TrimEnd("\").ToLowerInvariant()
}
function Format-PathText([string] $p) { return $p.TrimEnd("\").ToLowerInvariant() }

$failures = 0; $checked = 0; $skipped = 0
foreach ($call in $script:Calls) {
    $msi = $call["Msi"]
    $name = Split-Path -Leaf $msi
    $props = @($call["Properties"] | Where-Object { $_ })
    $label = "$name$(if ($props) { ' ' + ($props -join ' ') })"
    if (-not (Test-Path -LiteralPath $msi)) { Write-Host "SKIP  ${label}: not built"; $skipped++; continue }
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "kompou-ci-parity.json"
    $inspect = Get-E2EInspect $Kompou $msi $props $tmp
    Remove-Item -LiteralPath $tmp
    $e = Get-E2EAutoExpectation $inspect "installed" @() (Get-E2EPredictedComponents $inspect)

    $paths = @{}; $keys = @{}; $names = @{}
    foreach ($i in $e.present) {
        switch ($i.kind) {
            "path" { $paths[(Format-PathText $i.target)] = $true }
            { $_ -in "registryKey", "registryValue", "comClass" } {
                # A key exists with the keys above it.
                $k = Format-Key "$($i.hive)\$($i.key)"
                while ($k -match '\\') { $keys[$k] = $true; $k = $k.Substring(0, $k.LastIndexOf("\")) }
                if ($i.kind -eq "comClass") { $names["comclass:" + ("$($i.target)" -replace ' .*$', '').ToLowerInvariant()] = $true }
            }
            default { $names["$($i.kind):$($i.target)".ToLowerInvariant()] = $true }
        }
    }
    $missing = @(); $notDerived = @()
    # Files that MoveFile copies or moves from what was there before the installation, and the
    # interfaces Windows Installer registers from a type library's content, are not in inspect.
    $moved = @($inspect.moveFiles | Where-Object { $_.destination } | ForEach-Object { Format-PathText $_.destination })
    foreach ($p in @($call["Paths"])) {
        if (-not $p) { continue }
        $checked++
        if ($paths.ContainsKey((Format-PathText $p))) { continue }
        $parent = Format-PathText (Split-Path -Parent $p)
        if ($moved -contains $parent) { $notDerived += "path $p (moved from files present before the installation)" } else { $missing += "path $p" }
    }
    foreach ($k in @($call["RegistryKeys"])) {
        if (-not $k) { continue }
        $checked++
        if ($keys.ContainsKey((Format-Key $k))) { continue }
        if ((Format-Key $k) -like "hkcr\interface\*") { $notDerived += "registry key $k (from the type library's content)" } else { $missing += "registry key $k" }
    }
    foreach ($v in @($call["RegistryValues"])) {
        if (-not $v) { continue }
        $checked++
        $k = ($v -split '\|', 2)[0]
        if (-not $keys.ContainsKey((Format-Key $k))) { $missing += "registry value $v" }
    }
    foreach ($pair in @(@("EnvironmentVariables", "environmentVariable"), @("PathEntries", "pathEntry"), @("Services", "service"), @("RunningServices", "runningService"))) {
        foreach ($n in @($call[$pair[0]])) {
            if (-not $n) { continue }
            $checked++
            $t = if ($pair[1] -eq "pathEntry") { $n.TrimEnd("\") } else { $n }
            if (-not $names.ContainsKey("$($pair[1]):$t".ToLowerInvariant())) { $missing += "$($pair[1]) $n" }
        }
    }
    foreach ($c in @($call["ComClasses"])) {
        if (-not $c -or $c -notmatch '^\{[0-9A-Fa-f-]{36}\}$') { continue }   # a ProgId: checked as a registry key by CI
        $checked++
        if (-not $names.ContainsKey("comclass:" + $c.ToLowerInvariant())) { $missing += "COM class $c" }
    }
    foreach ($p in @($call["AbsentPaths"])) { if ($p) { $checked++; if ($paths.ContainsKey((Format-PathText $p))) { $missing += "path $p is expected although CI expects it absent" } } }
    foreach ($k in @($call["AbsentRegistryKeys"])) { if ($k) { $checked++; if ($keys.ContainsKey((Format-Key $k))) { $missing += "registry key $k is expected although CI expects it absent" } } }

    if ($missing) {
        Write-Host "FAIL  ${label}:"
        foreach ($m in $missing) { Write-Host "        $m" }
        $failures++
    } else {
        Write-Host "PASS  $label ($($e.present.Count) expected items)"
    }
    foreach ($n in $notDerived) { Write-Host "        not derived: $n" }
}
Write-Host "ci-parity: $checked CI expectation(s) compared, $skipped round trip(s) skipped, $failures failing"
if ($failures -or $checked -eq 0) { exit 1 }
Write-Host "all round trips covered"

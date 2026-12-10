<#
.SYNOPSIS
The lifecycle of tests/smoke/lifecycle.mjs as a scenario of the sandbox E2E test
(extras/sandbox-e2e), so that both judge the same eight steps.

.DESCRIPTION
Builds the two versions of tests/lifecycle/product.ts for one scope and platform, writes a scenario
next to them and runs it with extras/sandbox-e2e/Invoke-SandboxE2E.ps1 in Windows Sandbox:

  1. rollback   v1 with FAIL=1 fails and leaves nothing
  2. install    v1
  3. repair     a deleted file and a deleted registry value come back (msiexec /fomus)
  4. change     ADDLOCAL=Extras adds extras.txt, REMOVE=Extras removes it again
  5. rollback   the upgrade to v2 with FAIL=1 fails; with -Schedule afterInstallInitialize v1 stays,
                with afterInstallValidate v1 is gone and is installed again
  6. upgrade    v2 replaces v1
  7. downgrade  v1 over v2 is refused, v2 stays
  8. uninstall  v2, and nothing is left (leftovers fail the scenario)

The automatic expectation (kompou inspect in the sandbox) checks the files, the registry values and
the registration; the scenario adds the text of app.txt and the Version value, as lifecycle.mjs does.

Needs kompou.exe and esbuild (npm ci) for the custom action, and Windows Sandbox.
Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tests\smoke\sandbox-lifecycle.ps1 -Scope perMachine -Platform x86
#>
param(
    [ValidateSet("perMachine", "perUser", "perUserOrMachine")] [string] $Scope = "perUser",
    [ValidateSet("x64", "x86", "arm64")] [string] $Platform = "x64",
    # majorUpgrade.schedule; default afterInstallInitialize for per-machine and afterInstallValidate
    # otherwise (see tests/lifecycle/product.ts for why).
    [ValidateSet("", "afterInstallValidate", "afterInstallInitialize")] [string] $Schedule = "",
    # Properties for every installation, e.g. 'MSIINSTALLPERUSER=' for a per-machine installation of a
    # perUserOrMachine package.
    [string[]] $Properties = @(),
    [string] $Kompou,
    [string] $OutDir,
    [ValidateSet("never", "always", "onFailure")] [string] $KeepOpen = "never"
)
$ErrorActionPreference = "Stop"
$Root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
if (-not $Kompou) { $Kompou = Join-Path $Root "build\x64\src\Release\kompou.exe" }
if (-not $Schedule) { $Schedule = if ($Scope -eq "perMachine") { "afterInstallInitialize" } else { "afterInstallValidate" } }
if (-not $OutDir) { $OutDir = Join-Path $Root "build\sandbox-lifecycle\$Scope-$Platform-$Schedule" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$props = [ordered]@{}
foreach ($p in $Properties) {
    $name, $value = $p -split "=", 2
    $props[$name] = "$value".Trim('"')
}
$perMachine = $Scope -eq "perMachine" -or ($Scope -eq "perUserOrMachine" -and $props.Contains("MSIINSTALLPERUSER") -and -not $props["MSIINSTALLPERUSER"])

foreach ($v in "1.0.0", "1.1.0") {
    $env:KOMPOU_LIFECYCLE_VERSION = $v
    $env:KOMPOU_LIFECYCLE_SCOPE = $Scope
    $env:KOMPOU_LIFECYCLE_PLATFORM = $Platform
    $env:KOMPOU_LIFECYCLE_SCHEDULE = $Schedule
    $ErrorActionPreference = "Continue"
    $output = & $Kompou build (Join-Path $Root "tests\lifecycle\product.ts") -o (Join-Path $OutDir "lifecycle-$v.msi") 2>&1 | Out-String
    $ErrorActionPreference = "Stop"
    if ($LASTEXITCODE -ne 0) { throw "building $v failed:`n$output" }
}

# Where the product goes, as the sandbox sees it.
if ($perMachine) {
    $folder = if ($Platform -eq "x86") { "%ProgramFiles(x86)%" } else { "%ProgramFiles%" }
    $regKey = "HKLM:\Software\" + $(if ($Platform -eq "x86") { "WOW6432Node\" } else { "" }) + "Kompou lifecycle\$Scope"
} else {
    $folder = "%LOCALAPPDATA%\Programs"
    $regKey = "HKCU:\Software\Kompou lifecycle\$Scope"
}
$folder += "\Kompou lifecycle $Scope"
$app = "$folder\app.txt"
$extras = "$folder\extras.txt"

function Props([hashtable] $more = @{}) {
    $p = [ordered]@{}
    foreach ($k in $props.Keys) { $p[$k] = $props[$k] }
    foreach ($k in $more.Keys) { $p[$k] = $more[$k] }
    return [pscustomobject] $p
}
function Version([string] $v) {
    $escaped = [regex]::Escape($v)
    return [ordered]@{ auto = $true; fileContents = @("$app|version $escaped"); registryValues = @("$regKey|^Version=$escaped$") }
}

$steps = @(
    [ordered]@{ action = "install"; description = "1. rollback: 1.0.0 with FAIL=1"; msi = "lifecycle-1.0.0.msi"; properties = (Props @{ FAIL = "1" }); expectExitCode = 1603 },
    [ordered]@{ action = "install"; description = "2. install 1.0.0"; msi = "lifecycle-1.0.0.msi"; properties = (Props); expect = (Version "1.0.0") },
    [ordered]@{ action = "repair"; description = "3. repair a deleted file and a deleted registry value"; mode = "omus"; removeFirst = @($app, "$regKey|Version"); expect = (Version "1.0.0") },
    [ordered]@{ action = "modify"; description = "4. add the Extras feature"; properties = (Props @{ ADDLOCAL = "Extras" }); expect = [ordered]@{ auto = $true; paths = @($extras) } },
    [ordered]@{ action = "modify"; description = "4. remove the Extras feature"; properties = (Props @{ REMOVE = "Extras" }); expect = [ordered]@{ auto = $true; absentPaths = @($extras) } },
    [ordered]@{ action = "upgrade"; description = "5. rollback: the upgrade to 1.1.0 with FAIL=1"; msi = "lifecycle-1.1.0.msi"; properties = (Props @{ FAIL = "1" }); expectExitCode = 1603 }
)
if ($Schedule -eq "afterInstallValidate") {
    $steps += [ordered]@{ action = "install"; description = "5. install 1.0.0 again"; msi = "lifecycle-1.0.0.msi"; properties = (Props); expect = (Version "1.0.0") }
}
$steps += @(
    [ordered]@{ action = "upgrade"; description = "6. upgrade to 1.1.0"; msi = "lifecycle-1.1.0.msi"; properties = (Props); expect = (Version "1.1.0") },
    [ordered]@{ action = "downgrade"; description = "7. the downgrade to 1.0.0 is refused"; msi = "lifecycle-1.0.0.msi"; properties = (Props); expect = (Version "1.1.0") },
    [ordered]@{ action = "uninstall"; description = "8. uninstall 1.1.0"; expect = [ordered]@{ auto = $true; absentPaths = @($folder); absentRegistryKeys = @($regKey) } }
)
$scenario = [ordered]@{
    format          = "kompou-sandbox-scenario/1"
    name            = "lifecycle-$Scope-$Platform"
    description     = "tests/smoke/lifecycle.mjs as a scenario ($Scope, $Platform, $Schedule$(if ($Properties) { ', ' + ($Properties -join ' ') }))"
    failOnLeftovers = $true
    steps           = $steps
}
$file = Join-Path $OutDir "lifecycle.json"
[IO.File]::WriteAllText($file, ($scenario | ConvertTo-Json -Depth 10), (New-Object Text.UTF8Encoding $false))

& (Join-Path $Root "extras\sandbox-e2e\Invoke-SandboxE2E.ps1") $file -Kompou $Kompou -KeepOpen $KeepOpen -NoPrompt -OutDir (Join-Path $OutDir "runs")
exit $LASTEXITCODE

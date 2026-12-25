# Builds every definition that the ctest build.* and platform.* tests build (docs/samples,
# tests/integration, docs/cookbook, the examples, and tests/platforms/custom-actions.ts for x64, x86
# and arm64 as platform-<arch>.msi), and two of them as macOS packages (.pkg, .dmg), with a given
# kompou.exe, without a CMake build tree. CI uses it on an Arm64 runner for the ARM64 kompou.exe,
# which cannot run on the x64 runner that builds it.
#
#   pwsh tests/smoke/build-all.ps1 -Kompou <dir>\kompou.exe -Out out [-SampleBinDir <dir>] [-Validate]
#
# -SampleBinDir is the folder with sample-service.exe, sample-app.exe and sample-com-server.dll
# (docs/samples/09-*, 17-*, some docs/cookbook recipes; build\<arch>\tests\Release).
# -Validate runs ICE validation (needs the Windows SDK's MsiVal2), and then a warning fails the
# definition too, like ctest. Exits with 1 when any definition fails.
param(
    [Parameter(Mandatory)] [string] $Kompou,
    [string] $Out = "out",
    [string] $SampleBinDir = "",
    [switch] $Validate
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$kompouFull = (Resolve-Path $Kompou).Path
New-Item -ItemType Directory -Force -Path $Out | Out-Null
if ($SampleBinDir) { $env:SAMPLE_BIN_DIR = (Resolve-Path $SampleBinDir).Path }

& $kompouFull --version
if ($LASTEXITCODE -ne 0) { throw "build-all: $kompouFull does not run" }

$entries = @()
$entries += Get-ChildItem (Join-Path $root "docs\samples") -File | Where-Object { $_.Extension -in ".ts", ".js" }
$entries += Get-ChildItem (Join-Path $root "tests\integration") -File -Filter *.ts
# docs/cookbook: files starting with "_" are shared modules, not packages.
$entries += Get-ChildItem (Join-Path $root "docs\cookbook") -File -Filter *.ts | Where-Object { $_.Name -notlike "_*" }
foreach ($e in "hello", "full", "start-menu", "multi-folder", "desktop-app", "localized", "localized-pkg", "audio-plugin") {
    $entries += Get-Item (Join-Path $root "examples\$e\installer.ts")
}

# tests/platforms/custom-actions.ts once per platform (platform-<arch>.msi), like ctest platform.*:
# script custom actions with each embedded CA host.
$jobs = @($entries | ForEach-Object {
    $stem = if ($_.BaseName -eq "installer") { $_.Directory.Name } else { $_.BaseName }
    # docs/cookbook has a desktop-app too.
    if ($_.BaseName -eq "installer" -and $stem -eq "desktop-app") { $stem = "desktop-app-example" }
    [pscustomobject]@{ Stem = $stem; Path = $_.FullName; Platform = ""; Target = "msi" }
})
foreach ($p in "x64", "x86", "arm64") {
    $jobs += [pscustomobject]@{ Stem = "platform-$p"; Path = (Join-Path $root "tests\platforms\custom-actions.ts"); Platform = $p; Target = "msi" }
}
# The macOS packages: macos-pkg.yml compares their bytes between the builds, here they only have to build.
foreach ($t in "pkg", "dmg") {
    $jobs += [pscustomobject]@{ Stem = "keys-macos"; Path = (Join-Path $root "tests\integration\keys-macos.ts"); Platform = ""; Target = $t }
    $jobs += [pscustomobject]@{ Stem = "audio-plugin"; Path = (Join-Path $root "examples\audio-plugin\installer.ts"); Platform = ""; Target = $t }
}

$failed = @()
foreach ($job in $jobs) {
    $stem = "$($job.Stem).$($job.Target)"
    $env:KOMPOU_TEST_PLATFORM = $job.Platform
    $arguments = @("build", $job.Path, "--target", $job.Target, "-o", (Join-Path $Out $stem))
    if ($Validate -and $job.Target -eq "msi") { $arguments += "--validate" }
    # kompou writes progress to stderr; Windows PowerShell 5.1 turns that into errors under "Stop".
    $ErrorActionPreference = "Continue"
    $output = & $kompouFull @arguments 2>&1 | ForEach-Object { "$_" } | Out-String
    $ErrorActionPreference = "Stop"
    $ok =$LASTEXITCODE -eq 0 -and -not ($Validate -and $output -match "[1-9][0-9]* warning\(s\)")
    if ($ok) {
        Write-Host "ok      $stem"
    } else {
        Write-Host "FAILED  $stem"
        Write-Host $output
        $failed += $stem
    }
}
Write-Host ""
Remove-Item Env:KOMPOU_TEST_PLATFORM -ErrorAction SilentlyContinue
Write-Host "build-all: $($jobs.Count - $failed.Count) of $($jobs.Count) built"
if ($failed.Count -gt 0) {
    Write-Host "build-all: failed: $($failed -join ', ')"
    exit 1
}

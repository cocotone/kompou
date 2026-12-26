<#
The checks of the ARM64 zip on Arm64 Windows (release-windows.yml and test.yml, job windows-arm64), which the x64 runner that
builds it cannot run:
  - the ARM64 kompou.exe of the zip builds every sample and example (tests/smoke/build-all.ps1), with ICE validation
    when the runner has the Windows SDK's MsiVal2;
  - the scripts in extras\ of the zip parse in Windows PowerShell 5.1 and PowerShell 7 (tools/check-scripts.ps1);
  - the ARM64 demo programs of extras\vcredist: the statically linked one runs, and find-dependency reads them as ARM64
    programs that need the arm64 runtime;
  - the ARM64 package with script custom actions installed and removed, so that the ARM64 CA host runs natively
    (tests/smoke/roundtrip.ps1), and a forged CustomActionData refused (tests/security/tamper.ps1).
It installs on this PC: run it in a throwaway machine (a CI runner, Windows Sandbox) or accept the changes.

  pwsh tests/smoke/arm64-zip.ps1 -Zip <unpacked zip> -SampleBin <dir> [-Out smoke-out] [-LogDir smoke-logs]

-Zip is the folder the zip kompou-<version>-win-arm64.zip was unpacked to; -SampleBin holds the ARM64 sample programs
(sample-service.exe, sample-app.exe, sample-com-server.dll of build/arm64/tests/Release).
#>
param(
    [Parameter(Mandatory)] [string] $Zip,
    [Parameter(Mandatory)] [string] $SampleBin,
    [string] $Out = "smoke-out",
    [string] $LogDir = "smoke-logs"
)
$ErrorActionPreference = "Stop"
$zipDir = (Resolve-Path $Zip).Path
$sampleDir = (Resolve-Path $SampleBin).Path
$outDir = (New-Item -ItemType Directory -Force -Path $Out).FullName
$logs = (New-Item -ItemType Directory -Force -Path $LogDir).FullName
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))

Write-Host "== every sample and example with the ARM64 kompou.exe"
$validate = $false
if (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\*\MsiVal2*.msi" -ErrorAction SilentlyContinue) {
    $validate = $true
} else {
    Write-Host "::warning::MsiVal2 (Windows SDK) not found on this runner: building without ICE validation"
}
./tests/smoke/build-all.ps1 -Kompou "$zipDir/kompou.exe" -Out $outDir -SampleBinDir $sampleDir -Validate:$validate
# A script that ends with "exit 1" does not stop the one that called it, whatever $ErrorActionPreference is.
if ($LASTEXITCODE -ne 0) { throw "build-all.ps1 failed: see the FAILED lines above" }

Write-Host "== the scripts in extras\ (UTF-8 BOM; Windows PowerShell 5.1 and PowerShell 7)"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/check-scripts.ps1 "$zipDir/extras"
if ($LASTEXITCODE -ne 0) { throw "tools/check-scripts.ps1 failed in Windows PowerShell" }
pwsh -NoProfile -File tools/check-scripts.ps1 "$zipDir/extras"
if ($LASTEXITCODE -ne 0) { throw "tools/check-scripts.ps1 failed in PowerShell 7" }

Write-Host "== the VC++ runtime demo programs (ARM64)"
$bin = "$zipDir/extras/vcredist/demo/bin"
$selfTest = & "$bin/vcrt-demo-mt.exe" --self-test | Out-String
Write-Host $selfTest
if ($LASTEXITCODE -ne 0 -or $selfTest -notmatch "runtime: none loaded" -or $selfTest -notmatch "self-test: passed") { throw "vcrt-demo-mt.exe --self-test failed" }
$deps = Join-Path $logs "vcredist-deps.json"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$zipDir/extras/vcredist/scripts/Find-VcRuntimeDependency.ps1" $bin -Json $deps
if ($LASTEXITCODE -ne 0) { throw "find-dependency exited with $LASTEXITCODE" }
$found = Get-Content $deps -Raw | ConvertFrom-Json
$archs = @($found.packages | ForEach-Object { $_.arch }) -join ","
if ($archs -ne "arm64" -or -not ($found.needed -contains "vcruntime140.dll")) { throw "find-dependency: expected the arm64 runtime, got $archs" }

Write-Host "== install / uninstall round trip (ARM64 package, ARM64 CA host)"
./tests/smoke/roundtrip.ps1 -Msi "$outDir/platform-arm64.msi" -LogDir $logs `
  -Paths "$env:LOCALAPPDATA\Programs\Kompou platform test\hello.txt", "$env:LOCALAPPDATA\Programs\Kompou platform test" `
  -LogPatterns "kompou: \[Detect\] first install", "kompou: \[Note\] deferred: "

Write-Host "== tampered CustomActionData (ARM64 CA host)"
./tests/security/tamper.ps1 -Msi "$outDir/platform-arm64.msi" -WorkDir "$logs/tamper-arm64"

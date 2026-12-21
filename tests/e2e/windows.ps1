<#
The third party of the end-to-end test on Windows (.github/workflows/e2e-producer-consumer.yml): installs and removes the .msi files of
one author (tests/e2e/author.py) with msiexec, and writes what happened. No kompou and no Node.js: the checks are
those of tests/smoke/roundtrip-all.ps1 (msiexec, msi.dll, the registry, the file system) of -Content, the checkout of
the tag of the version the author used.

  pwsh tests/e2e/windows.ps1 -Installers <installers-<author>> -Content <checkout of v<version>> -Runner <runner>
                             -Result <result.json> [-LogDir <folder>]

It installs on this PC (elevated): run it on a CI runner or in a throwaway machine.
  sums       the .msi files are those the author listed in msi/SHA256SUMS
  roundtrip  roundtrip-all.ps1 -Level minimum on msi/: each package installed, checked, removed, checked for leftovers
#>
param(
    [Parameter(Mandatory)] [string] $Installers,
    [Parameter(Mandatory)] [string] $Content,
    [Parameter(Mandatory)] [string] $Runner,
    [Parameter(Mandatory)] [string] $Result,
    [string] $LogDir = "e2e-logs"
)
$ErrorActionPreference = "Stop"
$Checks = "minimum"
$Installers = (Resolve-Path $Installers).Path
$Content = (Resolve-Path $Content).Path
$LogDir = (New-Item -ItemType Directory -Force -Path $LogDir).FullName
$meta = Get-Content (Join-Path $Installers "meta.json") -Raw | ConvertFrom-Json
$cells = [ordered]@{}
Write-Host "third party $Runner, author $($meta.author): $($meta.kompou)"

# sums
$msi = Join-Path $Installers "msi"
$problems = @()
$listed = @{}
foreach ($line in Get-Content (Join-Path $msi "SHA256SUMS")) {
    if (-not $line.Trim()) { continue }
    $hash, $name = $line.Trim() -split "\s+", 2
    $name = $name.TrimStart("*")
    $listed[$name] = $true
    $file = Join-Path $msi $name
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { $problems += "$name is missing"; continue }
    $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $hash.ToLower()) { $problems += "$name has SHA-256 $actual, SHA256SUMS says $hash" }
}
foreach ($f in Get-ChildItem $msi -Filter *.msi) { if (-not $listed[$f.Name]) { $problems += "$($f.Name) is not in SHA256SUMS" } }
$cells["sums"] = if ($problems) { "failed: " + ($problems -join "; ") } else { "ok ($($listed.Count) packages)" }
Write-Host "sums: $($cells["sums"])"

# roundtrip
if (-not $problems) {
    $shell = if (Get-Command pwsh -ErrorAction SilentlyContinue) { "pwsh" } else { "powershell" }
    & $shell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Content "tests\smoke\roundtrip-all.ps1") `
        -Level $Checks -Out $msi -LogDir $LogDir
    $cells["roundtrip"] = if ($LASTEXITCODE -eq 0) { "ok" } else { "failed (exit code $LASTEXITCODE; logs in the artifact)" }
} else {
    $cells["roundtrip"] = "not run"
}
Write-Host "roundtrip: $($cells["roundtrip"])"

$ok = -not ($cells.Values | Where-Object { $_ -notmatch "^ok" })
$record = [ordered]@{
    thirdParty = "windows"; runner = $Runner; author = $meta.author; kompou = $meta.kompou; signature = $meta.signature
    os = [Environment]::OSVersion.VersionString; checks = $Checks; cells = $cells; status = $(if ($ok) { "ok" } else { "failed" })
}
$Result = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Result)
New-Item -ItemType Directory -Force (Split-Path -Parent $Result) | Out-Null
$record | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $Result -Encoding utf8
if (-not $ok) { exit 1 }

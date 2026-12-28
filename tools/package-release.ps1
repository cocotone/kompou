# Packages a release from built binaries. Used by .github/workflows/release-windows.yml and
# scripts/build-release.bat, so both produce the same files:
#   <Out>\kompou-<version>-win-<arch>.zip  one per -Arch (x64, x86, arm64): kompou.exe, kompou-gui.exe,
#                                         esbuild.exe, msi.d.ts, signing.schema.json, LICENSE, README.md, docs\,
#                                         examples\, practices\, extras\, licenses\, sbom.spdx.json
#                                         (tools\make-sbom.mjs)
#   <Out>\SHA256SUMS-windows.txt          every zip (LF line ends, for shasum -c and sha256sum -c)
#
#   powershell -File tools\package-release.ps1 [-Version x.y.z] [-Arch x64,x86,arm64] [-BuildDir build] [-Out dist]
#                                              [-SignedDir <dir>]
#
# The binaries of each architecture are taken from <BuildDir>\<arch>\src\Release (the x64-all-hosts,
# x86-all-hosts and arm64-all-hosts presets). With -SignedDir, kompou.exe and kompou-gui.exe are
# taken from <SignedDir>\<arch> instead: signed copies (scripts\workflow-windows.bat), so that the
# build tree keeps the unsigned ones. Paths are relative to the repository root. -Version
# defaults to project(VERSION) in CMakeLists.txt.
# esbuild.exe is the one for the zip's architecture, of the version npm ci installed
# (tools\resolve-esbuild.bat downloads it when npm ci installed another CPU's), which must be the
# version pinned in package.json. The version is read from where esbuild.exe came from, not by
# running it: the ARM64 esbuild.exe does not run on an x64 PC.
# With it in the zip, kompou.exe and kompou-gui.exe compile .ts definitions on machines without Node.js.
# examples\ is copied as it is in the repository (with build-all.bat, which builds every example with
# the zip's kompou.exe), except that each examples\*\tsconfig.json refers to the msi.d.ts at the zip's
# root instead of types\msi.d.ts, so the examples type-check where they land, and without build-all.sh, which is for
# the macOS and Linux packages.
# practices\ is copied as it is: Kompou's own practices (practices\README.md), which kompou.exe and
# kompou-gui.exe find next to themselves.
# extras\ is copied as it is, without tart-e2e, which runs on macOS: tools that run next to the zip's kompou.exe but are not part of it (the
# Windows Sandbox E2E test, extras\sandbox-e2e; the VC++ runtime tools, extras\vcredist), with the
# same tsconfig.json change, and with the demo programs of extras\vcredist (vcrt-demo-md.exe, -mt and
# -omp of the zip's architecture, from <BuildDir>\<arch>\tests\Release) in extras\vcredist\demo\bin.
# extras\README.md says what they are.
# Runs on Windows PowerShell 5.1 and PowerShell 7.
param(
  [string] $Version = "",
  [string[]] $Arch = @("x64"),
  [string] $BuildDir = "build",
  [string] $Out = "dist",
  [string] $SignedDir = ""
)
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $PSScriptRoot)

function Fail([string] $message) { throw "package-release: $message" }

# "-Arch x64,x86" arrives as one string when the script is run with powershell -File.
$Arch = @($Arch | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim().ToLower() } | Where-Object { $_ })
foreach ($a in $Arch) { if ($a -notin @("x64", "x86", "arm64")) { Fail "unknown architecture '$a' (expected x64, x86 or arm64)" } }

if (-not $Version) {
  $cmake = Get-Content CMakeLists.txt -Raw
  if ($cmake -notmatch 'project\(kompou\s+VERSION\s+([0-9.]+)') { Fail "project(VERSION) not found in CMakeLists.txt" }
  $Version = $Matches[1]
}

function BinDir([string] $a) { if ($SignedDir) { Join-Path $SignedDir $a } else { Join-Path $BuildDir "$a\src\Release" } }
# The demo programs of extras\vcredist (tests\fixtures\vcrt-demo), built with the tests.
function DemoDir([string] $a) { Join-Path $BuildDir "$a\tests\Release" }
$vcrtDemos = @("vcrt-demo-md.exe", "vcrt-demo-mt.exe", "vcrt-demo-omp.exe")
foreach ($a in $Arch) {
  foreach ($f in "kompou.exe", "kompou-gui.exe") {
    $p = Join-Path (BinDir $a) $f
    if (-not (Test-Path $p -PathType Leaf)) {
      if ($SignedDir) { Fail "$p not found; sign it first (scripts\workflow-windows.bat)" }
      Fail "$p not found; build it first (the $a-all-hosts preset)"
    }
  }
  foreach ($f in $vcrtDemos) {
    $p = Join-Path (DemoDir $a) $f
    if (-not (Test-Path $p -PathType Leaf)) { Fail "$p not found; build it first (the $a-all-hosts preset builds it with the tests)" }
  }
}

$pinned = (Get-Content package.json -Raw | ConvertFrom-Json).devDependencies.esbuild

# The version of an esbuild.exe that resolve-esbuild.bat returned: node_modules\@esbuild\<pkg>\esbuild.exe
# has its package.json next to it; build\esbuild\<version>\<pkg>\esbuild.exe has the version in its path.
function EsbuildVersion([string] $exe) {
  $dir = Split-Path -Parent $exe
  $pkgJson = Join-Path $dir "package.json"
  if (Test-Path $pkgJson -PathType Leaf) { return (Get-Content $pkgJson -Raw | ConvertFrom-Json).version }
  return Split-Path -Leaf (Split-Path -Parent $dir)
}
$esbuildLicense = "node_modules\esbuild\LICENSE.md"

New-Item -ItemType Directory -Force $Out | Out-Null
# SHA256SUMS.txt is the name of 1.3.0 and earlier, which an earlier run may have left here.
$old = @((Join-Path $Out "SHA256SUMS-windows.txt"), (Join-Path $Out "SHA256SUMS.txt"))
# Every architecture's zip, including ones this run does not make, so SHA256SUMS-windows.txt never lists a
# zip from an earlier run.
$old += Get-ChildItem $Out -Filter "kompou-$Version-win-*" | ForEach-Object { $_.FullName }
foreach ($p in $old) { if (Test-Path $p) { Remove-Item -Recurse -Force $p } }

$zipNames = @()
foreach ($a in $Arch) {
  # esbuild: the one for this architecture, of the version npm ci installed, checked against package.json.
  $esbuild = (& cmd /c "tools\resolve-esbuild.bat $a")
  if ($LASTEXITCODE -ne 0 -or -not $esbuild) { Fail "esbuild.exe for $a not found; run npm ci first" }
  $esbuild = "$esbuild".Trim()
  $actual = EsbuildVersion $esbuild
  if ($actual -ne $pinned) { Fail "esbuild.exe for $a is $actual but package.json pins $pinned; run npm ci" }

  $zipName = "kompou-$Version-win-$a.zip"
  $stage = Join-Path $Out "kompou-$Version-win-$a"

  New-Item -ItemType Directory -Force (Join-Path $stage "licenses") | Out-Null
  Copy-Item (Join-Path (BinDir $a) "kompou.exe"), (Join-Path (BinDir $a) "kompou-gui.exe") $stage
  Copy-Item types\msi.d.ts, types\signing.schema.json, LICENSE, README.md $stage
  Copy-Item $esbuild (Join-Path $stage "esbuild.exe")
  Copy-Item -Recurse docs (Join-Path $stage "docs")
  Copy-Item -Recurse examples (Join-Path $stage "examples")
  Remove-Item (Join-Path $stage "examples\build-all.sh")
  Copy-Item -Recurse practices (Join-Path $stage "practices")
  Copy-Item -Recurse extras (Join-Path $stage "extras")
  Remove-Item -Recurse (Join-Path $stage "extras\tart-e2e")
  $demoBin = Join-Path $stage "extras\vcredist\demo\bin"
  New-Item -ItemType Directory -Force $demoBin | Out-Null
  foreach ($f in $vcrtDemos) { Copy-Item (Join-Path (DemoDir $a) $f) $demoBin }
  @(Get-ChildItem (Join-Path $stage "examples") -Recurse -File -Filter tsconfig.json) +
  @(Get-ChildItem (Join-Path $stage "extras") -Recurse -File -Filter tsconfig.json) | ForEach-Object {
    $text = [System.IO.File]::ReadAllText($_.FullName)
    if ($text -notmatch '\.\./\.\./types/msi\.d\.ts') { Fail "$($_.FullName) does not include ../../types/msi.d.ts" }
    [System.IO.File]::WriteAllText($_.FullName, $text.Replace("../../types/msi.d.ts", "../../msi.d.ts"))
  }
  Copy-Item cahost\LICENSE (Join-Path $stage "licenses\kompou-cahost.txt")
  Copy-Item third_party\licenses\* (Join-Path $stage "licenses")
  # The Unicode data of src/dmg and src/pkg is built in only with the macOS targets, miniz with those or the Linux ones, XZ Embedded and zstd with the Linux ones
  # (KOMPOU_MACOS_TARGETS, KOMPOU_LINUX_TARGETS, CMakeLists.txt): their license texts and SBOM entries go with them. The build tree's cache says how the binaries were configured.
  $cache = Join-Path $BuildDir "$a\CMakeCache.txt"
  if (-not (Test-Path $cache)) { Fail "$cache not found" }
  $targets = @{}
  foreach ($name in "KOMPOU_MACOS_TARGETS", "KOMPOU_LINUX_TARGETS") {
    $option = Select-String -Path $cache -Pattern "^${name}:BOOL=(ON|OFF)$"
    if (-not $option) { Fail "$cache does not say whether $name is ON or OFF: configure the build tree again" }
    $targets[$name] = $option.Matches[0].Groups[1].Value
  }
  if ($targets.KOMPOU_MACOS_TARGETS -eq "OFF") { Remove-Item (Join-Path $stage "licenses\Unicode.txt") }
  if ($targets.KOMPOU_LINUX_TARGETS -eq "OFF") { Remove-Item (Join-Path $stage "licenses\xz-embedded.txt"), (Join-Path $stage "licenses\zstd.txt") }
  if ($targets.Values -notcontains "ON") { Remove-Item (Join-Path $stage "licenses\miniz.txt") }
  Copy-Item $esbuildLicense (Join-Path $stage "licenses\esbuild.txt")
  # The SBOM (SPDX 2.3): what the binaries contain, with versions, licenses and checksums.
  & node tools\make-sbom.mjs --version $Version --arch $a --stage $stage `
    --choc-dir (Join-Path $BuildDir "$a\_deps\choc_src-src") --macos-targets $targets.KOMPOU_MACOS_TARGETS `
    --linux-targets $targets.KOMPOU_LINUX_TARGETS `
    -o (Join-Path $stage "sbom.spdx.json")
  if ($LASTEXITCODE -ne 0) { Fail "make-sbom failed for $a" }

  # Entries are written with "/" separators (Compress-Archive in Windows PowerShell 5.1 writes "\").
  Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
  $root = (Resolve-Path $stage).Path.TrimEnd('\') + '\'
  $stream = [System.IO.File]::Open((Join-Path (Resolve-Path $Out).Path $zipName), [System.IO.FileMode]::CreateNew)
  $zip = New-Object System.IO.Compression.ZipArchive($stream, [System.IO.Compression.ZipArchiveMode]::Create)
  try {
    Get-ChildItem $stage -Recurse -File | Sort-Object FullName | ForEach-Object {
      $entry = $_.FullName.Substring($root.Length).Replace('\', '/')
      [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $entry,
        [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
  } finally {
    $zip.Dispose()
    $stream.Dispose()
  }
  Write-Host "package-release: $Out\$zipName (esbuild $actual)"
  $zipNames += $zipName
}

# Checksums. Set-Content would end the lines in CR LF: shasum -c on macOS takes the CR as part of the
# file name and finds no zip.
Push-Location $Out
try {
  $lines = $zipNames | ForEach-Object { "$((Get-FileHash $_ -Algorithm SHA256).Hash.ToLower())  $_" }
  # The full path: .NET does not follow Push-Location.
  [System.IO.File]::WriteAllText((Join-Path (Get-Location).ProviderPath "SHA256SUMS-windows.txt"),
    ($lines -join "`n") + "`n", [System.Text.Encoding]::ASCII)
  Get-Content SHA256SUMS-windows.txt
} finally {
  Pop-Location
}

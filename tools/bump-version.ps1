# Changes the Kompou version: project(VERSION) in CMakeLists.txt, the one place it is set.
# Everything else (KOMPOU_VERSION in the code, the CA host's version resource, the release zip names,
# the version the release workflows check) is derived from it.
#
#   powershell -File tools\bump-version.ps1                         show the current version
#   powershell -File tools\bump-version.ps1 major|minor|patch|x.y.z [--dry-run]
# scripts/bump-version.sh does the same on macOS and Linux, without PowerShell: keep the two in step.
#
# major, minor and patch raise that part and reset the parts after it (0.1.3 minor -> 0.2.0).
# x.y.z sets the version directly. The new version must be higher than the current one, each part
# at most 65535 (a part of a Windows FILEVERSION), and the tag v<version> must not exist locally.
# --dry-run prints the change without writing it. Nothing is committed or tagged: the tag
# v<version> is made when the release workflows publish the release.
# Runs on Windows PowerShell 5.1 and PowerShell 7.
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $PSScriptRoot)

function Fail([string] $message) { [Console]::Error.WriteLine("bump-version: $message"); exit 1 }

$bump = ""
$dryRun = $false
foreach ($a in $args) {
  if ($a -in @("--dry-run", "-DryRun", "/dry-run")) { $dryRun = $true }
  elseif ($a -in @("-h", "--help", "/?")) {
    Write-Output "usage: bump-version [major|minor|patch|x.y.z] [--dry-run]"
    exit 0
  }
  elseif (-not $bump) { $bump = $a }
  else { Fail "unexpected argument '$a' (usage: bump-version [major|minor|patch|x.y.z] [--dry-run])" }
}

$path = Join-Path (Get-Location) "CMakeLists.txt"
$text = [IO.File]::ReadAllText($path)
$pattern = '(project\(kompou\s+VERSION\s+)([0-9]+)\.([0-9]+)\.([0-9]+)'
$m = [regex]::Match($text, $pattern)
if (-not $m.Success) { Fail "project(kompou VERSION x.y.z) not found in CMakeLists.txt" }
$cur = @([int]$m.Groups[2].Value, [int]$m.Groups[3].Value, [int]$m.Groups[4].Value)
$curText = $cur -join "."

if (-not $bump) { Write-Output $curText; exit 0 }

switch -regex ($bump.ToLower()) {
  '^major$' { $new = @(($cur[0] + 1), 0, 0); break }
  '^minor$' { $new = @($cur[0], ($cur[1] + 1), 0); break }
  '^patch$' { $new = @($cur[0], $cur[1], ($cur[2] + 1)); break }
  '^v?[0-9]+\.[0-9]+\.[0-9]+$' { $new = @($bump.TrimStart('v', 'V').Split('.') | ForEach-Object { [int]$_ }); break }
  default { Fail "'$bump' is not major, minor, patch or a version x.y.z" }
}
foreach ($p in $new) { if ($p -gt 65535) { Fail "each part of the version must be at most 65535" } }
$newText = $new -join "."

$higher = $false
for ($i = 0; $i -lt 3; $i++) {
  if ($new[$i] -ne $cur[$i]) { $higher = $new[$i] -gt $cur[$i]; break }
}
if (-not $higher) { Fail "$newText is not higher than the current version $curText" }

if (Get-Command git -ErrorAction SilentlyContinue) {
  if (git tag -l "v$newText") { Fail "tag v$newText already exists" }
}

if ($dryRun) {
  Write-Output "bump-version: $curText -> $newText (dry run, CMakeLists.txt not changed)"
  exit 0
}

# Only the version digits change; line endings and the rest of the file stay as they are.
$g = $m.Groups[2]
$end = $m.Groups[4].Index + $m.Groups[4].Length
$text = $text.Substring(0, $g.Index) + $newText + $text.Substring($end)
[IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding($false)))

Write-Output "bump-version: $curText -> $newText (CMakeLists.txt)"
Write-Output "Next: rebuild (cmake picks up the new version on its next configure), commit, and start the"
Write-Output "release workflow with version $newText."

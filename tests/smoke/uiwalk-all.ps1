<#
Clicks through the installer dialogs of the UI showcase packages (full UI, msiexec /i) and keeps a screenshot of
every page (tests/smoke/uiwalk.ps1), as the test workflow's ui-walk job does (.github/workflows/test.yml, level full).
The packages are installed and removed on this PC, per machine too: run it elevated, in a throwaway machine (a CI
runner, Windows Sandbox) or accept the changes.

  pwsh tests/smoke/uiwalk-all.ps1 [-Out build/x64/tests/out] [-Shots ui-shots]

-Out holds the ui-*.msi of the x64 tests (ctest ui-showcase.*). Then tests/tools/compare-preview.py compares the
previews with the real dialogs (the workflow does it next). Saved as UTF-8 with a BOM (the Japanese texts).
#>
param(
    [string] $Out = "build/x64/tests/out",
    [string] $Shots = "ui-shots"
)
$ErrorActionPreference = "Stop"
$out = (Resolve-Path $Out).Path
$shots = (New-Item -ItemType Directory -Force -Path $Shots).FullName
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))

function Walk([string] $name, [string[]] $steps, [string[]] $arguments = @(), [int] $exit = 0) {
  $msi = Join-Path $out "ui-$name.msi"
  if (-not $arguments) { $arguments = @("/i", "`"$msi`"") }
  ./tests/smoke/uiwalk.ps1 -Arguments $arguments -OutDir "$shots/$name" -Log "$name.log" -Steps $steps -ExpectExitCode $exit
}
function Assert-Path([string] $path, [bool] $exists = $true) {
  if ((Test-Path $path) -ne $exists) { throw "expected '$path' to $(if ($exists) { 'exist' } else { 'be gone' })" }
}
$pf = $env:ProgramFiles
$accept = "I agree to these license terms"

# simple: license + Install on one page
Walk "simple" @("wait:$accept", "shot:01-welcome-eula", "click:$accept", "click:Install",
                 "wait:Finish", "shot:02-finish", "click:View the README", "click:Finish")
Assert-Path "$pf\Kompou Showcase Simple\README.txt"

# folder: destination folder and the Browse dialog
Walk "folder" @("wait:Next", "shot:01-welcome", "click:Next", "shot:02-license", "click:$accept", "click:Next",
                     "shot:03-folder", "click:Change...", "shot:04-browse", "click:OK", "click:Next",
                     "shot:05-verify", "click:Install", "wait:Finish", "shot:06-finish", "click:Finish")
Assert-Path "$pf\Kompou Showcase Folder\README.txt"

# setupType: setup type -> custom -> disk usage, then maintenance: repair, and remove through the dialogs
Walk "setup-type" @("wait:Next", "shot:01-welcome", "click:Next", "click:$accept", "click:Next", "shot:02-setup-type",
               "click:Custom", "shot:03-customize", "click:Disk Usage", "shot:04-disk-cost", "click:OK",
               "click:Next", "shot:05-verify", "click:Install", "wait:Finish", "click:View the README",
               "click:Finish")
Assert-Path "$pf\Kompou Showcase SetupType\README.txt"
Walk "setup-type-repair" @("wait:Next", "click:Next", "click:Repair", "shot:01-verify-repair", "click:Repair",
                      "wait:Finish", "shot:02-finish", "click:Finish") -arguments @("/i", "`"$out\ui-setup-type.msi`"")
Assert-Path "$pf\Kompou Showcase SetupType\README.txt"
Walk "setup-type-remove" @("wait:Next", "shot:01-maintenance-welcome", "click:Next", "shot:02-maintenance-type",
                      "click:Remove", "shot:03-verify-remove", "click:Remove", "wait:Finish", "shot:04-finish",
                      "click:Finish") -arguments @("/i", "`"$out\ui-setup-type.msi`"")
Assert-Path "$pf\Kompou Showcase SetupType\README.txt" $false

# scope: choose "everyone" -> installs per-machine into Program Files
Walk "scope" @("wait:Next", "shot:01-welcome", "click:Next", "click:$accept", "click:Next", "shot:02-scope",
                  "click:Everyone who uses this computer", "shot:03-scope-machine", "click:Next",
                  "shot:04-folder", "click:Next", "shot:05-customize", "click:Next", "shot:06-verify",
                  "click:Install", "wait:Finish", "click:View the README", "click:Finish")
Assert-Path "$pf\Kompou Showcase Scope\README.txt"

# pages (ui.pages): edition page after the license, connection page before the ready page;
# Typical skips the feature tree. The choices end up in the registry.
Walk "pages" @("wait:Next", "click:Next", "click:$accept", "click:Next", "shot:01-edition",
               "click:Team: shared settings for a group", "click:Next", "click:Typical", "shot:02-connection",
               "click:Next", "shot:03-verify", "click:Install", "wait:Finish", "click:Finish")
$settings = Get-ItemProperty "HKLM:\Software\Kompou examples\UI Showcase (pages)"
if ($settings.Edition -ne "team" -or $settings.Region -ne "eu" -or $settings.Server -ne "data.example.com" -or
    $settings.UseTls -ne "1") { throw "unexpected settings: $($settings | Out-String)" }

# features: cancel -> "are you sure" -> interrupted page (exit code 1602)
Walk "features" @("wait:Next", "shot:01-welcome", "click:Next", "click:$accept", "click:Next",
                      "shot:02-customize", "click:Cancel", "shot:03-cancel", "click:Yes", "wait:Finish",
                      "shot:04-user-exit", "click:Finish") -exit 1602

# Japanese texts (code page 932)
Walk "japanese" @("wait:次へ", "shot:01-welcome", "click:次へ", "shot:02-license",
                  "click:これらの使用許諾条件に同意する", "click:次へ", "shot:03-setup-type", "click:標準",
                  "shot:04-verify", "click:インストール", "wait:完了", "shot:05-finish", "click:README を表示する",
                  "click:完了")

# Branded bitmaps, font and texts (screenshots only)
Walk "branded" @("wait:Next", "shot:01-welcome", "click:Next", "shot:02-license", "click:Cancel", "click:Yes",
                 "wait:Finish", "shot:03-user-exit", "click:Finish") -exit 1602

# Clean up the remaining packages.
foreach ($n in "simple", "folder", "scope", "japanese", "pages") {
  $p = Start-Process msiexec.exe -ArgumentList "/x", "`"$out\ui-$n.msi`"", "/qn" -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "uninstalling $n failed: $($p.ExitCode)" }
}
Assert-Path "$pf\Kompou Showcase Scope" $false
Write-Host "uiwalk-all: passed"

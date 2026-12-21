# Checks the PowerShell scripts (.ps1, .psm1) under a folder: each starts with a UTF-8 BOM (Windows
# PowerShell 5.1 reads a file without one in the ANSI code page, which breaks non-ASCII text) and
# parses without errors in the PowerShell that runs this. release-windows.yml runs it on extras\ of the zip
# with Windows PowerShell 5.1 and PowerShell 7.
#
#   powershell -File tools\check-scripts.ps1 <folder>
#   pwsh -File tools\check-scripts.ps1 <folder>
#
# Exit code 1 when a file fails or the folder has no scripts. Saved as UTF-8 with a BOM.
param([Parameter(Mandatory = $true)] [string] $Folder)
$ErrorActionPreference = "Stop"
$files = @(Get-ChildItem -LiteralPath $Folder -Recurse -File | Where-Object { $_.Extension -in ".ps1", ".psm1" })
if ($files.Count -eq 0) { Write-Host "check-scripts: no .ps1 or .psm1 under $Folder"; exit 1 }
$bad = 0
foreach ($f in $files) {
    $b = [IO.File]::ReadAllBytes($f.FullName)
    if ($b.Length -lt 3 -or $b[0] -ne 0xEF -or $b[1] -ne 0xBB -or $b[2] -ne 0xBF) {
        Write-Host "check-scripts: $($f.FullName): no UTF-8 BOM"; $bad++
    }
    $tokens = $null; $errors = $null
    [void] [System.Management.Automation.Language.Parser]::ParseFile($f.FullName, [ref] $tokens, [ref] $errors)
    foreach ($e in @($errors)) { Write-Host "check-scripts: $($f.FullName):$($e.Extent.StartLineNumber): $($e.Message)"; $bad++ }
}
Write-Host "check-scripts: $($files.Count) script(s) under $Folder, PowerShell $($PSVersionTable.PSVersion), $bad problem(s)"
if ($bad) { exit 1 }

<#
.SYNOPSIS
Gets vc_redist.<arch>.exe, the Visual C++ v14 Redistributable, into the cache of the extras.

.DESCRIPTION
The cache is %LOCALAPPDATA%\kompou-e2e\cache\vcredist\<arch>. A cached file is used while it is
younger than -MaxAgeDays (30); then it asks whether to get the newest one again. Otherwise it shows
Microsoft's link (knowledge\vcredist.json) and the destination and asks before downloading; when
the download is declined or fails, it offers the copy of Visual Studio on this PC. Every file must
have a valid Microsoft signature (Authenticode).

Kompou does not ship vc_redist: you decide to redistribute it, and get it from Microsoft.

Prints the path; exit code 0 = got it, 2 = not (offline or declined: the message says where to put
it by hand). Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File Get-VcRedist.ps1 -Arch x64
#>
param(
    [ValidateSet("x64", "x86", "arm64")] [string] $Arch = "x64",
    # Answer every question with yes (download without asking).
    [switch] $Yes,
    [int] $MaxAgeDays = 30,
    # Do not offer the copy of Visual Studio.
    [switch] $NoVisualStudio
)
$ErrorActionPreference = "Stop"
Import-Module (Join-Path $PSScriptRoot "..\..\lib\Console.psm1") -Force
Import-Module (Join-Path $PSScriptRoot "VcRuntime.psm1") -Force
$r = Get-VcRedistFile $Arch -Yes:$Yes -MaxAgeDays $MaxAgeDays -NoVisualStudio:$NoVisualStudio
if (-not $r) { exit 2 }
Write-Output $r.path
Write-E2ELine "  $($r.version), $($r.source)" "DarkGray"
exit 0

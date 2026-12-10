# Console output of the extras: numbered steps, colors, English and Japanese texts, questions.
# Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM (Windows PowerShell 5.1
# reads a file without one as ANSI, which garbles the Japanese texts).

$script:Japanese = ($PSUICulture -like "ja*") -and -not $env:KOMPOU_E2E_ENGLISH
$script:Texts = @{}

# Registers texts: Add-E2ETexts @{ id = @("English {0}", "日本語 {0}") }
function Add-E2ETexts([hashtable] $texts) {
    foreach ($k in $texts.Keys) { $script:Texts[$k] = $texts[$k] }
}

# The text for an id in the user's language, with {0}, {1}... filled in.
function Get-E2EText([string] $id) {
    $pair = $script:Texts[$id]
    if (-not $pair) { return $id }
    $format = if ($script:Japanese -and $pair.Count -gt 1 -and $pair[1]) { $pair[1] } else { $pair[0] }
    if ($args.Count -gt 0) { return [string]::Format($format, [object[]] $args) }
    return $format
}

function Test-E2EJapanese { return $script:Japanese }

# "[2/6] Building examples\hello ....." without a line break; Complete-E2EStep ends the line.
function Write-E2EStep([int] $number, [int] $of, [string] $text) {
    Write-E2ELabel "[$number/$of] $text " 36
}

# A text filled with dots to a column, without a line break; Complete-E2EStep ends the line.
function Write-E2ELabel([string] $text, [int] $width) {
    # Japanese characters take two columns.
    $columns = 0
    foreach ($c in $text.ToCharArray()) { $columns += $(if ([int] $c -gt 0x2E80) { 2 } else { 1 }) }
    if ($columns -lt $width) { $text += "." * ($width - $columns) }
    Write-Host "$text " -NoNewline
}

function Complete-E2EStep([string] $result = "ok", [string] $detail = "") {
    $color = switch ($result) { "ok" { "Green" } "failed" { "Red" } "warning" { "Yellow" } default { "Gray" } }
    if ($detail) { Write-Host $result -ForegroundColor $color -NoNewline; Write-Host " ($detail)" }
    else { Write-Host $result -ForegroundColor $color }
}

function Write-E2ELine([string] $text, [string] $color = "") {
    if ($color) { Write-Host $text -ForegroundColor $color } else { Write-Host $text }
}

# A problem the user has to fix: what is missing, how to fix it, and another way to check without it.
function Write-E2EProblem([string] $what, [string] $fix, [string] $alternative = "") {
    Write-Host ""
    Write-Host $what -ForegroundColor Red
    if ($fix) { Write-Host "  $(Get-E2EText 'problem.fix') $fix" }
    if ($alternative) { Write-Host "  $(Get-E2EText 'problem.alternative') $alternative" }
}

# Asks a yes/no question; the default answers an empty line. -NoPrompt answers with the default.
function Read-E2EYesNo([string] $question, [bool] $default = $true, [switch] $NoPrompt) {
    if ($NoPrompt) { return $default }
    $hint = if ($default) { "[Y/n]" } else { "[y/N]" }
    $answer = Read-Host "$question $hint"
    if (-not $answer) { return $default }
    return $answer -match '^(y|yes|はい)$'
}

Add-E2ETexts @{
    "problem.fix"         = @("Fix:", "直し方:")
    "problem.alternative" = @("Or:", "別の方法:")
}

Export-ModuleMember -Function Add-E2ETexts, Get-E2EText, Test-E2EJapanese, Write-E2EStep, Write-E2ELabel, Complete-E2EStep,
    Write-E2ELine, Write-E2EProblem, Read-E2EYesNo

<#
.SYNOPSIS
Shows which Visual C++ runtime your programs need, and how to deliver it with your product.

.DESCRIPTION
Reads the programs and DLLs you give it (files, folders searched recursively, or a .msi, whose files
`kompou import` takes out) and reports:

  - the VC++ runtime DLLs each file loads (also delay-loaded ones), and its architecture and linker
    version
  - the redistributable package each architecture needs (vc_redist.x64.exe ...), with the minimum
    version estimated from the newest linker version
  - runtime DLLs already in the folder (app-local DLLs), and needed ones missing there
  - debug DLLs, which may not be redistributed (an error)
  - the recommended ways to deliver the runtime (knowledge\vcredist.json, "recommendations")

Exit code: 0 = done, 1 = a file needs debug DLLs, 2 = the input could not be read.
Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File Find-VcRuntimeDependency.ps1 C:\src\app\build\Release -Scope perMachine
#>
param(
    [Parameter(Position = 0, ValueFromRemainingArguments = $true)] [string[]] $Path,
    # The kind of product: perMachine, perUser, or auto (the .msi's scope; unknown for files).
    [ValidateSet("auto", "perMachine", "perUser")] [string] $Scope = "auto",
    # Also write the result as JSON (format kompou-vcrt-deps/1) to this file.
    [string] $Json,
    # For a .msi: kompou.exe (default: the one of the release zip or of a build of the repository).
    [string] $Kompou
)
$ErrorActionPreference = "Stop"
$ExtrasDir = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$RootDir = Split-Path -Parent $ExtrasDir
Import-Module (Join-Path $ExtrasDir "lib\Console.psm1") -Force
Import-Module (Join-Path $PSScriptRoot "VcRuntime.psm1") -Force

Add-E2ETexts @{
    "title"        = @("Kompou: Visual C++ runtime dependencies", "Kompou: Visual C++ ランタイムの依存")
    "usage"        = @("Drop programs, DLLs, a folder or a .msi on find-dependency.bat, or give their paths.", "find-dependency.bat にプログラム・DLL・フォルダー・.msi をドロップするか、パスを指定してください。")
    "notfound"     = @("{0} not found.", "{0} が見つかりません。")
    "msi.alone"    = @("Give a .msi alone, not with other files.", ".msi は他のファイルと一緒にせず、単独で指定してください。")
    "kompou.what"   = @("kompou.exe is needed to read a .msi and was not found.", ".msi を読むには kompou.exe が必要ですが、見つかりません。")
    "kompou.fix"    = @("Run this from the extracted release zip, or give -Kompou <path to kompou.exe>.", "展開した配布 zip の中から実行するか、-Kompou <kompou.exe のパス> を指定してください。")
    "import.what"  = @("The files could not be taken out of {0}:", "{0} からファイルを取り出せませんでした:")
    "import.fix"   = @("Give the folder of the files you package instead.", "代わりに、パッケージに入れるファイルのフォルダーを指定してください。")
    "nofiles"      = @("No programs or DLLs (.exe, .dll) in {0}.", "{0} にプログラムや DLL（.exe、.dll）がありません。")
    "files"        = @("{0} program(s) and DLL(s)", "プログラムと DLL {0} 個")
    "scope"        = @("Product", "製品")
    "scope.perMachine" = @("per-machine (from the .msi)", "per-machine（.msi から）")
    "scope.perUser"    = @("per-user (from the .msi)", "per-user（.msi から）")
    "col.file"     = @("File", "ファイル")
    "col.arch"     = @("Arch", "種類")
    "col.linker"   = @("Linker", "リンカー")
    "col.needs"    = @("VC++ runtime DLLs", "VC++ ランタイムの DLL")
    "runtimefile"  = @("(a VC++ runtime DLL, app-local)", "（VC++ ランタイムの DLL。アプリローカル）")
    "delay"        = @("delay-loaded", "遅延読み込み")
    "needs"        = @("Needs", "必要なもの")
    "package"      = @("{0} ({1}), {2} or later*", "{0}（{1}）、{2} 以降*")
    "package.bundled" = @("- not needed while the DLLs are in the folder", "- DLL がフォルダーにある間は不要")
    "package.unsupported" = @("{0}: no VC++ v14 redistributable for this architecture", "{0}: このアーキテクチャの VC++ v14 再頒布パッケージはありません")
    "estimate"     = @("* estimated from the newest linker version; a library linked into a file may need a newer runtime.", "* 最も新しいリンカーの版からの推定。リンクしたライブラリがより新しいランタイムを要することがあります。")
    "libraries"    = @("Libraries", "ライブラリ")
    "bundled"      = @("In the folder", "フォルダー内")
    "bundled.note" = @("{0} (app-local DLLs)", "{0}（アプリローカルの DLL）")
    "missing"      = @("Missing", "不足")
    "missing.note" = @("{0}: needed but not in the folder", "{0}: 必要だがフォルダーにない")
    "windows"      = @("Windows", "Windows")
    "windows.note" = @("{0}: part of Windows 10 and later", "{0}: Windows 10 以降に含まれる")
    "nothing"      = @("No VC++ runtime DLL is needed.", "VC++ ランタイムの DLL は要りません。")
    "debug"        = @("ERROR: {0} needs debug DLLs, which may not be redistributed: {1}", "エラー: {0} は再頒布できないデバッグ版の DLL に依存しています: {1}")
    "recommended"  = @("Recommended", "推奨")
    "next"         = @("Next: make-template.bat writes the definition and the files for one of these ways.", "次に: make-template.bat で、これらの方式の定義とファイルを作れます。")
    "json"         = @("Written: {0}", "書き出し: {0}")
    "knowledge"    = @("Knowledge: knowledge\vcredist.json, checked on {0}", "知識: knowledge\vcredist.json（{0} 確認）")
}

Write-E2ELine (Get-E2EText "title") "Cyan"
if (-not $Path -or $Path.Count -eq 0) { Write-E2ELine (Get-E2EText "usage"); exit 2 }
$Path = @($Path | ForEach-Object { Repair-VcPath $_ })
# A quote inside: "C:\my app\" and more arguments after it became one. Test-Path of Windows PowerShell 5.1 throws at it.
foreach ($p in $Path) { if ($p.Contains('"') -or -not (Test-Path -LiteralPath $p)) { Write-E2EProblem (Get-E2EText "notfound" $p) ""; exit 2 } }

$k = Get-VcKnowledge
$msiPaths = @($Path | Where-Object { $_ -match '\.msi$' })
$work = $null
$files = @()
$root = $null
$detectedScope = "unknown"
try {
    if ($msiPaths.Count -gt 0) {
        if ($Path.Count -gt 1) { Write-E2EProblem (Get-E2EText "msi.alone") ""; exit 2 }
        if (-not $Kompou) {
            $arch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "x64" }
            foreach ($c in @((Join-Path $RootDir "kompou.exe"), (Join-Path $RootDir "build\$arch\src\Release\kompou.exe"))) {
                if (Test-Path -LiteralPath $c -PathType Leaf) { $Kompou = $c; break }
            }
            if (-not $Kompou) { $cmd = Get-Command kompou.exe -ErrorAction SilentlyContinue; if ($cmd) { $Kompou = $cmd.Source } }
        }
        if (-not $Kompou -or -not (Test-Path -LiteralPath $Kompou -PathType Leaf)) { Write-E2EProblem (Get-E2EText "kompou.what") (Get-E2EText "kompou.fix"); exit 2 }
        $msi = (Resolve-Path -LiteralPath $Path[0]).Path
        $work = Join-Path ([IO.Path]::GetTempPath()) ("kompou-vcrt-" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
        New-Item -ItemType Directory -Force -Path $work | Out-Null
        $ErrorActionPreference = "Continue"
        $output = & $Kompou import $msi -o (Join-Path $work "installer.ts") 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = "Stop"
        if ($code -ne 0) { Write-E2EProblem (Get-E2EText "import.what" $msi) (Get-E2EText "import.fix"); Write-E2ELine $output.Trim() "Red"; exit 2 }
        try {
            $s = (Get-VcInspect $Kompou $msi).scope.effective
            if ($s -eq "machine") { $detectedScope = "perMachine" } elseif ($s -eq "user") { $detectedScope = "perUser" }
        } catch { }
        $root = Join-Path $work "files"
        if (Test-Path -LiteralPath $root) { $files = @(Get-VcPeFiles $root) }
        $label = $msi
    } else {
        foreach ($p in $Path) { $files += @(Get-VcPeFiles (Resolve-Path -LiteralPath $p).Path) }
        $first = (Resolve-Path -LiteralPath $Path[0]).Path
        $root = if ($Path.Count -eq 1 -and (Test-Path -LiteralPath $first -PathType Container)) { $first } else { Split-Path -Parent $first }
        $label = ($Path | ForEach-Object { (Resolve-Path -LiteralPath $_).Path }) -join ", "
    }
    if ($files.Count -eq 0) { Write-E2EProblem (Get-E2EText "nofiles" $label) ""; exit 2 }
    $effectiveScope = if ($Scope -ne "auto") { $Scope } else { $detectedScope }
    $r = Get-VcRuntimeDependency $files $root $effectiveScope $label
} finally {
    if ($work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
}

# --- the report
Write-E2ELine "  $label" "DarkGray"
Write-E2ELine "  $(Get-E2EText 'files' @($r.files).Count)$(if ($detectedScope -ne 'unknown' -and $Scope -eq 'auto') { ', ' + (Get-E2EText 'scope') + ': ' + (Get-E2EText "scope.$detectedScope") })"
Write-Host ""
$w = [Math]::Max(20, (@($r.files | ForEach-Object { $_.path.Length }) | Measure-Object -Maximum).Maximum + 2)
Write-E2ELine ("  " + (Get-E2EText "col.file").PadRight($w) + (Get-E2EText "col.arch").PadRight(7) + (Get-E2EText "col.linker").PadRight(8) + (Get-E2EText "col.needs")) "DarkGray"
foreach ($f in $r.files) {
    $needs = if ($f.runtimeFile) { Get-E2EText "runtimefile" }
             elseif ($f.needs.Count -or $f.debug.Count) { (@($f.needs | ForEach-Object { if ($f.delayLoaded -contains $_) { "$_ ($(Get-E2EText 'delay'))" } else { $_ } }) + @($f.debug)) -join ", " }
             else { "-" }
    $color = if ($f.debug.Count) { "Red" } else { "" }
    Write-E2ELine ("  " + $f.path.PadRight($w) + $f.arch.PadRight(7) + $f.linker.PadRight(8) + $needs) $color
}
Write-Host ""
$head = { param($id) "  " + (Get-E2EText $id).PadRight(14) }
foreach ($f in @($r.files | Where-Object { $_.debug.Count })) { Write-E2ELine "  $(Get-E2EText 'debug' $f.path ($f.debug -join ', '))" "Red" }
if ($r.needed.Count -eq 0 -and $r.debug.Count -eq 0) { Write-E2ELine "  $(Get-E2EText 'nothing')" "Green" }
$first = $true
foreach ($p in $r.packages) {
    $text = if ($p.supported) { Get-E2EText "package" "$($k.name), $($p.arch)" $p.file $p.minVersion } else { Get-E2EText "package.unsupported" $p.arch }
    if ($r.recommendation.when -eq "appLocal") { $text += " " + (Get-E2EText "package.bundled") }
    Write-E2ELine ("$(if ($first) { & $head 'needs' } else { ' ' * 16 })$text")
    $first = $false
}
if ($r.libraries.Count) { Write-E2ELine ((& $head "libraries") + ($r.libraries -join ", ")) }
if ($r.bundled.Count) { Write-E2ELine ((& $head "bundled") + (Get-E2EText "bundled.note" ($r.bundled -join ", "))) }
if ($r.missingLocally.Count) { Write-E2ELine ((& $head "missing") + (Get-E2EText "missing.note" ($r.missingLocally -join ", "))) "Yellow" }
if ($r.os.Count) {
    $os = @($r.os | Where-Object { $_ -notlike "api-ms-win-crt-*" })
    if (@($r.os | Where-Object { $_ -like "api-ms-win-crt-*" }).Count) { $os += "api-ms-win-crt-*.dll" }
    Write-E2ELine ((& $head "windows") + (Get-E2EText "windows.note" ($os -join ", "))) "DarkGray"
}
if ($r.packages.Count) { Write-E2ELine "  $(Get-E2EText 'estimate')" "DarkGray" }

Write-Host ""
Write-E2ELine "$(Get-E2EText 'recommended'): $(Get-VcText $r.recommendation)" $(if ($r.recommendation.when -eq "debug") { "Red" } else { "Cyan" })
foreach ($s in $r.recommendation.strategies) {
    $t = Get-VcText $k.strategies.$s
    Write-E2ELine "  - $($t.title): $($t.what) $($t.good)"
}
if ($r.recommendation.strategies.Count) { Write-E2ELine "  $(Get-E2EText 'next')" "DarkGray" }
Write-E2ELine "  $(Get-E2EText 'knowledge' $k.checkedOn)" "DarkGray"

if ($Json) {
    [IO.File]::WriteAllText($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Json), ($r | ConvertTo-Json -Depth 8), (New-Object Text.UTF8Encoding $false))
    Write-E2ELine (Get-E2EText "json" $Json) "DarkGray"
}
if ($r.debug.Count) { exit 1 }
exit 0

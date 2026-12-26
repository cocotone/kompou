<#
.SYNOPSIS
Writes what one way of delivering the Visual C++ runtime needs: the lines for installer.ts, the
app-local DLLs, a setup folder, or the files for deployment tools.

.DESCRIPTION
-Strategy:
  prerequisite-check  vcruntime.ts and vcruntime-usage.ts (the vcRuntimeCheck call for your programs)
  app-local           the runtime DLLs your programs load, copied from Visual Studio into redist\,
                      vcruntime.ts and the vcRuntimeAppLocal call
  layout              a setup folder: your .msi, vc_redist.<arch>.exe, install.cmd / install.ps1,
                      uninstall.cmd, setup.json, README.txt
  deploy              winget-dependencies.yaml (a winget manifest's dependency) and
                      intune-detect-vcruntime.ps1 (an Intune detection script)
  static              how to build without the runtime DLLs (no files)

The architecture and the minimum version come from -Path (programs, a folder or a .msi, read as
find-dependency.bat does), or from -Arch and -MinVersion. Without -Strategy it asks (make-template.bat).

Exit code: 0 = written, 2 = something is missing (the message says what).
Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File New-VcRuntimeTemplate.ps1 -Strategy layout -Path out\app.msi
#>
param(
    [ValidateSet("", "prerequisite-check", "app-local", "layout", "deploy", "static")] [string] $Strategy = "",
    [Parameter(Position = 0)] [string] $Path,
    [ValidateSet("", "x64", "x86", "arm64")] [string] $Arch = "",
    [string] $MinVersion,
    # The .msi for the setup folder (default: -Path when it is a .msi).
    [string] $Msi,
    # vc_redist.<arch>.exe for the setup folder (default: Get-VcRedist's cache, a download or Visual Studio).
    [string] $Redist,
    # The folder to write into (default: vcredist-<strategy> in the current folder).
    [string] $Out,
    [string] $Kompou,
    # Answer every question with yes (downloads vc_redist without asking).
    [switch] $Yes,
    [switch] $NoPrompt
)
$ErrorActionPreference = "Stop"
$VcDir = Split-Path -Parent $PSScriptRoot
$ExtrasDir = Split-Path -Parent $VcDir
$RootDir = Split-Path -Parent $ExtrasDir
Import-Module (Join-Path $ExtrasDir "lib\Console.psm1") -Force
Import-Module (Join-Path $PSScriptRoot "VcRuntime.psm1") -Force
$k = Get-VcKnowledge
$Utf8 = New-Object Text.UTF8Encoding $false

Add-E2ETexts @{
    "title"       = @("Kompou: Visual C++ runtime templates", "Kompou: Visual C++ ランタイムのテンプレート")
    "menu.1"      = @("Prerequisite check   (vcruntime.ts: the package stops without the runtime)", "前提条件チェック     （vcruntime.ts: ランタイムがなければパッケージが止まる）")
    "menu.2"      = @("App-local DLLs       (the DLLs from Visual Studio, next to your .exe)", "アプリローカルの DLL （Visual Studio の DLL を .exe の隣に）")
    "menu.3"      = @("Setup folder         (.msi + vc_redist + install.cmd)", "配布フォルダー       （.msi + vc_redist + install.cmd）")
    "menu.4"      = @("Deployment tools     (a winget dependency, an Intune detection script)", "配布ツール           （winget の依存、Intune の検出スクリプト）")
    "menu.5"      = @("Static linking       (build without the runtime DLLs)", "静的リンク           （ランタイムの DLL なしでビルド）")
    "menu.choose" = @("Choose [1-5]", "選んでください [1-5]")
    "ask.path"    = @("Your programs: a folder, a file or a .msi (drop it here; Enter to give the architecture and version instead)", "プログラム: フォルダー・ファイル・.msi（ここにドロップ。Enter でアーキテクチャと版を入力）")
    "ask.msi"     = @("Your .msi (with the prerequisite check; drop it here)", "製品の .msi（前提条件チェック付き。ここにドロップ）")
    "ask.arch"    = @("Architecture of your programs [x64/x86/arm64]", "プログラムのアーキテクチャ [x64/x86/arm64]")
    "ask.min"     = @("Build tools version of your programs, e.g. 14.44", "プログラムを作ったビルドツールの版（例: 14.44）")
    "found"       = @("Your programs: {0}, built with {1} (find-dependency.bat)", "プログラム: {0}、{1} でビルド（find-dependency.bat）")
    "nothing"     = @("Your programs need no VC++ runtime DLL: nothing to deliver.", "プログラムは VC++ ランタイムの DLL を必要としません。届けるものはありません。")
    "debug"       = @("Your programs need debug DLLs, which may not be redistributed: build the Release configuration first.", "プログラムが再頒布できないデバッグ版の DLL に依存しています。先に Release の構成でビルドしてください。")
    "twoarchs"    = @("Your programs are of several architectures ({0}); give -Arch for this template.", "プログラムのアーキテクチャが複数あります（{0}）。このテンプレートには -Arch を指定してください。")
    "noarch"      = @("Give -Path (your programs) or -Arch and -MinVersion.", "-Path（プログラム）か、-Arch と -MinVersion を指定してください。")
    "badmin"      = @("-MinVersion must look like 14.44.", "-MinVersion は 14.44 の形で指定してください。")
    "novs.what"   = @("App-local DLLs need the redistributable files of Visual Studio, which are not on this PC.", "アプリローカルの DLL には Visual Studio の再頒布用のファイルが必要ですが、この PC にありません。")
    "novs.fix"    = @("Install Visual Studio or the Build Tools with ""Desktop development with C++"", or run this in a Developer Command Prompt (%VCToolsRedistDir%).", "Visual Studio か Build Tools を「C++ によるデスクトップ開発」付きで入れるか、開発者コマンド プロンプト（%VCToolsRedistDir%）で実行してください。")
    "nodll"       = @("{0} is not in {1}.", "{0} が {1} にありません。")
    "license"     = @("These DLLs come from {0}. Redistribute only the files of its Redist.txt / REDIST list, under the Visual Studio license terms.", "これらの DLL は {0} のものです。Redist.txt / REDIST リストのファイルだけを、Visual Studio のライセンス条項に従って再頒布してください。")
    "nomsi"       = @("A setup folder needs your .msi: give -Msi or a .msi as -Path.", "配布フォルダーには製品の .msi が必要です。-Msi か、-Path に .msi を指定してください。")
    "nofile"      = @("{0} was not found.", "{0} が見つかりません。")
    "badmsi"      = @("{0} could not be read: {1}", "{0} を読めませんでした: {1}")
    "kompou.what"  = @("kompou.exe was not found.", "kompou.exe が見つかりません。")
    "nocheck"     = @("{0} does not read {1}: it has no prerequisite check. Add vcRuntimeCheck (vcruntime.ts) so that it stops with a message without the runtime.", "{0} は {1} を読んでいません（前提条件チェックがありません）。ランタイムがないときにメッセージで止まるよう vcRuntimeCheck（vcruntime.ts）を加えてください。")
    "noredist"    = @("Put {0} into {1} before you hand out the folder.", "フォルダーを配る前に {0} を {1} に置いてください。")
    "static"      = @("Build your programs with /MT: in CMake, set(CMAKE_MSVC_RUNTIME_LIBRARY ""MultiThreaded`$<`$<CONFIG:Debug>:Debug>""); in Visual Studio, C/C++ > Code Generation > Runtime Library = Multi-threaded (/MT). Then find-dependency.bat shows no runtime DLL, and the package needs no check.", "プログラムを /MT でビルドしてください。CMake では set(CMAKE_MSVC_RUNTIME_LIBRARY ""MultiThreaded`$<`$<CONFIG:Debug>:Debug>"")、Visual Studio では C/C++ > コード生成 > ランタイム ライブラリ = マルチスレッド (/MT)。find-dependency.bat でランタイムの DLL が出なくなれば、パッケージのチェックも要りません。")
    "written"     = @("Written to {0}:", "{0} に書き出しました:")
    "next.check"  = @("Next: copy vcruntime.ts next to your installer.ts and add the lines of vcruntime-usage.ts.", "次に: vcruntime.ts を installer.ts の隣にコピーし、vcruntime-usage.ts の行を加えてください。")
    "next.local"  = @("Next: copy vcruntime.ts and redist\ next to your installer.ts and add the lines of vcruntime-usage.ts.", "次に: vcruntime.ts と redist\ を installer.ts の隣にコピーし、vcruntime-usage.ts の行を加えてください。")
    "next.layout" = @("Next: try install.cmd in a sandbox (try-vcredist.bat runs the demo's), then zip the folder.", "次に: install.cmd をサンドボックスで試し（try-vcredist.bat でデモのものを試せます）、フォルダーを zip にしてください。")
    "next.deploy" = @("Next: add the dependency to your winget manifest, or use the detection script for the Intune app of vc_redist.", "次に: winget のマニフェストに依存を加えるか、vc_redist の Intune アプリに検出スクリプトを使ってください。")
    "open"        = @("Open the folder?", "フォルダーを開きますか？")
}

function Stop-Template([string] $what, [string] $fix = "") { Write-E2EProblem $what $fix; exit 2 }
function Read-Answer([string] $question, [string] $default = "") {
    if ($NoPrompt) { return $default }
    $a = Read-Host $question
    $a = "$a".Trim().Trim('"')
    if (-not $a) { return $default }
    return $a
}

Write-E2ELine (Get-E2EText "title") "Cyan"
if (-not $Strategy) {
    $names = @("prerequisite-check", "app-local", "layout", "deploy", "static")
    for ($i = 1; $i -le 5; $i++) { Write-E2ELine "  $i  $(Get-E2EText "menu.$i")" }
    $choice = Read-Answer (Get-E2EText "menu.choose")
    if ($choice -notmatch '^[1-5]$') { exit 2 }
    $Strategy = $names[[int] $choice - 1]
}
if ($Strategy -eq "static") { Write-E2ELine (Get-E2EText "static"); exit 0 }

# The programs: arch, minimum version and the DLLs they load.
if (-not $Path -and -not ($Arch -and $MinVersion) -and -not $NoPrompt) {
    $Path = Read-Answer (Get-E2EText $(if ($Strategy -eq "layout") { "ask.msi" } else { "ask.path" }))
    if (-not $Path) {
        $Arch = Read-Answer (Get-E2EText "ask.arch") "x64"
        $MinVersion = Read-Answer (Get-E2EText "ask.min") "14.40"
    }
}
if ($Path) { $Path = Repair-VcPath $Path }
if ($Out) { $Out = Repair-VcPath $Out }
if ($Path -and $Path -match '\.msi$' -and -not $Msi) { $Msi = $Path }
$needed = @()
if ($Path) {
    $json = Join-Path ([IO.Path]::GetTempPath()) ("kompou-vcrt-" + [Guid]::NewGuid().ToString("N").Substring(0, 8) + ".json")
    $findArgs = @($Path, "-Json", $json)
    if ($Kompou) { $findArgs += @("-Kompou", $Kompou) }
    $ErrorActionPreference = "Continue"
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "Find-VcRuntimeDependency.ps1") @findArgs 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    if ($code -eq 2 -or -not (Test-Path -LiteralPath $json)) { Write-E2ELine $text.Trim(); exit 2 }
    $deps = Get-Content -LiteralPath $json -Raw -Encoding UTF8 | ConvertFrom-Json
    Remove-Item -LiteralPath $json -Force
    if ($deps.recommendation.when -eq "debug") { Stop-Template (Get-E2EText "debug") }
    if (@($deps.packages).Count -eq 0) { Write-E2ELine (Get-E2EText "nothing") "Green"; exit 0 }
    if (-not $Arch) {
        if (@($deps.packages).Count -gt 1) { Stop-Template (Get-E2EText "twoarchs" (@($deps.packages.arch) -join ", ")) }
        $Arch = $deps.packages[0].arch
    }
    if (-not $MinVersion) { $MinVersion = $deps.minVersion }
    $needed = @($deps.needed)
    Write-E2ELine "  $(Get-E2EText 'found' $Arch $MinVersion)" "DarkGray"
}
if (-not $Arch -or -not $MinVersion) { Stop-Template (Get-E2EText "noarch") }
if ($MinVersion -notmatch '^14\.\d{2}$') { Stop-Template (Get-E2EText "badmin") }
$pkg = $k.packages.$Arch

if (-not $Out) { $Out = Join-Path (Get-Location) "vcredist-$Strategy" }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path -LiteralPath $Out).Path
$written = @()
function Write-Text([string] $name, [string] $text, [switch] $Bom) {
    $file = Join-Path $Out $name
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $file) | Out-Null
    $enc = if ($Bom) { New-Object Text.UTF8Encoding $true } else { $Utf8 }
    [IO.File]::WriteAllText($file, $text.Replace("`r`n", "`n").Replace("`n", "`r`n"), $enc)
    $script:written += $name
}
function Fill([string] $text, [hashtable] $values) {
    foreach ($key in $values.Keys) { $text = $text.Replace("{{$key}}", "$($values[$key])") }
    return $text
}
$values = @{ ARCH = $Arch; MIN_VERSION = $MinVersion; WINGET_ID = $pkg.wingetId; REDIST = $pkg.file; REGISTRY_KEY = $pkg.registryKey; CHECKED_ON = $k.checkedOn; URL = $pkg.url }
$header = "// Written by extras\vcredist\make-template.bat of Kompou ($(Get-Date -Format yyyy-MM-dd)): $Arch programs built with $MinVersion.`n"

switch ($Strategy) {
    "prerequisite-check" {
        Copy-Item -LiteralPath (Join-Path $VcDir "templates\vcruntime.ts") -Destination $Out -Force; $written += "vcruntime.ts"
        Write-Text "vcruntime-usage.ts" ($header + @"
// Copy vcruntime.ts next to your installer.ts, and these lines into it.
import { vcRuntimeCheck } from "./vcruntime";

// Stops the installation with a message when the Visual C++ runtime ($Arch) is missing or older than $MinVersion.
const vc = vcRuntimeCheck({ arch: "$Arch", minVersion: "$MinVersion" });

// In defineProduct({ ... }):
//   searches: { ...vc.searches },
//   launchConditions: [...vc.launchConditions],
"@)
        $next = "next.check"
    }
    "app-local" {
        $tools = Get-VcToolsRedist
        if (-not $tools -or -not (Test-Path -LiteralPath (Join-Path $tools.root $Arch))) { Stop-Template (Get-E2EText "novs.what") (Get-E2EText "novs.fix") }
        if (-not $needed.Count) { $needed = @($k.dlls | Where-Object { $_.name -in @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll") -and $_.archs -contains $Arch } | ForEach-Object { $_.name }) }
        $dlls = @()
        foreach ($name in $needed) {
            $d = $k.dlls | Where-Object { $_.name -eq $name } | Select-Object -First 1
            $folder = Get-VcLibraryFolder $tools.root $Arch $d.library
            $src = if ($folder) { Join-Path $folder $name }
            if (-not $src -or -not (Test-Path -LiteralPath $src)) { Stop-Template (Get-E2EText "nodll" $name "$($tools.root)\$Arch") }
            New-Item -ItemType Directory -Force -Path (Join-Path $Out "redist") | Out-Null
            Copy-Item -LiteralPath $src -Destination (Join-Path $Out "redist") -Force
            $written += "redist\$name"; $dlls += $name
        }
        Copy-Item -LiteralPath (Join-Path $VcDir "templates\vcruntime.ts") -Destination $Out -Force; $written += "vcruntime.ts"
        $list = ($dlls | ForEach-Object { """$_""" }) -join ", "
        Write-Text "vcruntime-usage.ts" ($header + @"
// Copy vcruntime.ts and redist\ next to your installer.ts, and these lines into it.
// The DLLs are of the build tools $($tools.version) (Visual Studio on the PC that wrote this).
import { vcRuntimeAppLocal } from "./vcruntime";

// In defineProduct({ ... }), next to your program's component (the same directory):
//   components: {
//     App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/app.exe" },
//     ...vcRuntimeAppLocal({ directory: "INSTALLFOLDER", feature: "Main", sourceDir: "redist", dlls: [$list] }),
//   },
"@)
        Write-E2ELine "  $(Get-E2EText 'license' $tools.root)" "Yellow"
        $next = "next.local"
    }
    "layout" {
        if (-not $Msi -or -not (Test-Path -LiteralPath $Msi -PathType Leaf)) { Stop-Template (Get-E2EText "nomsi") }
        $Msi = (Resolve-Path -LiteralPath $Msi).Path
        if ($Redist -and -not (Test-Path -LiteralPath $Redist -PathType Leaf)) { Stop-Template (Get-E2EText "nofile" $Redist) }
        if (-not $Kompou) {
            $a = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "x64" }
            foreach ($c in @((Join-Path $RootDir "kompou.exe"), (Join-Path $RootDir "build\$a\src\Release\kompou.exe"))) { if (Test-Path -LiteralPath $c -PathType Leaf) { $Kompou = $c; break } }
        }
        if (-not $Kompou) { Stop-Template (Get-E2EText "kompou.what") }
        try { $inspect = Get-VcInspect $Kompou $Msi } catch { Stop-Template (Get-E2EText "badmsi" (Split-Path -Leaf $Msi) $_.Exception.Message) }
        $product = "$($inspect.package.productName) $($inspect.package.productVersion)"
        # kompou inspect: { kind: "registry", detail: "HKLM\SOFTWARE\...\Runtimes\x64 : Version  (value)" }
        $reads = @($inspect.searches | Where-Object { $_.kind -eq "registry" -and $_.detail -like "HKLM\$($pkg.registryKey) :*" })
        if ($reads.Count -eq 0) { Write-E2ELine "  $(Get-E2EText 'nocheck' (Split-Path -Leaf $Msi) $pkg.registryKey)" "Yellow" }
        $folderName = ($product -replace '[\\/:*?"<>|]', '_').Trim()
        $Out = Join-Path $Out $folderName
        New-Item -ItemType Directory -Force -Path $Out | Out-Null
        foreach ($f in "install.cmd", "install.ps1", "uninstall.cmd") {
            Copy-Item -LiteralPath (Join-Path $VcDir "templates\layout\$f") -Destination $Out -Force; $written += $f
        }
        Copy-Item -LiteralPath $Msi -Destination $Out -Force; $written += (Split-Path -Leaf $Msi)
        Get-ChildItem -LiteralPath (Split-Path -Parent $Msi) -Filter *.cab -File | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Out -Force; $written += $_.Name }
        $setup = [ordered]@{
            format = "kompou-vcredist-setup/1"; product = $product; msi = (Split-Path -Leaf $Msi); arch = $Arch; minVersion = $MinVersion
            redist = "redist\$($pkg.file)"; url = $pkg.url; registryKey = $pkg.registryKey
            successCodes = @($k.exitCodes.PSObject.Properties | Where-Object { $_.Value.result -eq "success" } | ForEach-Object { [int] $_.Name } | Sort-Object)
            restartCodes = @($k.exitCodes.PSObject.Properties | Where-Object { $_.Value.result -eq "restart" } | ForEach-Object { [int] $_.Name } | Sort-Object)
        }
        Write-Text "setup.json" ($setup | ConvertTo-Json)
        $values["PRODUCT"] = $product; $values["MSI"] = $setup.msi
        Write-Text "README.txt" (Fill ([IO.File]::ReadAllText((Join-Path $VcDir "templates\layout\README.txt"))) $values)
        New-Item -ItemType Directory -Force -Path (Join-Path $Out "redist") | Out-Null
        if (-not $Redist) {
            $got = Get-VcRedistFile $Arch -Yes:$Yes -NoPrompt:$NoPrompt
            if ($got) { $Redist = $got.path }
        }
        if ($Redist) {
            $bad = Test-VcRedistSignature $Redist
            if ($bad) { Stop-Template (Get-E2EText "redist.badsig" $Redist $bad) }
            Copy-Item -LiteralPath $Redist -Destination (Join-Path $Out "redist\$($pkg.file)") -Force; $written += "redist\$($pkg.file)"
        } else { Write-E2ELine "  $(Get-E2EText 'noredist' $pkg.file (Join-Path $Out 'redist'))" "Yellow" }
        $next = "next.layout"
    }
    "deploy" {
        Write-Text "winget-dependencies.yaml" (Fill ([IO.File]::ReadAllText((Join-Path $VcDir "templates\deploy\winget-dependencies.yaml"))) $values)
        Write-Text "intune-detect-vcruntime.ps1" (Fill ([IO.File]::ReadAllText((Join-Path $VcDir "templates\deploy\intune-detect-vcruntime.ps1"))) $values) -Bom
        $next = "next.deploy"
    }
}

Write-E2ELine (Get-E2EText "written" $Out) "Green"
foreach ($w in $written) { Write-E2ELine "  $w" }
Write-E2ELine (Get-E2EText $next)
if (-not $NoPrompt -and [Environment]::UserInteractive -and (Read-E2EYesNo (Get-E2EText "open") $true)) { Start-Process explorer.exe -ArgumentList "`"$Out`"" }
exit 0

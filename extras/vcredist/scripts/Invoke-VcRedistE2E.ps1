<#
.SYNOPSIS
Shows, in a disposable Windows Sandbox, each way of delivering the Visual C++ runtime with a product,
and what goes wrong without one.

.DESCRIPTION
try-vcredist.bat runs this. It builds the demo products (demo\*.ts) from the demo programs, writes
the scenarios below, runs them in one sandbox with ..\sandbox-e2e\Invoke-SandboxE2E.ps1 and explains
each: what was installed, what happened, why, and which products the way suits.

  V1  a fresh sandbox: no VC++ runtime (a precondition: the rest means nothing otherwise)
  V2  prerequisite check without the runtime: the package stops with its message
  V3  prerequisite check with an old runtime (a Version value of 14.29): stops, asks for the newer one
  V4  app-local DLLs: the program loads the DLLs next to it            (needs Visual Studio on the PC)
  V5  static linking: the program needs no runtime
  V6  no check: the installation succeeds, the program does not start (0xC0000135)
  V7  setup folder: install.cmd installs vc_redist and the .msi; again: skipped; uninstall.cmd
  V8  prerequisite check after vc_redist: the program loads the runtime of System32

V7 and V8 install the runtime, so they come last; they need vc_redist.<arch>.exe, which
Get-VcRedist gets after asking (without it, the others still run).

Exit code: that of Invoke-SandboxE2E.ps1 (0 passed, 1 a check failed, 2 a problem of the PC or a
precondition), or 2 when nothing can run. Runs on Windows PowerShell 5.1 and PowerShell 7.
Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File Invoke-VcRedistE2E.ps1 -Ways A -NoPrompt
#>
param(
    # The menu's choice: 1-5 (several with commas) or A (all).
    [string] $Ways,
    # The folder of vcrt-demo-*.exe (default: demo\bin of the zip, or the repository's build).
    [string] $Bin,
    [string] $Kompou,
    # Where the demo packages, the scenarios and the results go (default %LOCALAPPDATA%\kompou-e2e\vcredist\<time>).
    [string] $OutDir,
    [ValidateSet("never", "always", "onFailure")] [string] $KeepOpen = "never",
    # Download vc_redist without asking.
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
    "title"       = @("Kompou: Visual C++ runtime, delivered with your product", "Kompou: Visual C++ ランタイムを製品とセットで届ける")
    "menu.1"      = @("Prerequisite check   (the package stops when the runtime is missing)      V1 V2 V3 V8", "前提条件チェック     （ランタイムがなければパッケージが止まる）          V1 V2 V3 V8")
    "menu.2"      = @("App-local DLLs       (the DLLs next to your .exe)                         V1 V4", "アプリローカルの DLL （DLL を .exe の隣に置く）                         V1 V4")
    "menu.3"      = @("Static linking       (no runtime needed)                                  V1 V5", "静的リンク           （ランタイムが要らない）                           V1 V5")
    "menu.4"      = @("Setup folder         (.msi + vc_redist + install.cmd)                     V1 V7", "配布フォルダー       （.msi + vc_redist + install.cmd）                  V1 V7")
    "menu.5"      = @("What goes wrong without any of these                                      V1 V6", "どれも使わないと何が起きるか                                            V1 V6")
    "menu.A"      = @("All of the above", "すべて")
    "menu.choose" = @("Choose [1-5, A]", "選んでください [1-5, A]")
    "bin.what"    = @("The demo programs (vcrt-demo-md.exe, vcrt-demo-mt.exe) were not found.", "デモのプログラム（vcrt-demo-md.exe、vcrt-demo-mt.exe）が見つかりません。")
    "bin.fix"     = @("Run this from the extracted release zip (extras\vcredist\demo\bin), or give -Bin <folder>.", "展開した配布 zip（extras\vcredist\demo\bin）から実行するか、-Bin <フォルダー> を指定してください。")
    "kompou.what"  = @("kompou.exe not found.", "kompou.exe が見つかりません。")
    "kompou.fix"   = @("Run this from the extracted release zip, or give -Kompou <path to kompou.exe>.", "展開した配布 zip の中から実行するか、-Kompou <kompou.exe のパス> を指定してください。")
    "demo"        = @("Demo programs: {0}, built with {1}", "デモのプログラム: {0}、{1} でビルド")
    "build"       = @("Building demo\{0}.ts", "demo\{0}.ts をビルド")
    "build.what"  = @("Building demo\{0}.ts failed:", "demo\{0}.ts のビルドに失敗しました:")
    "skip.vs"     = @("V4 is skipped: app-local DLLs come from Visual Studio, which is not on this PC.", "V4 は省きます: アプリローカルの DLL は Visual Studio から取りますが、この PC にありません。")
    "skip.redist" = @("V7 and V8 are skipped: they need {0}.", "V7 と V8 は省きます: {0} が必要です。")
    "redist"      = @("V7 and V8 install the runtime with {0}.", "V7 と V8 は {0} でランタイムを入れます。")
    "layout"      = @("Writing the setup folder (make-template.bat layout)", "配布フォルダーを作成（make-template.bat の layout）")
    "nothing"     = @("Nothing to run.", "実行するものがありません。")
    "explain"     = @("What each scenario showed", "各シナリオでわかったこと")
    "l.did"       = @("Installed", "入れたもの")
    "l.saw"       = @("Happened ", "起きたこと")
    "l.why"       = @("Why      ", "理由      ")
    "l.suits"     = @("Suits    ", "向く製品  ")
    "leftovers"   = @("{0} leftover(s) after the uninstallation", "アンインストール後に {0} 個の残留物")
    "notrun"      = @("not run", "実行されず")
    "failed"      = @("did not go as expected: {0}", "期待どおりになりませんでした: {0}")
    "V1.title"    = @("A fresh Windows", "まっさらな Windows")
    "V2.title"    = @("Prerequisite check, without the runtime", "前提条件チェック、ランタイムなし")
    "V3.title"    = @("Prerequisite check, with an old runtime", "前提条件チェック、古いランタイム")
    "V4.title"    = @("App-local DLLs", "アプリローカルの DLL")
    "V5.title"    = @("Static linking", "静的リンク")
    "V6.title"    = @("No check", "チェックなし")
    "V7.title"    = @("Setup folder (install.cmd)", "配布フォルダー（install.cmd）")
    "V8.title"    = @("Prerequisite check, after vc_redist", "前提条件チェック、vc_redist の後")
    "V1.did"      = @("Nothing: a fresh Windows Sandbox", "何も入れない（まっさらな Windows サンドボックス）")
    "V1.saw"      = @("No VC++ runtime: no {0} key, no vcruntime140.dll or msvcp140.dll in System32", "VC++ ランタイムはない: {0} のキーも、System32 の vcruntime140.dll・msvcp140.dll もない")
    "V1.why"      = @("Windows has the Universal CRT, but not the VC++ runtime of programs built with /MD", "Windows は Universal CRT を含むが、/MD でビルドしたプログラムの VC++ ランタイムは含まない")
    "V2.did"      = @("prerequisite-check.msi (vcRuntimeCheck), without the runtime", "prerequisite-check.msi（vcRuntimeCheck）を、ランタイムなしで")
    "V2.saw"      = @("The installation stopped (exit code {0}) with: {1}", "インストールが止まった（終了コード {0}）: {1}")
    "V2.why"      = @("The package reads the runtime's Version value before it installs anything", "パッケージは何かを入れる前に、ランタイムの Version の値を読む")
    "V3.did"      = @("prerequisite-check.msi, with the Version value of an old runtime (v14.29)", "prerequisite-check.msi を、古いランタイム（v14.29）の Version の値で")
    "V3.saw"      = @("The installation stopped (exit code {0}) and asked for {1} or later", "インストールが止まり（終了コード {0}）、{1} 以降を求めた")
    "V4.did"      = @("app-local.msi: vcrt-demo-md.exe with {0} next to it (per-user)", "app-local.msi: vcrt-demo-md.exe とその隣の {0}（per-user）")
    "V4.saw"      = @("The program ran and loaded {0}; uninstalling removed the DLLs too", "プログラムが動き、{0} を読み込んだ。アンインストールで DLL も消えた")
    "V5.did"      = @("static.msi: vcrt-demo-mt.exe, built with /MT (per-user)", "static.msi: /MT でビルドした vcrt-demo-mt.exe（per-user）")
    "V5.saw"      = @("The program ran without loading any runtime DLL", "プログラムはランタイムの DLL を読み込まずに動いた")
    "V6.did"      = @("missing-check.msi: vcrt-demo-md.exe without a prerequisite check", "missing-check.msi: 前提条件チェックのない vcrt-demo-md.exe")
    "V6.saw"      = @("The installation succeeded, but the program did not start: exit code {0}", "インストールは成功したが、プログラムは起動しなかった: 終了コード {0}")
    "V6.why"      = @("Nothing checked for the runtime, so the user finds out only when the program fails", "誰もランタイムを確かめないので、利用者はプログラムが動かなくて初めて気づく")
    "V6.suits"    = @("No product: use one of the ways above", "どの製品にも向かない。上のいずれかの方式を使う")
    "V7.did"      = @("The setup folder: install.ps1 -Quiet (vc_redist {0}, then the .msi), twice; then -Uninstall", "配布フォルダー: install.ps1 -Quiet（vc_redist {0}、続いて .msi）を 2 回、そして -Uninstall")
    "V7.saw"      = @("1st: vc_redist and the .msi installed; 2nd: vc_redist skipped; uninstall: the product gone, the runtime kept", "1 回目: vc_redist と .msi が入った。2 回目: vc_redist を省いた。削除: 製品は消え、ランタイムは残った")
    "V8.did"      = @("vc_redist /install /quiet (once more), then prerequisite-check.msi", "vc_redist /install /quiet（もう一度）、続いて prerequisite-check.msi")
    "V8.saw"      = @("vc_redist exited with {0}; the package installed, and the program loaded {1}", "vc_redist の終了コードは {0}。パッケージが入り、プログラムは {1} を読み込んだ")
    "code.0"      = @("0 (installed)", "0（インストールした）")
    "code.1638"   = @("1638 (the same or a newer version is installed)", "1638（同じか新しい版が入っている）")
    "code.3010"   = @("3010 (installed, restart required)", "3010（インストールした。再起動が必要）")
    "results"     = @("Results and logs: {0}", "結果とログ: {0}")
    "open"        = @("Open the results folder?", "結果のフォルダーを開きますか？")
}

Write-E2ELine (Get-E2EText "title") "Cyan"
if (-not $Ways) {
    for ($i = 1; $i -le 5; $i++) { Write-E2ELine "  $i  $(Get-E2EText "menu.$i")" }
    Write-E2ELine "  A  $(Get-E2EText 'menu.A')"
    if ($NoPrompt) { $Ways = "A" } else { $Ways = Read-Host (Get-E2EText "menu.choose") }
}
$map = @{ "1" = @("V2", "V3", "V8"); "2" = @("V4"); "3" = @("V5"); "4" = @("V7"); "5" = @("V6") }
$selected = @{}
foreach ($w in ("$Ways".ToUpper() -split '[,\s]+' | Where-Object { $_ })) {
    if ($w -eq "A") { foreach ($v in $map.Values) { foreach ($x in $v) { $selected[$x] = $true } } }
    elseif ($map.ContainsKey($w)) { foreach ($x in $map[$w]) { $selected[$x] = $true } }
}
if ($selected.Count -eq 0) { Write-E2ELine (Get-E2EText "nothing"); exit 2 }

# The demo programs and kompou.exe: the zip's, or the repository's build.
$hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "x64" }
if (-not $Bin) {
    foreach ($c in @((Join-Path $VcDir "demo\bin"), (Join-Path $RootDir "build\$hostArch\tests\Release"))) {
        if (Test-Path -LiteralPath (Join-Path $c "vcrt-demo-md.exe")) { $Bin = $c; break }
    }
}
if (-not $Bin -or -not (Test-Path -LiteralPath (Join-Path $Bin "vcrt-demo-md.exe")) -or -not (Test-Path -LiteralPath (Join-Path $Bin "vcrt-demo-mt.exe"))) {
    Write-E2EProblem (Get-E2EText "bin.what") (Get-E2EText "bin.fix"); exit 2
}
$Bin = (Resolve-Path -LiteralPath $Bin).Path
if (-not $Kompou) {
    foreach ($c in @((Join-Path $RootDir "kompou.exe"), (Join-Path $RootDir "build\$hostArch\src\Release\kompou.exe"))) { if (Test-Path -LiteralPath $c -PathType Leaf) { $Kompou = $c; break } }
}
if (-not $Kompou -or -not (Test-Path -LiteralPath $Kompou -PathType Leaf)) { Write-E2EProblem (Get-E2EText "kompou.what") (Get-E2EText "kompou.fix"); exit 2 }
$Kompou = (Resolve-Path -LiteralPath $Kompou).Path
$md = Read-VcPeFile (Join-Path $Bin "vcrt-demo-md.exe")
$arch = $md.arch
$min = $md.linker
$pkg = $k.packages.$arch
Write-E2ELine "  $(Get-E2EText 'demo' $arch $min)" "DarkGray"

# What the selected scenarios need from this PC.
$crt = $null
if ($selected["V4"]) {
    $tools = Get-VcToolsRedist
    $crt = if ($tools) { Get-VcLibraryFolder $tools.root $arch "CRT" }
    if (-not $crt) { Write-E2ELine "  $(Get-E2EText 'skip.vs')" "Yellow"; $selected.Remove("V4") }
}
$redist = $null
if ($selected["V7"] -or $selected["V8"]) {
    $got = Get-VcRedistFile $arch -Yes:$Yes -NoPrompt:$NoPrompt
    if ($got) { $redist = $got.path; Write-E2ELine "  $(Get-E2EText 'redist' "$($pkg.file) $($got.version)")" "DarkGray" }
    else { Write-E2ELine "  $(Get-E2EText 'skip.redist' $pkg.file)" "Yellow"; $selected.Remove("V7"); $selected.Remove("V8") }
}
if ($selected.Count -eq 0) { Write-E2ELine (Get-E2EText "nothing"); exit 2 }

# The work folder.
if (-not $OutDir) { $OutDir = Join-Path $env:LOCALAPPDATA ("kompou-e2e\vcredist\" + (Get-Date -Format "yyyyMMdd-HHmmss")) }
$buildDir = Join-Path $OutDir "packages"
$scenarioDir = Join-Path $OutDir "scenarios"
New-Item -ItemType Directory -Force -Path $buildDir, $scenarioDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

# The demo packages.
$env:VCRT_DEMO_ARCH = $arch
$env:VCRT_DEMO_BIN = $Bin
$env:VCRT_DEMO_MIN_VERSION = $min
if ($crt) { $env:VCRT_DEMO_REDIST = $crt }
$needs = @{ "prerequisite-check" = @("V2", "V3", "V7", "V8"); "app-local" = @("V4"); "static" = @("V5"); "missing-check" = @("V6") }
foreach ($demo in "prerequisite-check", "app-local", "static", "missing-check") {
    if (-not ($needs[$demo] | Where-Object { $selected[$_] })) { continue }
    Write-E2ELabel "  $(Get-E2EText 'build' $demo) " 44
    $ErrorActionPreference = "Continue"
    $output = & $Kompou build (Join-Path $VcDir "demo\$demo.ts") -o (Join-Path $buildDir "$demo.msi") 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    if ($code -ne 0) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "build.what" $demo) ""; Write-E2ELine $output.Trim(); exit 2 }
    Complete-E2EStep "ok"
}

# The setup folder of V7, as make-template.bat writes it.
$setupName = $null
if ($selected["V7"]) {
    Write-E2ELabel "  $(Get-E2EText 'layout') " 44
    $ErrorActionPreference = "Continue"
    $output = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "New-VcRuntimeTemplate.ps1") -Strategy layout `
        (Join-Path $buildDir "prerequisite-check.msi") -Redist $redist -Out (Join-Path $OutDir "setup") -Kompou $Kompou -NoPrompt 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    $setup = Get-ChildItem -LiteralPath (Join-Path $OutDir "setup") -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($code -ne 0 -or -not $setup) { Complete-E2EStep "failed"; Write-E2ELine $output.Trim(); exit 2 }
    $setupName = $setup.Name
    Complete-E2EStep "ok"
}
if ($redist) { Copy-Item -LiteralPath $redist -Destination (Join-Path $OutDir $pkg.file) -Force }

# --- The scenarios (format kompou-sandbox-scenario/1; see ..\sandbox-e2e\README.md).
$pf = if ($arch -eq "x86") { "%ProgramFiles(x86)%" } else { "%ProgramFiles%" }
$exe = @{
    "prerequisite-check" = "$pf\Kompou VC++ demo (prerequisite check)\vcrt-demo-md.exe"
    "app-local"          = "%LOCALAPPDATA%\Programs\Kompou VC++ demo (app-local)\vcrt-demo-md.exe"
    "static"             = "%LOCALAPPDATA%\Programs\Kompou VC++ demo (static)\vcrt-demo-mt.exe"
    "missing-check"      = "$pf\Kompou VC++ demo (no check)\vcrt-demo-md.exe"
}
$regKey = "HKLM:\SOFTWARE\WOW6432Node\$($pkg.registryKey.Substring('SOFTWARE\'.Length))"
$regExe = "HKLM\$($pkg.registryKey)"
$selfTest = { param($path) """$path"" --self-test" }
$msiRef = { param($demo) "..\packages\$demo.msi" }
$missingMessage = "needs the Microsoft Visual C\+\+ Redistributable \($arch\)"
$oldMessage = "needs version $([regex]::Escape($min)) or later of the Microsoft Visual C\+\+ Redistributable"
$fromSystem32 = "runtime: vcruntime140\.dll [A-Z]:\\Windows\\System32\\vcruntime140\.dll"
$scenarios = [ordered]@{}
$scenarios["V1"] = [ordered]@{
    name = "v1-baseline"; description = "A fresh sandbox has no VC++ runtime."
    steps = @([ordered]@{
        action = "run"; description = "no VC++ runtime yet"; command = "ver"; precondition = $true
        # No Visual Studio key at all: V3 writes one and removes it again.
        expect = [ordered]@{ absentRegistryKeys = @($regKey, "HKLM:\SOFTWARE\WOW6432Node\Microsoft\VisualStudio"); absentPaths = @("%SystemRoot%\System32\vcruntime140.dll", "%SystemRoot%\System32\msvcp140.dll", "%SystemRoot%\SysWOW64\vcruntime140.dll") }
    })
}
$scenarios["V2"] = [ordered]@{
    name = "v2-check-missing"; description = "The prerequisite check stops the installation without the runtime."; failOnLeftovers = $true
    steps = @([ordered]@{ action = "install"; msi = (& $msiRef "prerequisite-check"); expectExitCode = 1603; expect = [ordered]@{ auto = $true; logPatterns = @($missingMessage); absentLogPatterns = @($oldMessage) } })
}
$scenarios["V3"] = [ordered]@{
    name = "v3-check-old"; description = "The prerequisite check stops the installation with an old runtime."
    steps = @(
        [ordered]@{ action = "run"; description = "the Version value of an old runtime"; command = "reg add ""$regExe"" /v Version /t REG_SZ /d v14.29.30133.00 /f /reg:32" },
        [ordered]@{ action = "install"; msi = (& $msiRef "prerequisite-check"); expectExitCode = 1603; expect = [ordered]@{ auto = $true; logPatterns = @($oldMessage); absentLogPatterns = @($missingMessage) } },
        [ordered]@{ action = "run"; description = "remove the value again"; command = "reg delete ""HKLM\SOFTWARE\Microsoft\VisualStudio"" /f /reg:32"; expect = [ordered]@{ absentRegistryKeys = @($regKey) } }
    )
}
$scenarios["V4"] = [ordered]@{
    name = "v4-app-local"; description = "App-local DLLs: the program loads the DLLs next to it."; failOnLeftovers = $true
    steps = @(
        [ordered]@{ action = "install"; msi = (& $msiRef "app-local") },
        [ordered]@{ action = "run"; command = (& $selfTest $exe["app-local"]); outputPatterns = @("runtime: vcruntime140\.dll .*\\Kompou VC\+\+ demo \(app-local\)\\vcruntime140\.dll", "self-test: passed"); absentOutputPatterns = @("\\System32\\vcruntime140") },
        [ordered]@{ action = "uninstall" }
    )
}
$scenarios["V5"] = [ordered]@{
    name = "v5-static"; description = "Static linking: the program needs no runtime."; failOnLeftovers = $true
    steps = @(
        [ordered]@{ action = "install"; msi = (& $msiRef "static") },
        [ordered]@{ action = "run"; command = (& $selfTest $exe["static"]); outputPatterns = @("runtime: none loaded", "self-test: passed") },
        [ordered]@{ action = "uninstall" }
    )
}
$scenarios["V6"] = [ordered]@{
    name = "v6-no-check"; description = "Without a check the installation succeeds and the program does not start."; failOnLeftovers = $true
    steps = @(
        [ordered]@{ action = "install"; msi = (& $msiRef "missing-check") },
        [ordered]@{ action = "run"; command = (& $selfTest $exe["missing-check"]); expectExitCode = "0xC0000135" },
        [ordered]@{ action = "uninstall" }
    )
}
if ($setupName) {
    # In English whatever the sandbox's language, for the output patterns.
    $install = "set ""KOMPOU_E2E_ENGLISH=1"" & powershell.exe -NoProfile -ExecutionPolicy Bypass -File ""%KOMPOU_E2E_IN%\$setupName\install.ps1"" -Quiet"
    $scenarios["V7"] = [ordered]@{
        name = "v7-setup-folder"; description = "The setup folder installs vc_redist and the .msi; the runtime stays after uninstall.cmd."
        files = @("..\setup\$setupName")
        steps = @(
            [ordered]@{ action = "run"; description = "install.cmd, first time"; command = $install; outputPatterns = @("installing $([regex]::Escape($pkg.file))"); expect = [ordered]@{ paths = @($exe["prerequisite-check"]); registryKeys = @($regKey) } },
            [ordered]@{ action = "run"; command = (& $selfTest $exe["prerequisite-check"]); outputPatterns = @($fromSystem32, "self-test: passed") },
            [ordered]@{ action = "run"; description = "install.cmd, second time"; command = $install; outputPatterns = @("is installed: skipped") },
            [ordered]@{ action = "run"; description = "uninstall.cmd"; command = "$install -Uninstall"; expect = [ordered]@{ absentPaths = @($exe["prerequisite-check"]); registryKeys = @($regKey) } }
        )
    }
}
if ($redist) {
    $scenarios["V8"] = [ordered]@{
        name = "v8-check-installed"; description = "With the runtime installed, the package installs and the program uses the runtime of System32."
        files = @("..\$($pkg.file)")
        steps = @(
            [ordered]@{ action = "exec"; description = "vc_redist"; command = "%KOMPOU_E2E_IN%\$($pkg.file)"; arguments = "/install /quiet /norestart /log ""%TEMP%\vc_redist-v8.log"""
                allowedExitCodes = @($k.exitCodes.PSObject.Properties | Where-Object { $_.Value.result -in @("success", "restart") } | ForEach-Object { [int] $_.Name } | Sort-Object); expect = [ordered]@{ registryKeys = @($regKey) } },
            [ordered]@{ action = "install"; msi = (& $msiRef "prerequisite-check") },
            [ordered]@{ action = "run"; command = (& $selfTest $exe["prerequisite-check"]); outputPatterns = @($fromSystem32, "self-test: passed") },
            [ordered]@{ action = "uninstall"; expect = [ordered]@{ auto = $true; keptRegistryKeys = @($regKey) } }
        )
    }
}
$files = @()
foreach ($id in @("V1") + @("V2", "V3", "V4", "V5", "V6", "V7", "V8" | Where-Object { $selected[$_] -and $scenarios.Contains($_) })) {
    $s = $scenarios[$id]
    $s.Insert(0, "format", "kompou-sandbox-scenario/1")
    $file = Join-Path $scenarioDir "$($s.name).json"
    [IO.File]::WriteAllText($file, ($s | ConvertTo-Json -Depth 10), $Utf8)
    $files += $file
}

# --- The sandbox
Write-Host ""
$runs = Join-Path $OutDir "runs"
$invoke = Join-Path $ExtrasDir "sandbox-e2e\Invoke-SandboxE2E.ps1"
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $invoke @files -Kompou $Kompou -OutDir $runs -KeepOpen $KeepOpen -NoPrompt -TimeoutMinutes 45
$exitCode = $LASTEXITCODE
$runDir = Get-ChildItem -LiteralPath $runs -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
$resultFile = if ($runDir) { Join-Path $runDir.FullName "out\result.json" }
if (-not $resultFile -or -not (Test-Path -LiteralPath $resultFile)) { exit $exitCode }
$result = Get-Content -LiteralPath $resultFile -Raw -Encoding UTF8 | ConvertFrom-Json

# --- What each scenario showed
function Get-Loaded($steps) {
    foreach ($st in @($steps)) { if ("$($st.output)" -match 'runtime: vcruntime140\.dll (\S.*?\.dll)') { return $Matches[1] } }
    return "?"
}
# The message of the launch condition in the msiexec log of a step ("Product: <name> -- <message>").
function Get-LogMessage($step) {
    if (-not $step -or -not $step.log) { return $null }
    $file = Join-Path $runDir.FullName "out\$($step.directory)\$($step.log)"
    if (-not (Test-Path -LiteralPath $file)) { return $null }
    # msiexec writes the log in UTF-16 (often without a byte order mark).
    $bytes = [IO.File]::ReadAllBytes($file)
    $unicode = $bytes.Length -gt 1 -and (($bytes[0] -eq 0xFF -and $bytes[1] -eq 0xFE) -or $bytes[1] -eq 0)
    $text = if ($unicode) { [Text.Encoding]::Unicode.GetString($bytes) } else { [Text.Encoding]::UTF8.GetString($bytes) }
    $m = [regex]::Match($text,'Product: [^\r\n]*? -- ([^\r\n]*Visual C\+\+ Redistributable[^\r\n]*)')
    if ($m.Success) { return $m.Groups[1].Value.Trim() }
    return $null
}
function Get-CodeText([int] $code) { $t = Get-E2EText "code.$code"; if ($t -eq "code.$code") { return "$code" }; return $t }
$strategyOf = @{ V2 = "prerequisite-check"; V3 = "prerequisite-check"; V4 = "app-local"; V5 = "static"; V7 = "layout"; V8 = "prerequisite-check" }
Write-Host ""
Write-E2ELine (Get-E2EText "explain") "Cyan"
foreach ($id in "V1", "V2", "V3", "V4", "V5", "V6", "V7", "V8") {
    if (-not $scenarios.Contains($id) -or -not ($id -eq "V1" -or $selected[$id])) { continue }
    $sr = @($result.scenarios | Where-Object { $_.name -eq $scenarios[$id].name }) | Select-Object -First 1
    Write-E2ELine "$id  $(Get-E2EText "$id.title")" "White"
    if (-not $sr) { Write-E2ELine "    $(Get-E2EText 'notrun')" "DarkGray"; continue }
    $steps = @($sr.steps)
    $did = switch ($id) {
        "V4" { Get-E2EText "V4.did" (@("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll" | Where-Object { $arch -ne "x86" -or $_ -ne "vcruntime140_1.dll" }) -join ", ") }
        "V7" { Get-E2EText "V7.did" $pkg.file }
        default { Get-E2EText "$id.did" }
    }
    $saw = switch ($id) {
        "V1" { Get-E2EText "V1.saw" $regExe }
        "V2" { $msg = Get-LogMessage $steps[0]; Get-E2EText "V2.saw" $steps[0].exitCode $(if ($msg) { """$msg""" } else { Get-VcText @{ en = "the runtime is missing"; ja = "ランタイムがない" } }) }
        "V3" {
            $msg = Get-LogMessage $steps[1]
            $saw = Get-E2EText "V3.saw" $steps[1].exitCode $min
            if ($msg) { $saw += ': "' + $msg + '"' }
            $saw
        }
        "V4" { Get-E2EText "V4.saw" (Get-Loaded $steps) }
        "V5" { Get-E2EText "V5.saw" }
        "V6" { Get-E2EText "V6.saw" ("0x{0:X8} ({1})" -f ([long] $steps[1].exitCode -band 0xFFFFFFFFL),$k.failures."0xC0000135".name) }
        "V7" { Get-E2EText "V7.saw" }
        "V8" { Get-E2EText "V8.saw" (Get-CodeText $steps[0].exitCode) (Get-Loaded $steps) }
    }
    $why = switch ($id) {
        "V1" { Get-E2EText "V1.why" }
        "V2" { Get-E2EText "V2.why" }
        "V3" { Get-VcText ($k.facts | Where-Object { $_.id -eq "newer" }) }
        "V6" { "$(Get-VcText $k.failures.'0xC0000135') $(Get-E2EText 'V6.why')" }
        "V7" { Get-VcText ($k.facts | Where-Object { $_.id -eq "skip-newer" }) }
        default { $t = Get-VcText $k.strategies.($strategyOf[$id]); "$($t.what) $($t.good)" }
    }
    $suits = if ($id -eq "V6") { Get-E2EText "V6.suits" } elseif ($strategyOf[$id]) { (Get-VcText $k.strategies.($strategyOf[$id])).suits } else { "" }
    Write-E2ELine "    $(Get-E2EText 'l.did')  $did"
    if ($sr.passed) { Write-E2ELine "    $(Get-E2EText 'l.saw')  $saw" "Green" }
    else {
        $problems = @($steps | Where-Object { -not $_.passed } | ForEach-Object { $_.problems } | Select-Object -First 3)
        if ($problems.Count -eq 0) { $problems = @(Get-E2EText "leftovers" @($sr.leftovers).Count) }
        Write-E2ELine "    $(Get-E2EText 'l.saw')  $(Get-E2EText 'failed' ($problems -join '; '))" "Red"
    }
    Write-E2ELine "    $(Get-E2EText 'l.why')  $why"
    if ($suits) { Write-E2ELine "    $(Get-E2EText 'l.suits')  $suits" }
}
Write-Host ""
Write-E2ELine (Get-E2EText "results" $OutDir) "DarkGray"
if (-not $NoPrompt -and [Environment]::UserInteractive -and (Read-E2EYesNo (Get-E2EText "open") $true)) { Start-Process explorer.exe -ArgumentList "`"$OutDir`"" }
exit $exitCode

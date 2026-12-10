<#
.SYNOPSIS
Installs packages in a disposable Windows Sandbox, checks what they install, uninstalls them and
reports what is left behind.

.DESCRIPTION
Without arguments it builds examples\hello and examples\full with kompou.exe and runs
scenarios\hello.json and scenarios\full.json in one sandbox. With a .msi it installs that package,
checks it against what `kompou inspect` says it installs, uninstalls it and checks for leftovers.
With a scenario (.json) it runs the scenario's steps (see README.md). Several .msi files and
scenarios run one after the other in the same sandbox.

Exit code: 0 = passed, 1 = a check failed or the run timed out, 2 = a problem of the PC, the
input or the sandbox, or a precondition step failed (the message says what to fix).

Needs Windows 11 22H2 or later, Pro / Enterprise / Education, with the Windows Sandbox feature.
Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File Invoke-SandboxE2E.ps1 out\app.msi
#>
param(
    # .msi files and scenarios (.json), e.g. several files dropped on try-sandbox-e2e.bat.
    [Parameter(Position = 0, ValueFromRemainingArguments = $true)] [string[]] $Path,
    [string[]] $Msi,
    [string[]] $Scenario,
    [string] $Kompou,
    [ValidateSet("never", "always", "onFailure")] [string] $KeepOpen = "never",
    [int] $TimeoutMinutes = 30,
    [switch] $Networking,
    [switch] $KeepSmartAppControl,
    [switch] $Force,
    [string] $OutDir,
    [int] $KeepRuns = 20,
    [switch] $NoPrompt
)
$ErrorActionPreference = "Stop"
$ExtrasDir = Split-Path -Parent $PSScriptRoot
$RootDir = Split-Path -Parent $ExtrasDir          # the zip's root, or the repository
Import-Module (Join-Path $ExtrasDir "lib\Console.psm1") -Force
Import-Module (Join-Path $ExtrasDir "lib\Sandbox.psm1") -Force
Import-Module (Join-Path $PSScriptRoot "Scenario.psm1") -Force

Add-E2ETexts @{
    "title"          = @("Kompou sandbox E2E", "Kompou サンドボックス E2E")
    "step.check"     = @("Checking this PC", "この PC を確認")
    "step.prepare"   = @("Preparing the packages", "パッケージを準備")
    "step.build"     = @("Building {0}", "{0} をビルド")
    "step.start"     = @("Starting Windows Sandbox", "Windows サンドボックスを起動")
    "step.run"       = @("Running the scenarios", "シナリオを実行")
    "step.close"     = @("Closing the sandbox", "サンドボックスを閉じる")
    "left"           = @("leftovers", "残留物")
    "none"           = @("none", "なし")
    "passed"         = @("PASSED", "合格")
    "failed"         = @("FAILED", "不合格")
    "results"        = @("Results:", "結果:")
    "open"           = @("Open the results folder?", "結果のフォルダーを開きますか？")
    "keptopen"       = @("The sandbox stays open (-KeepOpen); close its window when done.", "サンドボックスは開いたままです（-KeepOpen）。終わったらウィンドウを閉じてください。")
    "kompou.what"     = @("kompou.exe not found.", "kompou.exe が見つかりません。")
    "kompou.fix"      = @("Run this from the extracted release zip, or give -Kompou <path to kompou.exe>.", "展開した配布 zip の中から実行するか、-Kompou <kompou.exe のパス> を指定してください。")
    "input.what"     = @("{0} not found.", "{0} が見つかりません。")
    "input.kind"     = @("Expected a .msi or a scenario (.json): {0}", ".msi かシナリオ（.json）を指定してください: {0}")
    "scenario.what"  = @("The scenario {0} has mistakes:", "シナリオ {0} に誤りがあります:")
    "scenario.fix"   = @("Fix them and run again; the format is described in extras\sandbox-e2e\README.md.", "直してからもう一度実行してください。形式は extras\sandbox-e2e\README.md にあります。")
    "build.what"     = @("Building {0} failed:", "{0} のビルドに失敗しました:")
    "nostart.what"   = @("Windows Sandbox did not start the test within 5 minutes.", "Windows サンドボックスが 5 分以内にテストを始めませんでした。")
    "nostart.fix"    = @("Check that the sandbox window opened. Group Policy can block Windows Sandbox or its mapped folders and logon command.", "サンドボックスのウィンドウが開いたか確かめてください。グループ ポリシーで Windows サンドボックスや、フォルダーの割り当て・ログオン コマンドが禁止されていることがあります。")
    "timeout"        = @("The run did not finish within {0} minutes.", "{0} 分以内に終わりませんでした。")
    "env.problem"    = @("The sandbox could not run the test: {0}", "サンドボックスでテストを実行できませんでした: {0}")
    "guest.error"    = @("The test stopped with an error in the sandbox:", "サンドボックスの中でテストがエラーで止まりました:")
    "precondition"   = @("The sandbox is not as the scenarios assume, so the run stopped: {0}", "サンドボックスがシナリオの前提と違うため、実行を止めました: {0}")
    "files.clash"    = @("Two scenarios bring different files named {0} ({1}, {2}).", "2 つのシナリオが {0} という名前の別のファイルを持ち込んでいます（{1}、{2}）。")
    "slow"           = @("This installation took {0} s. If the log stops for 2 minutes after ""SOFTWARE RESTRICTION POLICY: Verifying package"", Smart App Control is still on in the sandbox (see README.md).",
                         "このインストールに {0} 秒かかりました。ログの ""SOFTWARE RESTRICTION POLICY: Verifying package"" の後で 2 分止まっていれば、サンドボックス内の Smart App Control が切れていません（README.md を参照）。")
    "sac"            = @("Smart App Control turned off in the sandbox (it makes every installation wait 2 minutes there)", "サンドボックス内の Smart App Control を切りました（そのままだとインストールのたびに 2 分待つため）")
}

function Exit-E2E([int] $code) {
    exit $code
}

Write-E2ELine (Get-E2EText "title") "Cyan"
$total = 5

# 1. The PC
Write-E2EStep 1 $total (Get-E2EText "step.check")
$facts = Get-E2EHostFacts
if ($facts.running -and $Force) { Stop-E2ESandbox; [void](Wait-E2ESandboxExit 30); $facts = Get-E2EHostFacts }
$problem = Get-E2EHostProblem $facts
if ($problem) {
    Complete-E2EStep "failed"
    Write-E2EProblem $problem.what $problem.fix $problem.alternative
    Exit-E2E 2
}
$edition = $facts.caption -replace '^Microsoft\s+', ''
Complete-E2EStep "ok" "$edition $($facts.build), Windows Sandbox $(if ($facts.sandboxVersion) { $facts.sandboxVersion } else { '?' })"
foreach ($w in Get-E2EHostWarnings $facts) { Write-E2ELine "  $w" "Yellow" }

# kompou.exe: -Kompou, the zip's, or a build of the repository.
if (-not $Kompou) {
    $arch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "x64" }
    foreach ($candidate in @((Join-Path $RootDir "kompou.exe"), (Join-Path $RootDir "build\$arch\src\Release\kompou.exe"))) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { $Kompou = $candidate; break }
    }
}
if (-not $Kompou -or -not (Test-Path -LiteralPath $Kompou -PathType Leaf)) {
    Write-E2EProblem (Get-E2EText "kompou.what") (Get-E2EText "kompou.fix")
    Exit-E2E 2
}
$Kompou = (Resolve-Path -LiteralPath $Kompou).Path

# The input: .msi files, scenarios, or nothing (the examples).
$msiInputs = @($Msi | Where-Object { $_ })
$scenarioInputs = @($Scenario | Where-Object { $_ })
foreach ($p in @($Path | Where-Object { $_ })) {
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { Write-E2EProblem (Get-E2EText "input.what" $p) ""; Exit-E2E 2 }
    switch -regex ($p) {
        '\.msi$' { $msiInputs += $p }
        '\.json$' { $scenarioInputs += $p }
        default { Write-E2EProblem (Get-E2EText "input.kind" $p) ""; Exit-E2E 2 }
    }
}
$given = ($msiInputs.Count + $scenarioInputs.Count) -gt 0

# The run folder.
$runsDir = if ($OutDir) { $OutDir } else { Join-Path $env:LOCALAPPDATA "kompou-e2e\runs" }
New-Item -ItemType Directory -Force -Path $runsDir | Out-Null
$old = @(Get-ChildItem -LiteralPath $runsDir -Directory | Sort-Object Name)
if ($old.Count -ge $KeepRuns) { $old | Select-Object -First ($old.Count - $KeepRuns + 1) | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue }
$runDir = Join-Path $runsDir (Get-Date -Format "yyyyMMdd-HHmmss")
$inDir = Join-Path $runDir "in"
$outDir = Join-Path $runDir "out"
New-Item -ItemType Directory -Force -Path $inDir, $outDir | Out-Null
$runDir = Resolve-E2ERealPath $runDir
$inDir = Join-Path $runDir "in"; $outDir = Join-Path $runDir "out"

# 2. The packages and scenarios
Write-E2EStep 2 $total (Get-E2EText "step.prepare")
$scenarios = @()
$copied = @{}   # full path of a package -> its name in in\
$copiedFiles = @{}   # name in in\ -> full path of a scenario's file or folder
function Add-Package([string] $full) {
    if ($copied.ContainsKey($full)) { return $copied[$full] }
    $name = Split-Path -Leaf $full
    $n = 1
    while ($copied.Values -contains $name) { $n++; $name = [IO.Path]::GetFileNameWithoutExtension($full) + "-$n.msi" }
    Copy-Item -LiteralPath $full -Destination (Join-Path $inDir $name)
    # External cabinets next to the package.
    Get-ChildItem -LiteralPath (Split-Path -Parent $full) -Filter *.cab -File -ErrorAction SilentlyContinue |
        ForEach-Object { if (-not (Test-Path -LiteralPath (Join-Path $inDir $_.Name))) { Copy-Item -LiteralPath $_.FullName -Destination $inDir } }
    $copied[$full] = $name
    return $name
}
function Add-Scenario($scenario, [string] $baseDir, [string] $label) {
    $find = { param($name) $p = Join-Path $baseDir $name; if (Test-Path -LiteralPath $p -PathType Leaf) { (Resolve-Path -LiteralPath $p).Path } else { $built = Join-Path $inDir $name; if (Test-Path -LiteralPath $built -PathType Leaf) { $built } else { $null } } }.GetNewClosure()
    $problems = @(Test-E2EScenario $scenario $baseDir $find)
    if ($problems) {
        Complete-E2EStep "failed"
        Write-E2EProblem (Get-E2EText "scenario.what" $label) (Get-E2EText "scenario.fix")
        foreach ($p in $problems) { Write-E2ELine "    $p" "Red" }
        Exit-E2E 2
    }
    # The scenario's files and folders, into in\ (the sandbox's %KOMPOU_E2E_IN%) under their own names.
    foreach ($f in @($scenario.files)) {
        if (-not $f) { continue }
        $src = (Resolve-Path -LiteralPath (Join-Path $baseDir $f)).Path
        $leaf = Split-Path -Leaf $src
        if ($script:copiedFiles.ContainsKey($leaf)) {
            if ($script:copiedFiles[$leaf] -ne $src) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "files.clash" $leaf $script:copiedFiles[$leaf] $src) ""; Exit-E2E 2 }
            continue
        }
        Copy-Item -LiteralPath $src -Destination (Join-Path $inDir $leaf) -Recurse
        $script:copiedFiles[$leaf] = $src
    }
    foreach ($step in @($scenario.steps)) {
        if ($step.msi) {
            $full = & $find $step.msi
            if ($full -and -not $full.StartsWith($inDir, [StringComparison]::OrdinalIgnoreCase)) { $step.msi = Add-Package $full }
        }
    }
    if (-not $scenario.name) { $scenario | Add-Member -NotePropertyName name -NotePropertyValue ([IO.Path]::GetFileNameWithoutExtension($label)) -Force }
    # Each scenario has its own folder of results.
    $base = $scenario.name; $n = 1
    while (@($script:scenarios | Where-Object { $_.name -eq $scenario.name }).Count) { $n++; $scenario.name = "$base-$n" }
    $script:scenarios += $scenario
}

if ($given) {
    foreach ($s in $scenarioInputs) {
        if (-not (Test-Path -LiteralPath $s -PathType Leaf)) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "input.what" $s) ""; Exit-E2E 2 }
        $full = (Resolve-Path -LiteralPath $s).Path
        $read = Read-E2EScenario $full
        if ($read.problems) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "scenario.what" $s) (Get-E2EText "scenario.fix"); $read.problems | ForEach-Object { Write-E2ELine "    $_" "Red" }; Exit-E2E 2 }
        Add-Scenario $read.scenario (Split-Path -Parent $full) (Split-Path -Leaf $full)
    }
    foreach ($m in $msiInputs) {
        if (-not (Test-Path -LiteralPath $m -PathType Leaf)) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "input.what" $m) ""; Exit-E2E 2 }
        $full = (Resolve-Path -LiteralPath $m).Path
        $name = Add-Package $full
        Add-Scenario (New-E2EMsiScenario $name ([IO.Path]::GetFileNameWithoutExtension($name))) $inDir $name
    }
} else {
    Complete-E2EStep "ok"
    foreach ($example in "hello", "full") {
        Write-E2EStep 2 $total (Get-E2EText "step.build" "examples\$example")
        $def = Join-Path $RootDir "examples\$example\installer.ts"
        $ErrorActionPreference = "Continue"
        $output = & $Kompou build $def -o (Join-Path $inDir "$example.msi") 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = "Stop"
        if ($code -ne 0) { Complete-E2EStep "failed"; Write-E2EProblem (Get-E2EText "build.what" "examples\$example") ""; Write-E2ELine $output; Exit-E2E 2 }
        Complete-E2EStep "ok"
        $read = Read-E2EScenario (Join-Path $PSScriptRoot "scenarios\$example.json")
        Add-Scenario $read.scenario $inDir "$example.json"
    }
}
if ($given) { Complete-E2EStep "ok" "$(@($scenarios).Count) scenario(s), $($copied.Count) .msi" }

$networkingOn = [bool]$Networking -or [bool](@($scenarios | Where-Object { $_.networking }).Count)
$run = [ordered]@{
    format = "kompou-sandbox-run/1"
    keepOpen = $KeepOpen
    keepSmartAppControl = [bool]$KeepSmartAppControl
    scenarios = $scenarios
}
Write-E2EFile (Join-Path $inDir "run.json") ($run | ConvertTo-Json -Depth 20)

# 3. The sandbox
Write-E2EStep 3 $total (Get-E2EText "step.start")
$mapped = @(
    [pscustomobject]@{ HostFolder = $inDir; SandboxFolder = "C:\kompou-e2e\in"; ReadOnly = $true },
    [pscustomobject]@{ HostFolder = (Resolve-E2ERealPath (Join-Path $PSScriptRoot "guest")); SandboxFolder = "C:\kompou-e2e\guest"; ReadOnly = $true },
    [pscustomobject]@{ HostFolder = (Resolve-E2ERealPath (Split-Path -Parent $Kompou)); SandboxFolder = "C:\kompou-e2e\kompou"; ReadOnly = $true },
    [pscustomobject]@{ HostFolder = $outDir; SandboxFolder = "C:\kompou-e2e\out"; ReadOnly = $false }
)
$wsbPath = Join-Path $runDir "run.wsb"
Write-E2EFile $wsbPath (New-E2EWsb $mapped "powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\kompou-e2e\guest\Run-Scenario.ps1" $networkingOn)
$startWatch = [Diagnostics.Stopwatch]::StartNew()
Start-E2ESandbox $wsbPath
# Until the result is read, an error here or Ctrl+C closes the sandbox (unless -KeepOpen always).
$watched = $false
try {
    $progressFile = Join-Path $outDir "progress.jsonl"
    $doneFile = Join-Path $outDir "done"
    while (-not (Test-Path -LiteralPath $progressFile) -and -not (Test-Path -LiteralPath $doneFile)) {
        if ($startWatch.Elapsed.TotalMinutes -ge 5) {
            Complete-E2EStep "failed"
            Write-E2EProblem (Get-E2EText "nostart.what") (Get-E2EText "nostart.fix")
            Write-E2ELine "  $(Get-E2EText 'results') $runDir"
            Exit-E2E 2
        }
        Start-Sleep -Milliseconds 500
    }
    Complete-E2EStep "ok" ("{0:N0} s" -f $startWatch.Elapsed.TotalSeconds)

    # 4. The scenarios, as the guest reports them.
    Write-E2ELine "[4/$total] $(Get-E2EText 'step.run')"
    $seen = 0
    $deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    $timedOut = $false
    while ($true) {
        $lines = @()
        if (Test-Path -LiteralPath $progressFile) {
            # Shared for writing, as the sandbox appends to it meanwhile; a last line without its newline
            # is still being written and waits for the next round.
            try {
                $fs = New-Object IO.FileStream $progressFile, ([IO.FileMode]::Open), ([IO.FileAccess]::Read), ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
                try { $text = (New-Object IO.StreamReader $fs, ([Text.Encoding]::UTF8)).ReadToEnd() } finally { $fs.Dispose() }
                $lines = @($text -split "`n")
                $lines = @(if ($lines.Count -gt 1) { $lines[0..($lines.Count - 2)] })
            } catch { $lines = @() }
        }
        for (; $seen -lt $lines.Count; $seen++) {
            $line = $lines[$seen]
            if (-not $line) { continue }
            try { $e = $line | ConvertFrom-Json } catch { continue }
            switch ($e.event) {
                "scenario" { Write-E2ELine "      $($e.scenario)" "Cyan" }
                "step" {
                    $label = "        $($e.step)/$($e.of) $($e.action)$(if ($e.msi) { " $($e.msi)" }) "
                    Write-E2ELabel $label 44
                }
                "stepResult" {
                    # An NTSTATUS such as 0xC0000135 (a program that did not start) in hexadecimal.
                    $code = if ($null -ne $e.exitCode -and ([long] $e.exitCode -lt 0 -or [long] $e.exitCode -gt 0xFFFF)) { "0x{0:X8}" -f ([long] $e.exitCode -band 0xFFFFFFFFL) } else { $e.exitCode }
                    $detail = "exit $code, $($e.checked) checked, $($e.seconds) s"
                    if ($e.passed) { Complete-E2EStep "ok" $detail } else {
                        Complete-E2EStep "failed" $detail
                        foreach ($p in @($e.problems)) { Write-E2ELine "            $p" "Red" }
                    }
                    # Smart App Control makes msiexec /i wait 120 s; a step that long suggests it is still on.
                    if ($e.action -in @("install", "upgrade", "downgrade") -and $e.seconds -gt 100) {
                        Write-E2ELine "            $(Get-E2EText 'slow' $e.seconds)" "Yellow"
                    }
                }
                "precondition" { Write-E2ELine "            $(Get-E2EText 'precondition' $e.problem)" "Yellow" }
                "leftovers" {
                    $label = "        $(Get-E2EText 'left') "
                    Write-E2ELabel $label 44
                    if ($e.count -eq 0) { Complete-E2EStep "ok" (Get-E2EText "none") } else {
                        Complete-E2EStep "warning" "$($e.count)"
                        foreach ($l in @($e.leftovers)) { Write-E2ELine "            $l" "Yellow" }
                        if ($e.count -gt @($e.leftovers).Count) { Write-E2ELine "            ..." "Yellow" }
                    }
                }
            }
        }
        if (Test-Path -LiteralPath $doneFile) { break }
        if ((Get-Date) -gt $deadline) { $timedOut = $true; break }
        Start-Sleep -Milliseconds 500
    }
    $watched = $true
} finally {
    if (-not $watched -and $KeepOpen -ne "always") { Stop-E2ESandbox }
}

# 5. The result
$resultFile = Join-Path $outDir "result.json"
$result = $null
if (Test-Path -LiteralPath $resultFile) { $result = Get-Content -LiteralPath $resultFile -Raw -Encoding UTF8 | ConvertFrom-Json }
$envFile = Join-Path $outDir "environment.json"
if (Test-Path -LiteralPath $envFile) {
    $guestEnv = Get-Content -LiteralPath $envFile -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($guestEnv.smartAppControlTurnedOff) { Write-E2ELine "      $(Get-E2EText 'sac')" "DarkGray" }
}
$exitCode = 0
if ($timedOut) { Write-E2EProblem (Get-E2EText "timeout" $TimeoutMinutes) ""; $exitCode = 1 }
elseif (-not $result) { $exitCode = 2 }
elseif ($result.environmentProblem) { Write-E2EProblem (Get-E2EText "env.problem" $result.environmentProblem) ""; $exitCode = 2 }
elseif ($result.error) { Write-E2EProblem (Get-E2EText "guest.error") ""; Write-E2ELine $result.error "Red"; $exitCode = 2 }
elseif ($result.preconditionProblem) { Write-E2EProblem (Get-E2EText "precondition" $result.preconditionProblem) ""; $exitCode = 2 }
elseif (-not $result.passed) { $exitCode = 1 }

# 6. Closing
$stayOpen = ($KeepOpen -eq "always") -or ($KeepOpen -eq "onFailure" -and $exitCode -ne 0)
Write-E2EStep 5 $total (Get-E2EText "step.close")
if ($stayOpen) { Complete-E2EStep "skipped"; Write-E2ELine "  $(Get-E2EText 'keptopen')" }
else {
    if (-not (Wait-E2ESandboxExit 60)) { Stop-E2ESandbox; [void](Wait-E2ESandboxExit 30) }
    Complete-E2EStep "ok"
}

$scenarioCount = @($scenarios).Count
$stepCount = 0; foreach ($s in $scenarios) { $stepCount += @($s.steps).Count }
$verdict = if ($exitCode -eq 0) { Get-E2EText "passed" } else { Get-E2EText "failed" }
Write-Host ""
Write-E2ELine "$verdict  $scenarioCount scenario(s), $stepCount step(s)   $(Get-E2EText 'results') $runDir" $(if ($exitCode -eq 0) { "Green" } else { "Red" })
if (-not $NoPrompt -and [Environment]::UserInteractive) {
    if (Read-E2EYesNo (Get-E2EText "open") $true) { Start-Process explorer.exe -ArgumentList "`"$runDir`"" }
}
Exit-E2E $exitCode

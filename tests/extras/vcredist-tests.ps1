<#
Tests of extras\vcredist (ctest extras.vcredist), without a sandbox and without administrator
rights: the knowledge has a source for every fact, the PE reader and the dependency finder give the
expected results for the demo programs (tests/fixtures/vcrt-demo) and for made-up programs of every
architecture.

  powershell -ExecutionPolicy Bypass -File tests\extras\vcredist-tests.ps1 -Kompou kompou.exe -Bin <folder of vcrt-demo-*.exe> -Out <work folder>

Prints "PASS"/"FAIL" per check and "all checks passed" at the end; exit code 1 when one fails.
Saved as UTF-8 with a BOM.
#>
param(
    [Parameter(Mandatory = $true)] [string] $Kompou,
    [Parameter(Mandatory = $true)] [string] $Bin,
    [Parameter(Mandatory = $true)] [string] $Out
)
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$VcDir = Join-Path $Root "extras\vcredist"
$env:KOMPOU_E2E_ENGLISH = "1"
$failures = 0
function Check([bool] $ok, [string] $what) {
    if ($ok) { Write-Host "PASS  $what" } else { Write-Host "FAIL  $what"; $script:failures++ }
}
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path -LiteralPath $Out).Path
$Bin = (Resolve-Path -LiteralPath $Bin).Path
$Kompou = (Resolve-Path -LiteralPath $Kompou).Path
Import-Module (Join-Path $VcDir "scripts\VcRuntime.psm1") -Force
$k = Get-VcKnowledge

# 1. The knowledge: every fact has a known source with a date, every text both languages.
$sourceNames = @($k.sources.PSObject.Properties.Name)
foreach ($s in $k.sources.PSObject.Properties) { Check ($s.Value.checkedOn -match '^\d{4}-\d{2}-\d{2}$') "knowledge: source $($s.Name) has a date" }
$withSource = @()
foreach ($p in $k.packages.PSObject.Properties) { $withSource += [pscustomobject]@{ what = "package $($p.Name)"; source = $p.Value.source } }
foreach ($f in $k.facts) { $withSource += [pscustomobject]@{ what = "fact $($f.id)"; source = $f.source } }
foreach ($c in $k.exitCodes.PSObject.Properties) { $withSource += [pscustomobject]@{ what = "exit code $($c.Name)"; source = $c.Value.source } }
foreach ($t in $k.toolsets) { $withSource += [pscustomobject]@{ what = "toolset $($t.from)"; source = $t.source } }
$withSource += [pscustomobject]@{ what = "registry"; source = $k.registry.source }
$withSource += [pscustomobject]@{ what = "dlls"; source = $k.dllsSource }
$unsourced = @($withSource | Where-Object { $_.source -notin $sourceNames } | ForEach-Object { $_.what })
Check ($unsourced.Count -eq 0) "knowledge: every package, fact, exit code and toolset names a source$(if ($unsourced) { ' (not: ' + ($unsourced -join ', ') + ')' })"
$untranslated = @()
foreach ($f in $k.facts) { if (-not $f.en -or -not $f.ja) { $untranslated += "fact $($f.id)" } }
foreach ($r in $k.recommendations) { if (-not $r.en -or -not $r.ja) { $untranslated += "recommendation $($r.when)" } }
foreach ($s in $k.strategies.PSObject.Properties) {
    foreach ($field in "title", "what", "good", "watch", "suits") { if (-not $s.Value.en.$field -or -not $s.Value.ja.$field) { $untranslated += "strategy $($s.Name).$field" } }
}
foreach ($c in $k.exitCodes.PSObject.Properties) { if (-not $c.Value.en -or -not $c.Value.ja) { $untranslated += "exit code $($c.Name)" } }
Check ($untranslated.Count -eq 0) "knowledge: every text is in English and Japanese$(if ($untranslated) { ' (not: ' + ($untranslated -join ', ') + ')' })"
Check ((@($k.recommendations.when) | Sort-Object) -join "," -eq "appLocal,debug,none,perMachine,perUser,unknown") "knowledge: a recommendation for each case"
foreach ($a in "x64", "x86", "arm64") {
    $p = $k.packages.$a
    Check ($p.url -eq "https://aka.ms/vc14/vc_redist.$a.exe" -and $p.file -eq "vc_redist.$a.exe" -and $p.registryKey -eq "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\$a") "knowledge: package $a has the fixed link, the file name and the registry key"
}
$names = @($k.dlls.name) + @($k.dlls.debug)
Check (@($names | Select-Object -Unique).Count -eq $names.Count) "knowledge: DLL and debug DLL names are unique"

# 2. A made-up PE file: headers, one section with the import and the delay-load tables.
function New-TestPe([string] $Path, [int] $Machine, [string[]] $Imports = @(), [string[]] $Delay = @(), [int] $Linker = 14, [int] $LinkerMinor = 44, [switch] $Dll, [switch] $OldDelay) {
    $plus = $Machine -ne 0x14C
    $optSize = if ($plus) { 240 } else { 224 }
    $buf = New-Object byte[] 0x400
    $w16 = { param($o, $v) [BitConverter]::GetBytes([uint16] $v).CopyTo($buf, $o) }
    $w32 = { param($o, $v) [BitConverter]::GetBytes([uint32] $v).CopyTo($buf, $o) }
    $buf[0] = 0x4D; $buf[1] = 0x5A
    & $w32 0x3C 0x40
    & $w32 0x40 0x00004550
    & $w16 0x44 $Machine
    & $w16 0x46 1
    & $w16 0x54 $optSize
    & $w16 0x56 $(if ($Dll) { 0x2022 } else { 0x0022 })
    $opt = 0x58
    & $w16 $opt $(if ($plus) { 0x20B } else { 0x10B })
    $buf[$opt + 2] = $Linker; $buf[$opt + 3] = $LinkerMinor
    $imageBase = 0x400000
    if ($plus) { [BitConverter]::GetBytes([uint64] $imageBase).CopyTo($buf, $opt + 24) } else { & $w32 ($opt + 28) $imageBase }
    $dirCountAt = if ($plus) { $opt + 108 } else { $opt + 92 }
    & $w32 $dirCountAt 16
    $dirs = $dirCountAt + 4
    $sec = $opt + $optSize
    [Text.Encoding]::ASCII.GetBytes(".idata").CopyTo($buf, $sec)
    & $w32 ($sec + 8) 0x200; & $w32 ($sec + 12) 0x1000; & $w32 ($sec + 16) 0x200; & $w32 ($sec + 20) 0x200
    # Section contents at file offset 0x200 = RVA 0x1000.
    $importAt = 0x1000; $delayAt = $importAt + 20 * ($Imports.Count + 1); $namesAt = $delayAt + 32 * ($Delay.Count + 1)
    $nameRva = $namesAt
    $toFile = { param($rva) $rva - 0x1000 + 0x200 }
    for ($i = 0; $i -lt $Imports.Count; $i++) {
        & $w32 ((& $toFile $importAt) + 20 * $i + 12) $nameRva
        $b = [Text.Encoding]::ASCII.GetBytes($Imports[$i]); $b.CopyTo($buf, (& $toFile $nameRva)); $nameRva += $b.Length + 1
    }
    for ($i = 0; $i -lt $Delay.Count; $i++) {
        $o = (& $toFile $delayAt) + 32 * $i
        if ($OldDelay) { & $w32 $o 0; & $w32 ($o + 4) ($nameRva + $imageBase) } else { & $w32 $o 1; & $w32 ($o + 4) $nameRva }
        $b = [Text.Encoding]::ASCII.GetBytes($Delay[$i]); $b.CopyTo($buf, (& $toFile $nameRva)); $nameRva += $b.Length + 1
    }
    if ($Imports.Count) { & $w32 ($dirs + 8) $importAt; & $w32 ($dirs + 12) (20 * ($Imports.Count + 1)) }
    if ($Delay.Count) { & $w32 ($dirs + 8 * 13) $delayAt; & $w32 ($dirs + 8 * 13 + 4) (32 * ($Delay.Count + 1)) }
    [IO.File]::WriteAllBytes($Path, $buf)
    return Get-Item -LiteralPath $Path
}

# 3. The PE reader.
$md = Read-VcPeFile (Join-Path $Bin "vcrt-demo-md.exe")
Check ($md.imports -contains "vcruntime140.dll" -and $md.imports -contains "msvcp140.dll") "pe: vcrt-demo-md.exe imports vcruntime140.dll and msvcp140.dll"
Check ($md.delayImports -contains "version.dll" -and $md.imports -notcontains "version.dll") "pe: vcrt-demo-md.exe delay-loads version.dll"
Check ($md.linker -match '^14\.\d{2}$' -and -not $md.isDll) "pe: vcrt-demo-md.exe is a program linked by 14.xx ($($md.linker))"
$mt = Read-VcPeFile (Join-Path $Bin "vcrt-demo-mt.exe")
Check (-not ($mt.imports | Where-Object { $_ -like "vcruntime*" -or $_ -like "msvcp*" })) "pe: vcrt-demo-mt.exe imports no runtime DLL"
Check ($null -eq (Read-VcPeFile (Join-Path $VcDir "knowledge\vcredist.json"))) "pe: a JSON file is not a PE file"
$synthetic = Join-Path $Out "pe"
New-Item -ItemType Directory -Force -Path $synthetic | Out-Null
$arm = Read-VcPeFile (New-TestPe (Join-Path $synthetic "arm64.exe") 0xAA64 @("KERNEL32.dll", "VCRUNTIME140.dll") @("MSVCP140.dll")).FullName
Check ($arm.arch -eq "arm64" -and $arm.linker -eq "14.44" -and ($arm.imports -join ",") -eq "kernel32.dll,vcruntime140.dll" -and ($arm.delayImports -join ",") -eq "msvcp140.dll") "pe: a made-up ARM64 program (names in lower case, delay-loaded msvcp140.dll)"
$x86 = Read-VcPeFile (New-TestPe (Join-Path $synthetic "old.dll") 0x14C @("vcruntime140.dll") @("vcomp140.dll") -Dll -OldDelay -Linker 14 -LinkerMinor 29).FullName
Check ($x86.arch -eq "x86" -and $x86.isDll -and $x86.linker -eq "14.29" -and ($x86.delayImports -join ",") -eq "vcomp140.dll") "pe: a made-up x86 DLL with an old-style (address) delay-load table"

# 4. The dependencies.
$r = Get-VcRuntimeDependency @(Get-Item (Join-Path $Bin "vcrt-demo-md.exe")) $Bin
Check (($r.needed -join ",") -match '^msvcp140\.dll,vcruntime140\.dll' -and ($r.libraries -join ",") -eq "CRT") "deps: /MD needs msvcp140.dll and vcruntime140.dll (CRT): $($r.needed -join ', ')"
Check (@($r.packages).Count -eq 1 -and $r.packages[0].arch -eq $md.arch -and $r.packages[0].minVersion -eq $md.linker -and $r.packages[0].file -eq "vc_redist.$($md.arch).exe") "deps: /MD needs vc_redist.$($md.arch).exe $($md.linker) or later"
Check ($r.recommendation.when -eq "unknown" -and ($r.recommendation.strategies -join ",") -eq "prerequisite-check,layout,app-local,static") "deps: files alone get both kinds of recommendation"
Check (@($r.os | Where-Object { $_ -like "api-ms-win-crt-*" }).Count -gt 0) "deps: the Universal CRT is reported as part of Windows"
$r = Get-VcRuntimeDependency @(Get-Item (Join-Path $Bin "vcrt-demo-mt.exe")) $Bin
Check ($r.recommendation.when -eq "none" -and @($r.packages).Count -eq 0) "deps: /MT needs nothing"
$r = Get-VcRuntimeDependency @(Get-Item (Join-Path $Bin "vcrt-demo-omp.exe")) $Bin "perMachine"
Check ($r.needed -contains "vcomp140.dll" -and ($r.libraries -join ",") -eq "CRT,OpenMP" -and ($r.recommendation.strategies -join ",") -eq "prerequisite-check,layout,deploy") "deps: OpenMP needs vcomp140.dll; per-machine gets the prerequisite check, the setup folder and deployment tools"
$r = Get-VcRuntimeDependency @(Get-Item (Join-Path $Bin "vcrt-demo-debug.exe")) $Bin "perUser"
Check ($r.recommendation.when -eq "debug" -and @($r.debug.dll) -contains "vcruntime140d.dll" -and @($r.debug.dll) -contains "ucrtbased.dll") "deps: /MDd is an error (vcruntime140d.dll, ucrtbased.dll)"
$mixed = Join-Path $Out "mixed"
New-Item -ItemType Directory -Force -Path (Join-Path $mixed "sub") | Out-Null
[void] (New-TestPe (Join-Path $mixed "app.exe") 0x8664 @("vcruntime140.dll", "msvcp140.dll", "helper.dll") -LinkerMinor 38)
[void] (New-TestPe (Join-Path $mixed "sub\helper.dll") 0x8664 @("vcruntime140.dll") -Dll -LinkerMinor 44)
[void] (New-TestPe (Join-Path $mixed "tool32.exe") 0x14C @("vcruntime140.dll") -LinkerMinor 30)
[void] (New-TestPe (Join-Path $mixed "vcruntime140.dll") 0x8664 @("kernel32.dll") -Dll -LinkerMinor 52)
Set-Content -LiteralPath (Join-Path $mixed "readme.dll") -Value "not a PE file"
$r = Get-VcRuntimeDependency @(Get-VcPeFiles $mixed) $mixed "perUser"
Check ((@($r.packages.arch) -join ",") -eq "x64,x86" -and $r.minVersion -eq "14.44") "deps: two architectures need two packages; the minimum is the newest linker of the files needing the runtime (14.44, not the bundled DLL's 14.52)"
Check ((@($r.bundled) -join ",") -eq "vcruntime140.dll" -and (@($r.missingLocally) -join ",") -eq "msvcp140.dll") "deps: a runtime DLL in the folder is app-local; a needed one missing there is reported"
$app = $r.files | Where-Object { $_.path -eq "app.exe" }
Check ((@($app.internal) -join ",") -eq "helper.dll" -and @($r.files | Where-Object { $_.path -eq "sub\helper.dll" }).Count -eq 1) "deps: a DLL of the payload (in a subfolder) is internal, not a runtime dependency"
Check ($r.notPe -eq 1 -and ($r.recommendation.strategies -join ",") -eq "app-local,static") "deps: a non-PE file is skipped; per-user gets app-local DLLs and static linking"

# 5. Find-VcRuntimeDependency.ps1, as find-dependency.bat runs it.
$find = Join-Path $VcDir "scripts\Find-VcRuntimeDependency.ps1"
function Invoke-Find([string[]] $arguments) {
    $ErrorActionPreference = "Continue"
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $find @arguments 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    return [pscustomobject]@{ code = $code; text = $text }
}
$json = Join-Path $Out "md.json"
$f = Invoke-Find @((Join-Path $Bin "vcrt-demo-md.exe"), "-Json", $json)
$j = Get-Content -LiteralPath $json -Raw -Encoding UTF8 | ConvertFrom-Json
Check ($f.code -eq 0 -and $f.text -match "vc_redist\.$($md.arch)\.exe\), $([regex]::Escape($md.linker)) or later" -and $j.format -eq "kompou-vcrt-deps/1") "find: /MD shows the package and the version, and writes kompou-vcrt-deps/1"
$f = Invoke-Find @((Join-Path $Bin "vcrt-demo-debug.exe"))
Check ($f.code -eq 1 -and $f.text -match "ERROR: vcrt-demo-debug\.exe needs debug DLLs") "find: /MDd exits with 1 and says why"
$f = Invoke-Find @($mixed, "-Scope", "perUser")
Check ($f.code -eq 0 -and $f.text -match "In the folder\s+vcruntime140\.dll" -and $f.text -match "Missing\s+msvcp140\.dll") "find: a folder shows the app-local DLLs and the missing one"
$f = Invoke-Find @((Join-Path $Out "nothing-here"))
Check ($f.code -eq 2 -and $f.text -match "not found") "find: a missing path exits with 2"
$f = Invoke-Find @()
Check ($f.code -eq 2 -and $f.text -match "Drop programs") "find: no path shows the usage"

# 6. templates\vcruntime.ts says what the knowledge says.
$ts = [IO.File]::ReadAllText((Join-Path $VcDir "templates\vcruntime.ts"))
foreach ($a in "x64", "x86", "arm64") {
    $p = $k.packages.$a
    $line = "  ${a}: { url: ""$($p.url)"", file: ""$($p.file)"", registryKey: ""$($p.registryKey.Replace('\', '\\'))"" },"
    Check ($ts.Contains($line)) "vcruntime.ts: the package $a is the knowledge's"
}
Check ($ts -match "knowledge checked on $([regex]::Escape($k.checkedOn))") "vcruntime.ts: names the date of the knowledge ($($k.checkedOn))"
Check ($ts -match 'name: "Version", win64: false' -and $k.registry.values.version -eq "Version" -and $k.registry.view -eq 32) "vcruntime.ts: reads the Version value in the 32-bit view"

# kompou with its output and exit code, through cmd.exe so that PowerShell does not wrap error lines.
function Invoke-Kompou([string[]] $arguments) {
    $line = (@($Kompou) + $arguments | ForEach-Object { """$_""" }) -join " "
    $text = cmd.exe /d /c """$line 2>&1""" | Out-String
    return $text, $LASTEXITCODE
}

# 7. The demo products build with ICE validation, with the tables the knowledge expects.
$arch = $md.arch
$env:VCRT_DEMO_ARCH = $arch
$env:VCRT_DEMO_BIN = $Bin
$env:VCRT_DEMO_MIN_VERSION = $md.linker
# The app-local DLLs: from Visual Studio when it is there, otherwise made-up ones of the same names.
$tools = Get-VcToolsRedist
$crt = if ($tools) { Get-VcLibraryFolder $tools.root $arch "CRT" }
if (-not $crt) {
    $crt = Join-Path $Out "crt"
    New-Item -ItemType Directory -Force -Path $crt | Out-Null
    foreach ($d in "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll") { [void] (New-TestPe (Join-Path $crt $d) 0x8664 -Dll) }
}
$env:VCRT_DEMO_REDIST = $crt
function Build-Demo([string] $name) {
    $msi = Join-Path $Out "$name.msi"
    $tables = Join-Path $Out "$name.tables.json"
    $text, $code = Invoke-Kompou @("build", (Join-Path $VcDir "demo\$name.ts"), "-o", $msi, "--validate", "--dump-tables", $tables)
    $ok = $code -eq 0 -and $text -match "0 error\(s\), 0 warning\(s\)"
    Check $ok "demo: $name.ts builds ($arch) with no ICE error or warning$(if (-not $ok) { ': ' + $text.Trim() })"
    if (-not $ok) { return $null }
    return (Get-Content -LiteralPath $tables -Raw -Encoding UTF8 | ConvertFrom-Json).tables
}
$t = Build-Demo "prerequisite-check"
if ($t) {
    $prop = "VCRT_$($arch.ToUpper())_VERSION"
    $loc = @($t.RegLocator.rows)
    Check ($loc.Count -eq 1 -and $loc[0].Root -eq 2 -and $loc[0].Key -eq $k.packages.$arch.registryKey -and $loc[0].Name -eq "Version" -and $loc[0].Type -eq 2) "demo: AppSearch reads HKLM\$($k.packages.$arch.registryKey) Version in the 32-bit view (RegLocator Type 2)"
    Check (@($t.AppSearch.rows | Where-Object { $_.Property -eq $prop }).Count -eq 1) "demo: AppSearch sets $prop"
    $conds = @($t.LaunchCondition.rows)
    $missing = $conds | Where-Object { $_.Condition -eq "Installed OR $prop" }
    $old = $conds | Where-Object { $_.Condition -eq "Installed OR NOT $prop OR $prop >= ""v$($md.linker)""" }
    Check ($missing -and $missing.Description.Contains($k.packages.$arch.url)) "demo: a launch condition stops when the runtime is missing, with the link $($k.packages.$arch.url)"
    Check ($old -and $old.Description.Contains("version $($md.linker) or later")) "demo: a launch condition stops when the runtime is older than $($md.linker)"
}
$t = Build-Demo "app-local"
if ($t) {
    $dlls = if ($arch -eq "x86") { @("msvcp140.dll", "vcruntime140.dll") } else { @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll") }
    $files = @($t.File.rows | Where-Object { $_.FileName -match '\|?(\w+\.dll)$' } | ForEach-Object { ($_.FileName -split '\|')[-1].ToLowerInvariant() } | Sort-Object)
    Check (($files -join ",") -eq ($dlls -join ",")) "demo: app-local installs $($dlls -join ', ')"
    $comps = @($t.Component.rows | Where-Object { $_.Component -like "VcRuntime_*" })
    Check ($comps.Count -eq $dlls.Count -and @($comps | Where-Object { $_.KeyPath -ne $_.Component -or $_.Directory_ -ne "INSTALLFOLDER" }).Count -eq 0) "demo: one component per DLL, in the program's folder, the DLL its key path"
    Check (@($t.Property.rows | Where-Object { $_.Property -eq "ALLUSERS" -and $_.Value -eq "2" }).Count -eq 1) "demo: app-local is a per-user package"
}
[void] (Build-Demo "static")
[void] (Build-Demo "missing-check")
# A wrong minVersion stops the build with what to write instead.
$bad = Join-Path $Out "bad"
New-Item -ItemType Directory -Force -Path $bad | Out-Null
$templ = (Join-Path $VcDir "templates\vcruntime").Replace("\", "/")
[IO.File]::WriteAllText((Join-Path $bad "installer.ts"), @"
import { defineProduct } from "kompou";
import { vcRuntimeCheck } from "$templ";
const vc = vcRuntimeCheck({ arch: "x64", minVersion: "14.4" as any });
export default defineProduct({
  product: { name: "Bad", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2B5D7E91-4C3A-4F68-9E12-7A0B6C3D8F45}" },
  searches: { ...vc.searches }, launchConditions: [...vc.launchConditions],
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Bad" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "installer.ts" } },
});
"@)
$text, $code = Invoke-Kompou @("build", (Join-Path $bad "installer.ts"), "-o", (Join-Path $bad "bad.msi"))
Check ($code -ne 0 -and $text -match 'minVersion must look like "14\.44"') "vcruntime.ts: minVersion ""14.4"" stops the build with the expected form"

# 8. Find-VcRuntimeDependency.ps1 with a .msi: the files come out with kompou import, the scope from kompou inspect.
$json = Join-Path $Out "msi.json"
$prereqMsi = Join-Path $Out "prerequisite-check.msi"
$f = Invoke-Find @($prereqMsi, "-Kompou", $Kompou, "-Json", $json)
$j = if (Test-Path -LiteralPath $json) { Get-Content -LiteralPath $json -Raw -Encoding UTF8 | ConvertFrom-Json }
Check ($f.code -eq 0 -and $j.scope -eq "perMachine" -and $j.recommendation.when -eq "perMachine" -and (@($j.packages.file) -join ",") -eq "vc_redist.$arch.exe") "find: a per-machine .msi with a /MD program gets the prerequisite check, vc_redist.$arch.exe"
$json = Join-Path $Out "msi-applocal.json"
$f = Invoke-Find @((Join-Path $Out "app-local.msi"), "-Kompou", $Kompou, "-Json", $json)
$j = if (Test-Path -LiteralPath $json) { Get-Content -LiteralPath $json -Raw -Encoding UTF8 | ConvertFrom-Json }
Check ($f.code -eq 0 -and $j.scope -eq "perUser" -and @($j.bundled).Count -ge 2 -and @($j.missingLocally).Count -eq 0 -and $j.recommendation.when -eq "appLocal") "find: the app-local .msi is per-user and has its runtime DLLs: nothing else is needed"

# 9. install.ps1 of the setup folder, with a fake vc_redist and a fake msiexec that return the exit
#    code they are given and write down their arguments.
$layout = Join-Path $Out "layout"
Copy-Item -LiteralPath (Join-Path $VcDir "templates\layout") -Destination $layout -Recurse
$setupFile = Join-Path $layout "setup.json"
$setup = Get-Content -LiteralPath $setupFile -Raw -Encoding UTF8 | ConvertFrom-Json
Check ((@($setup.successCodes) -join ",") -eq "0,1638" -and (@($setup.restartCodes) -join ",") -eq "3010" -and $setup.url -eq $k.packages.x64.url -and $setup.registryKey -eq $k.packages.x64.registryKey) "layout: setup.json takes its codes, link and key from the knowledge"
$fake = Join-Path $Out "fake"
New-Item -ItemType Directory -Force -Path $fake | Out-Null
$fakeRedist = Join-Path $fake "vc_redist.cmd"
$fakeMsiexec = Join-Path $fake "msiexec.cmd"
[IO.File]::WriteAllText($fakeRedist, "@echo %* > ""%~dp0redist-args.txt""`r`n@exit /b %FAKE_REDIST_CODE%`r`n")
[IO.File]::WriteAllText($fakeMsiexec, "@echo %* > ""%~dp0msiexec-args.txt""`r`n@exit /b %FAKE_MSIEXEC_CODE%`r`n")
function Invoke-Layout([int] $redistCode, [int] $msiCode, [string[]] $more = @(), [string] $registryKey = "SOFTWARE\Kompou tests\no runtime here", [string] $redist = $fakeRedist) {
    $s = Get-Content -LiteralPath $setupFile -Raw -Encoding UTF8 | ConvertFrom-Json
    $s.registryKey = $registryKey
    [IO.File]::WriteAllText($setupFile, ($s | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))
    foreach ($f in "redist-args.txt", "msiexec-args.txt") { Remove-Item -LiteralPath (Join-Path $fake $f) -ErrorAction SilentlyContinue }
    $env:FAKE_REDIST_CODE = $redistCode; $env:FAKE_MSIEXEC_CODE = $msiCode
    $ErrorActionPreference = "Continue"
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $layout "install.ps1") -Quiet -NoElevate `
        -RedistPath $redist -MsiexecPath $fakeMsiexec -LogDir (Join-Path $Out "layout-logs") @more 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    $read = { param($f) $p = Join-Path $fake $f; if (Test-Path -LiteralPath $p) { [IO.File]::ReadAllText($p).Trim() } else { $null } }
    return [pscustomobject]@{ code = $code; text = $text; redist = (& $read "redist-args.txt"); msiexec = (& $read "msiexec-args.txt") }
}
# (A value ending in "\" would lose it on the way from this PowerShell 5.1 to the next: not tested.)
$r = Invoke-Layout 0 0 @("-Properties", "INSTALLFOLDER=C:\Demo Apps")
Check ($r.code -eq 0 -and $r.redist -match '^/install /quiet /norestart /log ".*vc_redist\.log"$') "layout: without the runtime, vc_redist runs with /install /quiet /norestart /log"
Check ($r.msiexec -match '^/i ".*\\prerequisite-check\.msi" /qn /l\*v ".*install\.log" INSTALLFOLDER="C:\\Demo Apps"$') "layout: then msiexec /i the .msi /qn with the properties ($($r.msiexec))"
$r = Invoke-Layout 1638 0
Check ($r.code -eq 0 -and $r.msiexec) "layout: vc_redist 1638 (a newer version is installed) goes on; exit 0"
$r = Invoke-Layout 3010 0
Check ($r.code -eq 3010 -and $r.msiexec -and $r.text -match "Restart Windows") "layout: vc_redist 3010 goes on and ends with 3010 and a restart message"
$r = Invoke-Layout 1603 0
Check ($r.code -eq 1603 -and -not $r.msiexec -and $r.text -match "failed with exit code 1603; the product was not installed") "layout: vc_redist 1603 stops before the .msi, with its exit code and log"
$r = Invoke-Layout 0 1603
Check ($r.code -eq 1603 -and $r.text -match "failed with exit code 1603; see .*install\.log") "layout: msiexec 1603 is the exit code, with the log"
$r = Invoke-Layout 0 1602
Check ($r.code -eq 1602 -and $r.text -match "cancelled") "layout: msiexec 1602 is reported as cancelled"
$r = Invoke-Layout 0 0 @("-Uninstall")
Check ($r.code -eq 0 -and -not $r.redist -and $r.msiexec -match '^/x ".*\\prerequisite-check\.msi" /qn') "layout: -Uninstall (uninstall.cmd) removes the product only"
if (Get-VcInstalledRuntime "x64") {
    $r = Invoke-Layout 0 0 @() $k.packages.x64.registryKey
    Check ($r.code -eq 0 -and -not $r.redist -and $r.msiexec -and $r.text -match "is installed: skipped") "layout: an installed runtime of 14.40 or newer skips vc_redist"
} else { Write-Host "SKIP  layout: no x64 VC++ runtime on this PC to skip vc_redist for" }
$r = Invoke-Layout 0 0 @() "SOFTWARE\Kompou tests\no runtime here" (Join-Path $fake "missing.exe")
Check ($r.code -eq 2 -and -not $r.msiexec -and $r.text -match "missing; get it from https://aka\.ms/vc14/") "layout: a missing vc_redist stops with where to get it"
foreach ($f in "install.cmd", "uninstall.cmd") {
    $bat = [IO.File]::ReadAllText((Join-Path $layout $f))
    Check ($bat -match "`r`n" -and $bat -notmatch "[^`r]`n" -and $bat -match 'install\.ps1') "layout: $f has CRLF line ends and runs install.ps1"
}

# 10. New-VcRuntimeTemplate.ps1 (make-template.bat), without questions.
$template = Join-Path $VcDir "scripts\New-VcRuntimeTemplate.ps1"
function Invoke-Template([string[]] $arguments) {
    $ErrorActionPreference = "Continue"
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $template -NoPrompt -Kompou $Kompou @arguments 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    return [pscustomobject]@{ code = $code; text = $text }
}
$t = Invoke-Template @("-Strategy", "prerequisite-check", "-Arch", "x86", "-MinVersion", "14.44", "-Out", (Join-Path $Out "t-check"))
$usage = Join-Path $Out "t-check\vcruntime-usage.ts"
Check ($t.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $Out "t-check\vcruntime.ts")) -and (Test-Path -LiteralPath $usage) -and
    [IO.File]::ReadAllText($usage).Contains('vcRuntimeCheck({ arch: "x86", minVersion: "14.44" })')) "template: prerequisite-check writes vcruntime.ts and the call for x86, 14.44"
$t = Invoke-Template @("-Strategy", "prerequisite-check", (Join-Path $Bin "vcrt-demo-md.exe"), "-Out", (Join-Path $Out "t-check2"))
Check ($t.code -eq 0 -and [IO.File]::ReadAllText((Join-Path $Out "t-check2\vcruntime-usage.ts")).Contains("vcRuntimeCheck({ arch: ""$arch"", minVersion: ""$($md.linker)"" })")) "template: the architecture and the version come from the program"
$t = Invoke-Template @("-Strategy", "prerequisite-check", (Join-Path $Bin "vcrt-demo-debug.exe"), "-Out", (Join-Path $Out "t-debug"))
Check ($t.code -eq 2 -and $t.text -match "debug DLLs") "template: a program with debug DLLs is refused"
$t = Invoke-Template @("-Strategy", "prerequisite-check", "-Arch", "x64", "-MinVersion", "14.4", "-Out", (Join-Path $Out "t-bad"))
Check ($t.code -eq 2 -and $t.text -match "14\.44") "template: -MinVersion 14.4 is refused with the expected form"
$t = Invoke-Template @("-Strategy", "static")
Check ($t.code -eq 0 -and $t.text -match "CMAKE_MSVC_RUNTIME_LIBRARY") "template: static says how to build with /MT"
$t = Invoke-Template @("-Strategy", "deploy", "-Arch", "arm64", "-MinVersion", "14.44", "-Out", (Join-Path $Out "t-deploy"))
$yaml = [IO.File]::ReadAllText((Join-Path $Out "t-deploy\winget-dependencies.yaml"))
Check ($t.code -eq 0 -and $yaml -match "PackageIdentifier: $([regex]::Escape($k.packages.arm64.wingetId))\r\n\s+MinimumVersion: 14\.44" -and $yaml -notmatch "\{\{") "template: deploy writes the winget dependency on $($k.packages.arm64.wingetId)"
$detect = Join-Path $Out "t-deploy\intune-detect-vcruntime.ps1"
$bytes = [IO.File]::ReadAllBytes($detect)
Check ($bytes[0] -eq 0xEF -and [IO.File]::ReadAllText($detect).Contains($k.packages.arm64.registryKey) -and [IO.File]::ReadAllText($detect) -notmatch "\{\{") "template: the Intune detection script has a BOM and the arm64 key"
if (Get-VcInstalledRuntime "x64") {
    $t = Invoke-Template @("-Strategy", "deploy", "-Arch", "x64", "-MinVersion", "14.00", "-Out", (Join-Path $Out "t-deploy64"))
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Out "t-deploy64\intune-detect-vcruntime.ps1") | Out-String
    Check ($LASTEXITCODE -eq 0 -and $text -match "Visual C\+\+ v14 Redistributable \(x64\) v14\.") "template: the detection script finds the installed x64 runtime (exit 0 with output)"
} else { Write-Host "SKIP  template: no x64 VC++ runtime on this PC for the detection script" }
# powershell.exe started from pwsh (ctest under shell: pwsh on GitHub's runners) has PowerShell 7's
# modules first in PSModulePath: a made-up PowerShell 7 Microsoft.PowerShell.Security stands for them.
$ps7 = Join-Path $Out "ps7-modules\Microsoft.PowerShell.Security"
New-Item -ItemType Directory -Force -Path $ps7 | Out-Null
[IO.File]::WriteAllText((Join-Path $ps7 "Microsoft.PowerShell.Security.psd1"), "@{ GUID = 'A94C8C7E-9810-47C0-B8AF-65089C13A35A'; ModuleVersion = '7.0.0.0'; CompatiblePSEditions = @('Core'); PowerShellVersion = '7.0'; CmdletsToExport = 'Get-AuthenticodeSignature' }")
$savedModulePath = $env:PSModulePath
$env:PSModulePath = "$(Split-Path $ps7);$savedModulePath"
try {
    $sigText = & powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "Import-Module '$(Join-Path $VcDir "scripts\VcRuntime.psm1")'; 'signature: [' + (Test-VcRedistSignature '$(Join-Path $ps7 "Microsoft.PowerShell.Security.psd1")') + ']'" 2>&1 | Out-String
} finally { $env:PSModulePath = $savedModulePath }
Check ($sigText -match "signature: \[\w+\]") "VcRuntime.psm1: the signature check works with PowerShell 7's modules first in PSModulePath$(if ($sigText -notmatch 'signature: \[\w+\]') { " ($($sigText.Trim()))" })"
# The setup folder; a file with a valid Microsoft signature stands in for vc_redist: Visual Studio's
# vc_redist (signed in the file) or msiexec.exe (signed in a catalog, which Get-AuthenticodeSignature
# does not see as valid everywhere, e.g. on GitHub's Windows runners).
$standIns = @($(if ($tools) { $tools.vcRedist.Values }) + (Join-Path $env:SystemRoot "System32\msiexec.exe"))
$standIn = $standIns | Where-Object { $_ -and (Test-Path -LiteralPath $_) -and -not (Test-VcRedistSignature $_) } | Select-Object -First 1
if ($standIn) {
    $t = Invoke-Template @("-Strategy", "layout", $prereqMsi, "-Redist", $standIn, "-Out", (Join-Path $Out "t-layout"))
    if ($t.code -ne 0) { Write-Host $t.text }
    $folder = Get-ChildItem -LiteralPath (Join-Path $Out "t-layout") -Directory | Select-Object -First 1
    $s = if ($folder) { Get-Content -LiteralPath (Join-Path $folder.FullName "setup.json") -Raw -Encoding UTF8 | ConvertFrom-Json }
    Check ($t.code -eq 0 -and $folder.Name -eq "Kompou VC++ demo (prerequisite check) 1.0.0" -and $s.msi -eq "prerequisite-check.msi" -and $s.arch -eq $arch -and $s.minVersion -eq $md.linker) "template: layout names the folder after the product and fills setup.json"
    $expectSuccess = @($k.exitCodes.PSObject.Properties | Where-Object { $_.Value.result -eq "success" } | ForEach-Object { [int] $_.Name } | Sort-Object) -join ","
    Check ($s -and (@($s.successCodes) -join ",") -eq $expectSuccess -and (@($s.restartCodes) -join ",") -eq "3010" -and $s.registryKey -eq $k.packages.$arch.registryKey) "template: setup.json takes the exit codes and the key from the knowledge"
    $present = if ($folder) { @("install.cmd", "install.ps1", "uninstall.cmd", "prerequisite-check.msi", "README.txt", "redist\vc_redist.$arch.exe" | Where-Object { Test-Path -LiteralPath (Join-Path $folder.FullName $_) }) } else { @() }
    Check ($present.Count -eq 6 -and [IO.File]::ReadAllText((Join-Path $folder.FullName "README.txt")) -notmatch "\{\{") "template: layout has the scripts, the .msi, README.txt (filled in) and redist\vc_redist.$arch.exe"
    $t = Invoke-Template @("-Strategy", "layout", (Join-Path $Out "missing-check.msi"), "-Redist", $standIn, "-Out", (Join-Path $Out "t-layout2"))
    if ($t.code -ne 0) { Write-Host $t.text }
    Check ($t.code -eq 0 -and $t.text -match "has no prerequisite check") "template: layout warns about a .msi without the prerequisite check"
} else {
    Write-Host "SKIP  template: layout: no file with a valid Microsoft signature to stand in for vc_redist ($(($standIns | Where-Object { $_ } | ForEach-Object { "$(Split-Path -Leaf $_): $(Test-VcRedistSignature $_)" }) -join '; '))"
}
# A file that is there: a missing one would stop the script even without its check of the signature.
$t = Invoke-Template @("-Strategy", "layout", $prereqMsi, "-Redist", $Kompou, "-Out", (Join-Path $Out "t-layout3"))
Check ($t.code -eq 2 -and $t.text -match "is not signed by Microsoft") "template: layout refuses a vc_redist without a Microsoft signature"
$t = Invoke-Template @("-Strategy", "layout", $prereqMsi, "-Redist", (Join-Path $Out "nothing.exe"), "-Out", (Join-Path $Out "t-layout4"))
Check ($t.code -eq 2 -and $t.text -match "nothing\.exe was not found") "template: layout says that a vc_redist is missing"
# A folder with a space and a "\" at its end, as cmd.exe passes "C:\my app\" and as a path given to the script.
$spaced = Join-Path $Out "my app"
New-Item -ItemType Directory -Force -Path $spaced | Out-Null
Copy-Item -LiteralPath (Join-Path $Bin "vcrt-demo-md.exe") -Destination $spaced
$text = cmd.exe /d /c "powershell.exe -NoProfile -ExecutionPolicy Bypass -File ""$find"" ""$spaced\"" 2>&1" | Out-String
Check ($LASTEXITCODE -eq 0 -and $text -match "vcrt-demo-md\.exe") "find: a folder with a space and a \ at its end"
$text = cmd.exe /d /c "powershell.exe -NoProfile -ExecutionPolicy Bypass -File ""$find"" ""$spaced\"" -Scope perUser 2>&1" | Out-String
Check ($LASTEXITCODE -eq 2 -and $text -match "not found") "find: arguments that the command line joined to the folder are not found, without an error of PowerShell"
$text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "& '$template' -NoPrompt -Strategy prerequisite-check -Path '$spaced\' -Out '$(Join-Path $Out "t spaced\")'; exit `$LASTEXITCODE" | Out-String
Check ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath (Join-Path $Out "t spaced\vcruntime.ts"))) "template: a folder with a space and a \ at its end$(if ($LASTEXITCODE) { ": $text" })"
# A Japanese product name with the console of a Japanese Windows (code page 932), as when the scripts are started without
# their .bat files, which set 65001. The encoding is set in the process: the console is shared with the other tests.
$jp = Join-Path $Out "jp"
New-Item -ItemType Directory -Force -Path $jp | Out-Null
Copy-Item -LiteralPath (Join-Path $Bin "vcrt-demo-md.exe") -Destination $jp
[IO.File]::WriteAllText((Join-Path $jp "installer.ts"), @"
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "日本語テスト", manufacturer: "Kompou tests", version: "1.0.0", language: 1041, codepage: 932,
             upgradeCode: "{D0A7C1E4-6B52-4F0E-8C39-51E2B7A94D16}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Jp" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "vcrt-demo-md.exe" } },
});
"@)
$jpMsi = Join-Path $jp "jp.msi"
$text, $code = Invoke-Kompou @("build", (Join-Path $jp "installer.ts"), "-o", $jpMsi)
Check ($code -eq 0) "a package with a Japanese product name builds$(if ($code) { ": $text" })"
function Invoke-In932([string] $script, [string] $arguments) {
    $ErrorActionPreference = "Continue"
    $text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "[Console]::OutputEncoding = [Text.Encoding]::GetEncoding(932); & '$script' $arguments; exit `$LASTEXITCODE" 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    return [pscustomobject]@{ code = $code; text = $text }
}
$json = Join-Path $jp "jp.json"
$f = Invoke-In932 $find "'$jpMsi' -Kompou '$Kompou' -Json '$json'"
$j = if (Test-Path -LiteralPath $json) { Get-Content -LiteralPath $json -Raw -Encoding UTF8 | ConvertFrom-Json }
Check ($f.code -eq 0 -and $j.scope -eq "perMachine") "find: the scope of a package with a Japanese product name, in a console of code page 932 ($($j.scope))"
if ($standIn) {
    $t = Invoke-In932 $template "-NoPrompt -Kompou '$Kompou' -Strategy layout -Msi '$jpMsi' -Arch x64 -MinVersion 14.44 -Redist '$standIn' -Out '$(Join-Path $jp "setup")'"
    $file = Join-Path $jp "setup\日本語テスト 1.0.0\setup.json"
    $s = if (Test-Path -LiteralPath $file) { Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json }
    Check ($t.code -eq 0 -and $s.product -eq "日本語テスト 1.0.0") "template: the setup folder of a Japanese product name, in a console of code page 932"
}
[IO.File]::WriteAllText((Join-Path $jp "broken.msi"), "not a package")
$t = Invoke-Template @("-Strategy", "layout", "-Msi", (Join-Path $jp "broken.msi"), "-Arch", "x64", "-MinVersion", "14.44", "-Out", (Join-Path $jp "broken"))
Check ($t.code -eq 2 -and $t.text -match "broken\.msi could not be read" -and @(Get-ChildItem -LiteralPath (Join-Path $jp "broken")).Count -eq 0) "template: layout stops at a .msi that cannot be read"
if ($tools -and (Get-VcLibraryFolder $tools.root $arch "OpenMP")) {
    $t = Invoke-Template @("-Strategy", "app-local", (Join-Path $Bin "vcrt-demo-omp.exe"), "-Out", (Join-Path $Out "t-local"))
    $copied = @(Get-ChildItem -LiteralPath (Join-Path $Out "t-local\redist") -File | ForEach-Object { $_.Name.ToLowerInvariant() } | Sort-Object)
    Check ($t.code -eq 0 -and $copied -contains "vcomp140.dll" -and $copied -contains "vcruntime140.dll" -and [IO.File]::ReadAllText((Join-Path $Out "t-local\vcruntime-usage.ts")).Contains("vcRuntimeAppLocal(")) "template: app-local copies the DLLs the program loads from Visual Studio ($($copied -join ', '))"
} else { Write-Host "SKIP  template: no Visual Studio redistributable files for $arch on this PC" }

# 11. The cookbook (docs/cookbook.md, docs/cookbook/vcredist-check.ts) says what the knowledge says.
$recipe = [IO.File]::ReadAllText((Join-Path $Root "docs\cookbook\vcredist-check.ts"))
$cookbook = [IO.File]::ReadAllText((Join-Path $Root "docs\cookbook.md"))
$x64 = $k.packages.x64
Check ($recipe.Contains("key: ""$($x64.registryKey -replace '\\', '\\')"", name: ""Version"", win64: false")) "cookbook: the recipe reads the Version value of the knowledge's x64 key in the 32-bit view"
Check ($recipe -notmatch 'name: "Installed"') "cookbook: the recipe does not read the undocumented Installed value"
$urls = @([regex]::Matches($recipe + $cookbook, 'https://aka\.ms/[^\s)`"]+') | ForEach-Object { $_.Value.TrimEnd(".", ",") } | Sort-Object -Unique)
$known = @($k.packages.PSObject.Properties | ForEach-Object { $_.Value.url })
$knownFiles = @($k.packages.PSObject.Properties | ForEach-Object { $_.Value.file })
Check ($urls.Count -gt 0 -and -not ($urls | Where-Object { $_ -notin $known })) "cookbook: every aka.ms link is a package link of the knowledge ($($urls -join ', '))"
Check (-not ($knownFiles | Where-Object { -not $cookbook.Contains($_) })) "cookbook: names the package of every architecture"
$min = [regex]::Match($recipe, '>= "v(14\.\d{2})"').Groups[1].Value
Check ($min -and $recipe.Contains("needs version $min or later") -and ($k.toolsets | Where-Object { [version] $min -ge [version] $_.from })) "cookbook: the recipe's minimum version ($min) is a known toolset and its message says the same"
Check ($cookbook.Contains("extras/vcredist")) "cookbook: points to extras/vcredist"

if ($failures) { Write-Host "$failures check(s) failed"; exit 1 }
Write-Host "all checks passed"

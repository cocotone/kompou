# The shared part of the extras\vcredist tools: the knowledge (knowledge\vcredist.json), reading
# programs and DLLs (the PE format, without dumpbin), finding the VC++ runtime they need, and the
# runtime files of Visual Studio on this PC.
# Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

Import-Module (Join-Path $PSScriptRoot "..\..\lib\Console.psm1")

$script:KnowledgeFile = Join-Path $PSScriptRoot "..\knowledge\vcredist.json"
$script:Knowledge = $null

# knowledge\vcredist.json, read once.
function Get-VcKnowledge([string] $Path = $script:KnowledgeFile) {
    if ($Path -ne $script:KnowledgeFile -or -not $script:Knowledge) {
        $k = Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($k.format -ne "kompou-vcredist-knowledge/1") { throw "$Path is not kompou-vcredist-knowledge/1" }
        if ($Path -ne $script:KnowledgeFile) { return $k }
        $script:Knowledge = $k
    }
    return $script:Knowledge
}

# The English or Japanese text of a knowledge entry ({ en, ja }).
function Get-VcText($Entry) {
    if (-not $Entry) { return "" }
    if ((Test-E2EJapanese) -and $Entry.ja) { return $Entry.ja }
    return $Entry.en
}

# "14.44" -> [version] 14.44 (also "v14.44.35211.00" and "14.44.35211"), or $null.
function ConvertTo-VcVersion([string] $Text) {
    if ($Text -match '^v?(\d+)\.(\d+)(?:\.(\d+))?(?:\.(\d+))?') {
        $parts = @($Matches[1], $Matches[2], $(if ($Matches[3]) { $Matches[3] } else { "0" }), $(if ($Matches[4]) { $Matches[4] } else { "0" }))
        return [version] ($parts -join ".")
    }
    return $null
}

# ---------------------------------------------------------------------------------------------
# PE files

$script:Machines = @{ 0x014C = "x86"; 0x8664 = "x64"; 0xAA64 = "arm64"; 0x01C4 = "arm"; 0x0200 = "ia64" }

# Reads the headers and the import tables of a program or DLL. Returns $null when the file is not a
# PE file. ARM64EC and ARM64X programs are reported as their header says (x64 and arm64).
function Read-VcPeFile([string] $Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 0x40 -or $bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { return $null }
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    if ($pe -lt 0 -or $pe + 24 -gt $bytes.Length -or [BitConverter]::ToUInt32($bytes, $pe) -ne 0x00004550) { return $null }
    $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
    $sectionCount = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $optSize = [BitConverter]::ToUInt16($bytes, $pe + 20)
    $characteristics = [BitConverter]::ToUInt16($bytes, $pe + 22)
    $opt = $pe + 24
    $magic = [BitConverter]::ToUInt16($bytes, $opt)
    $pe32plus = $magic -eq 0x20B
    $imageBase = if ($pe32plus) { [BitConverter]::ToUInt64($bytes, $opt + 24) } else { [uint64] [BitConverter]::ToUInt32($bytes, $opt + 28) }
    $dirCountAt = if ($pe32plus) { $opt + 108 } else { $opt + 92 }
    $dirCount = [BitConverter]::ToUInt32($bytes, $dirCountAt)
    $dirs = $dirCountAt + 4
    $sections = @()
    $sectionTable = $opt + $optSize
    for ($i = 0; $i -lt $sectionCount; $i++) {
        $s = $sectionTable + 40 * $i
        if ($s + 40 -gt $bytes.Length) { break }
        $sections += [pscustomobject]@{
            va = [BitConverter]::ToUInt32($bytes, $s + 12); size = [Math]::Max([BitConverter]::ToUInt32($bytes, $s + 8), [BitConverter]::ToUInt32($bytes, $s + 16))
            raw = [BitConverter]::ToUInt32($bytes, $s + 20)
        }
    }
    $toOffset = {
        param([uint64] $rva)
        foreach ($s in $sections) { if ($rva -ge $s.va -and $rva -lt ($s.va + $s.size)) { return [int64] ($rva - $s.va + $s.raw) } }
        return [int64] -1
    }
    $readName = {
        param([uint64] $rva)
        $o = & $toOffset $rva
        if ($o -lt 0) { return $null }
        $end = $o
        while ($end -lt $bytes.Length -and $bytes[$end] -ne 0) { $end++ }
        return [Text.Encoding]::ASCII.GetString($bytes, [int] $o, [int] ($end - $o))
    }
    $directory = {
        param([int] $index)
        if ($index -ge $dirCount) { return $null }
        $rva = [BitConverter]::ToUInt32($bytes, $dirs + 8 * $index)
        $size = [BitConverter]::ToUInt32($bytes, $dirs + 8 * $index + 4)
        if ($rva -eq 0) { return $null }
        return @{ rva = $rva; size = $size }
    }

    $imports = New-Object System.Collections.Generic.List[string]
    $d = & $directory 1
    if ($d) {
        $o = & $toOffset $d.rva
        while ($o -ge 0 -and $o + 20 -le $bytes.Length) {
            $nameRva = [BitConverter]::ToUInt32($bytes, [int] $o + 12)
            if ($nameRva -eq 0) { break }
            $n = & $readName $nameRva
            if ($n) { $imports.Add($n.ToLowerInvariant()) }
            $o += 20
        }
    }
    $delay = New-Object System.Collections.Generic.List[string]
    $d = & $directory 13
    if ($d) {
        $o = & $toOffset $d.rva
        while ($o -ge 0 -and $o + 32 -le $bytes.Length) {
            $attributes = [BitConverter]::ToUInt32($bytes, [int] $o)
            $nameRva = [uint64] [BitConverter]::ToUInt32($bytes, [int] $o + 4)
            if ($nameRva -eq 0) { break }
            # Before Visual C++ 7 the fields held addresses instead of RVAs.
            if (($attributes -band 1) -eq 0 -and $nameRva -ge $imageBase) { $nameRva -= $imageBase }
            $n = & $readName $nameRva
            if ($n) { $delay.Add($n.ToLowerInvariant()) }
            $o += 32
        }
    }
    $arch = $script:Machines[[int] $machine]
    if (-not $arch) { $arch = "0x{0:X4}" -f $machine }
    return [pscustomobject]@{
        path         = $Path
        arch         = $arch
        isDll        = [bool] ($characteristics -band 0x2000)
        linker       = "{0}.{1:D2}" -f $bytes[$opt + 2], $bytes[$opt + 3]
        managed      = [bool] (& $directory 14)
        imports      = @($imports)
        delayImports = @($delay)
    }
}

# What `kompou inspect` says about a package. It goes through a file: PowerShell reads the output of a program in the
# code page of the console (932 on a Japanese Windows, unless a .bat file ran chcp 65001 before), and the UTF-8 of a
# Japanese product name then breaks the JSON. Throws with kompou's message when the package cannot be read.
function Get-VcInspect([string] $Kompou, [string] $Msi) {
    $file = Join-Path ([IO.Path]::GetTempPath()) ("kompou-vcrt-" + [Guid]::NewGuid().ToString("N").Substring(0, 8) + ".json")
    try {
        # Windows PowerShell 5.1 turns a native program's stderr into errors, which "Stop" would throw.
        $ErrorActionPreference = "Continue"
        $output = & $Kompou inspect $Msi -o $file 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = "Stop"
        if ($code -ne 0 -or -not (Test-Path -LiteralPath $file)) { throw "kompou inspect $Msi failed: $($output.Trim())" }
        return Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json
    } finally { Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue }
}

# A path as it was meant. "C:\my app\" on a command line arrives as C:\my app" (the program reads \" as a quote), and Windows
# PowerShell 5.1 passes a path with a space and a "\" at its end on to another program in the same way. A space
# follows the quote when the command line went on, e.g. with "> out.txt". No path has a quote in it or a space at its end,
# and one with a space is no drive ("D:\"), so all of them can go.
function Repair-VcPath([string] $Path) {
    $p = $Path.TrimEnd(' ', '"')
    if ($p -match '\s') { $p = $p.TrimEnd("\") }
    return $p
}

# The programs and DLLs under a path (a file or a folder, searched recursively).
function Get-VcPeFiles([string] $Path) {
    $extensions = @(".exe", ".dll", ".ocx", ".cpl", ".sys", ".ax")
    if (Test-Path -LiteralPath $Path -PathType Leaf) { return @(Get-Item -LiteralPath $Path) }
    return @(Get-ChildItem -LiteralPath $Path -Recurse -File | Where-Object { $_.Extension.ToLowerInvariant() -in $extensions } | Sort-Object FullName)
}

# ---------------------------------------------------------------------------------------------
# Dependencies

# What the programs and DLLs in $Files need of the VC++ runtime (format kompou-vcrt-deps/1).
# $Root: the folder the paths are shown relative to. $Scope: perMachine, perUser or unknown.
function Get-VcRuntimeDependency([IO.FileInfo[]] $Files, [string] $Root, [string] $Scope = "unknown", [string] $Source = "") {
    $k = Get-VcKnowledge
    $byName = @{}; $byDebug = @{}
    foreach ($d in $k.dlls) { $byName[$d.name] = $d; $byDebug[$d.debug] = $d }
    $payload = @{}
    foreach ($f in $Files) { $payload[$f.Name.ToLowerInvariant()] = $true }
    $rootFull = if ($Root) { (Resolve-Path -LiteralPath $Root).Path.TrimEnd("\") + "\" } else { "" }

    $entries = @(); $debug = @(); $needed = @{}; $archs = @{}; $bundled = @{}; $libraries = @{}; $os = @{}
    $minVersion = $null; $notPe = 0
    foreach ($f in $Files) {
        $pe = Read-VcPeFile $f.FullName
        if (-not $pe) { $notPe++; continue }
        $rel = if ($rootFull -and $f.FullName.StartsWith($rootFull, [StringComparison]::OrdinalIgnoreCase)) { $f.FullName.Substring($rootFull.Length) } else { $f.Name }
        $name = $f.Name.ToLowerInvariant()
        $isRuntime = $byName.ContainsKey($name)
        if ($isRuntime) { $bundled[$name] = $true }
        $entry = [ordered]@{ path = $rel; arch = $pe.arch; linker = $pe.linker; isDll = $pe.isDll; managed = $pe.managed; runtimeFile = $isRuntime; needs = @(); delayLoaded = @(); debug = @(); os = @(); internal = @() }
        $all = @($pe.imports | ForEach-Object { @{ dll = $_; delay = $false } }) + @($pe.delayImports | ForEach-Object { @{ dll = $_; delay = $true } })
        foreach ($i in $all) {
            $dll = $i.dll
            if ($byName.ContainsKey($dll)) {
                if (-not $isRuntime) {
                    $entry.needs += $dll
                    if ($i.delay) { $entry.delayLoaded += $dll }
                    $needed[$dll] = $true; $libraries[$byName[$dll].library] = $true; $archs[$pe.arch] = $true
                }
                continue
            }
            $isDebug = $byDebug.ContainsKey($dll)
            if (-not $isDebug) { foreach ($n in $k.notRedistributable) { if ($dll -match $n.pattern) { $isDebug = $true; break } } }
            if ($isDebug) { $entry.debug += $dll; $debug += [ordered]@{ file = $rel; dll = $dll }; continue }
            $isOs = $false
            foreach ($n in $k.osComponents) { if ($dll -match $n.pattern) { $isOs = $true; break } }
            if ($isOs) { $entry.os += $dll; $os[$dll] = $true; continue }
            if ($payload.ContainsKey($dll)) { $entry.internal += $dll }
        }
        if ($entry.needs.Count -gt 0) {
            $v = ConvertTo-VcVersion $pe.linker
            if ($v -and (-not $minVersion -or $v -gt $minVersion)) { $minVersion = $v }
        }
        $entries += $entry
    }

    $min = if ($minVersion) { "{0}.{1:D2}" -f $minVersion.Major, $minVersion.Minor } else { $null }
    $packages = @()
    foreach ($a in @($archs.Keys | Sort-Object)) {
        $p = $k.packages.$a
        if (-not $p) { $packages += [ordered]@{ arch = $a; supported = $false }; continue }
        $packages += [ordered]@{ arch = $a; supported = $true; file = $p.file; url = $p.url; registryKey = $p.registryKey; wingetId = $p.wingetId; minVersion = $min }
    }
    $neededList = @($needed.Keys | Sort-Object)
    $missing = @($neededList | Where-Object { -not $bundled.ContainsKey($_) })
    $when = if ($debug.Count -gt 0) { "debug" } elseif ($neededList.Count -eq 0) { "none" } elseif ($bundled.Count -gt 0 -and $missing.Count -eq 0) { "appLocal" } elseif ($Scope -in @("perMachine", "perUser")) { $Scope } else { "unknown" }
    $rec = $k.recommendations | Where-Object { $_.when -eq $when } | Select-Object -First 1
    return [pscustomobject][ordered]@{
        format         = "kompou-vcrt-deps/1"
        input          = $Source
        scope          = $Scope
        knowledge      = $k.checkedOn
        files          = @($entries)
        notPe          = $notPe
        needed         = $neededList
        libraries      = @($libraries.Keys | Sort-Object)
        packages       = @($packages)
        minVersion     = $min
        bundled        = @($bundled.Keys | Sort-Object)
        missingLocally = @(if ($bundled.Count -gt 0) { $missing })
        os             = @($os.Keys | Sort-Object)
        debug          = @($debug)
        recommendation = [ordered]@{ when = $when; strategies = @($rec.strategies); en = $rec.en; ja = $rec.ja }
    }
}

# ---------------------------------------------------------------------------------------------
# This PC

# The installed runtime of an architecture: "v14.44.35211.00", or $null.
function Get-VcInstalledRuntime([string] $Arch) {
    $k = Get-VcKnowledge
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry32)
    try {
        $key = $base.OpenSubKey($k.packages.$Arch.registryKey)
        if (-not $key) { return $null }
        try { return $key.GetValue($k.registry.values.version) } finally { $key.Dispose() }
    } finally { $base.Dispose() }
}

# The redistributable files of the newest Visual C++ build tools on this PC: %VCToolsRedistDir% of a
# Developer Command Prompt, else the newest VC\Redist\MSVC\<version> of the Visual Studio
# installations vswhere lists. Returns @{ root; version; vcRedist = @{ x64 = path... } } or $null.
function Get-VcToolsRedist {
    $candidates = @()
    if ($env:VCToolsRedistDir -and (Test-Path -LiteralPath $env:VCToolsRedistDir)) { $candidates += $env:VCToolsRedistDir.TrimEnd("\") }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $paths = @(& $vswhere -all -products * -property installationPath 2>$null)
        foreach ($p in $paths) {
            $msvc = Join-Path $p "VC\Redist\MSVC"
            if (Test-Path -LiteralPath $msvc) {
                $candidates += @(Get-ChildItem -LiteralPath $msvc -Directory | Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' } | ForEach-Object { $_.FullName })
            }
        }
    }
    $best = $null; $bestVersion = $null
    foreach ($c in $candidates) {
        $v = ConvertTo-VcVersion (Split-Path -Leaf $c)
        if (-not $v) { continue }
        if (-not (Get-ChildItem -LiteralPath $c -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -in @("x64", "x86", "arm64") })) { continue }
        if (-not $bestVersion -or $v -gt $bestVersion) { $best = $c; $bestVersion = $v }
    }
    if (-not $best) { return $null }
    $redist = @{}
    # vc_redist.<arch>.exe is next to the version folders in some installations, in it in others.
    foreach ($a in "x64", "x86", "arm64") {
        foreach ($dir in @($best, (Split-Path -Parent $best))) {
            $exe = Join-Path $dir "vc_redist.$a.exe"
            if (Test-Path -LiteralPath $exe) { $redist[$a] = $exe; break }
        }
    }
    return [pscustomobject]@{ root = $best; version = "{0}.{1:D2}.{2}" -f $bestVersion.Major, $bestVersion.Minor, $bestVersion.Build; vcRedist = $redist }
}

# The folder of a library's DLLs for an architecture in a redist root, e.g.
# <root>\x64\Microsoft.VC145.CRT (the toolset part of the name differs between versions).
function Get-VcLibraryFolder([string] $Root, [string] $Arch, [string] $Library) {
    $archDir = Join-Path $Root $Arch
    if (-not (Test-Path -LiteralPath $archDir)) { return $null }
    $dir = Get-ChildItem -LiteralPath $archDir -Directory | Where-Object { $_.Name -match "^Microsoft\.VC\d+\.$([regex]::Escape($Library))$" } | Select-Object -First 1
    if ($dir) { return $dir.FullName }
    return $null
}

# ---------------------------------------------------------------------------------------------
# vc_redist.<arch>.exe

Add-E2ETexts @{
    "redist.cached"    = @("{0} {1} (cached {2:yyyy-MM-dd})", "{0} {1}（{2:yyyy-MM-dd} に取得済み）")
    "redist.old"       = @("The cached {0} is {1} days old. Get the newest one again?", "取得済みの {0} は {1} 日前のものです。最新のものを取得し直しますか？")
    "redist.ask"       = @("Download {0} from Microsoft?`n  from: {1}`n  to:   {2}`n", "{0} を Microsoft から取得しますか？`n  取得元: {1}`n  保存先: {2}`n")
    "redist.vs"        = @("Use {0} {1} of Visual Studio on this PC instead (no download)?", "代わりに、この PC の Visual Studio にある {0} {1} を使いますか（取得なし）？")
    "redist.download"  = @("Downloading {0}...", "{0} を取得しています...")
    "redist.failed"    = @("The download failed: {0}", "取得に失敗しました: {0}")
    "redist.badsig"    = @("{0} is not signed by Microsoft ({1}); it was not used.", "{0} は Microsoft の署名がありません（{1}）。使いません。")
    "redist.none"      = @("No {0}.", "{0} がありません。")
    "redist.manual"    = @("Download it from {0} and put it at {1}, or run this again with networking.", "{0} から取得して {1} に置くか、ネットワークにつながる状態でもう一度実行してください。")
}

# The cache of the downloaded redistributables: %LOCALAPPDATA%\kompou-e2e\cache\vcredist\<arch>.
function Get-VcRedistCacheFolder([string] $Arch) {
    return Join-Path $env:LOCALAPPDATA "kompou-e2e\cache\vcredist\$Arch"
}

# Whether a file is a vc_redist signed by Microsoft: "" when it is, otherwise why not.
# Get-AuthenticodeSignature comes from this PowerShell's own Microsoft.PowerShell.Security: when
# powershell.exe is started from pwsh (e.g. ctest in a GitHub Actions step with shell: pwsh), it
# inherits PSModulePath with PowerShell 7's modules first, and autoloading the command picks
# PowerShell 7's module, which Windows PowerShell cannot load.
function Test-VcRedistSignature([string] $Path) {
    if (-not (Get-Module Microsoft.PowerShell.Security)) {
        Import-Module (Join-Path $PSHOME "Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1")
    }
    $sig = Microsoft.PowerShell.Security\Get-AuthenticodeSignature -LiteralPath $Path
    if ($sig.Status -ne "Valid") { return "$($sig.Status)" }
    if ($sig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { return $sig.SignerCertificate.Subject }
    return ""
}

# vc_redist.<arch>.exe: from the cache, else downloaded from the knowledge's link (after asking,
# with the link and the destination shown), else copied from Visual Studio on this PC (after
# asking). Every file must have a valid Microsoft signature. -Yes answers every question with yes;
# -NoPrompt with the default (download: no). Returns @{ path; version; source } or $null.
function Get-VcRedistFile([string] $Arch, [switch] $Yes, [switch] $NoPrompt, [int] $MaxAgeDays = 30, [switch] $NoVisualStudio) {
    $k = Get-VcKnowledge
    $p = $k.packages.$Arch
    $dir = Get-VcRedistCacheFolder $Arch
    $file = Join-Path $dir $p.file
    $info = Join-Path $dir "vc_redist.json"
    $ask = { param($question, $default) if ($Yes) { return $true }; return (Read-E2EYesNo $question $default -NoPrompt:$NoPrompt) }
    $result = { param($path, $source) [pscustomobject]@{ path = $path; version = (Get-Item -LiteralPath $path).VersionInfo.ProductVersion; source = $source } }
    if ((Test-Path -LiteralPath $file) -and -not (Test-VcRedistSignature $file)) {
        $when = (Get-Item -LiteralPath $file).LastWriteTime
        if (Test-Path -LiteralPath $info) { try { $when = [datetime] (Get-Content -LiteralPath $info -Raw | ConvertFrom-Json).fetchedAt } catch { } }
        $age = [int] ((Get-Date) - $when).TotalDays
        $r = & $result $file "cache"
        if ($age -le $MaxAgeDays -or -not (& $ask (Get-E2EText "redist.old" $p.file $age) $false)) {
            Write-E2ELine "  $(Get-E2EText 'redist.cached' $p.file $r.version $when)" "DarkGray"
            return $r
        }
    }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    if (& $ask (Get-E2EText "redist.ask" $p.file $p.url $file) $false) {
        $tmp = "$file.download"
        try {
            Write-E2ELine "  $(Get-E2EText 'redist.download' $p.url)"
            [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
            $old = $ProgressPreference; $ProgressPreference = "SilentlyContinue"
            try { Invoke-WebRequest -Uri $p.url -OutFile $tmp -UseBasicParsing } finally { $ProgressPreference = $old }
            $bad = Test-VcRedistSignature $tmp
            if ($bad) { Write-E2ELine "  $(Get-E2EText 'redist.badsig' $p.file $bad)" "Red"; Remove-Item -LiteralPath $tmp -Force }
            else {
                Move-Item -LiteralPath $tmp -Destination $file -Force
                [IO.File]::WriteAllText($info, (@{ url = $p.url; fetchedAt = (Get-Date).ToString("o") } | ConvertTo-Json))
                return & $result $file "download"
            }
        } catch {
            Write-E2ELine "  $(Get-E2EText 'redist.failed' $_.Exception.Message)" "Yellow"
            Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
        }
    }
    if (-not $NoVisualStudio) {
        $tools = Get-VcToolsRedist
        $vs = if ($tools) { $tools.vcRedist[$Arch] }
        if ($vs -and -not (Test-VcRedistSignature $vs)) {
            $version = (Get-Item -LiteralPath $vs).VersionInfo.ProductVersion
            if (& $ask (Get-E2EText "redist.vs" $p.file $version) $true) {
                Copy-Item -LiteralPath $vs -Destination $file -Force
                [IO.File]::WriteAllText($info, (@{ url = $vs; fetchedAt = (Get-Date).ToString("o") } | ConvertTo-Json))
                return & $result $file "visualStudio"
            }
        }
    }
    Write-E2ELine "  $(Get-E2EText 'redist.none' $p.file) $(Get-E2EText 'redist.manual' $p.url $file)" "Yellow"
    return $null
}

Export-ModuleMember -Function Get-VcKnowledge, Get-VcText, ConvertTo-VcVersion, Read-VcPeFile, Get-VcInspect, Repair-VcPath, Get-VcPeFiles, Get-VcRuntimeDependency,
    Get-VcInstalledRuntime, Get-VcToolsRedist, Get-VcLibraryFolder, Get-VcRedistCacheFolder, Test-VcRedistSignature, Get-VcRedistFile

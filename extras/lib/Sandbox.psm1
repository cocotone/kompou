# Windows Sandbox from the host: what the PC has, what is missing, the .wsb file, starting, waiting
# and closing. Used by extras\sandbox-e2e (and later extras that run things in a sandbox).
# Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

Import-Module (Join-Path $PSScriptRoot "Console.psm1")

# The processes of a running sandbox (checked on Windows 11 25H2 with Windows Sandbox 0.8): the
# window (WindowsSandboxRemoteSession; WindowsSandboxClient in older versions) and the memory of
# the virtual machine (vmmemWindowsSandbox). WindowsSandboxServer.exe also stays after a sandbox
# closed and after `wsb list`, so it does not mean that one runs; it is ended when closing.
$script:SandboxProcesses = @("WindowsSandboxRemoteSession", "WindowsSandboxClient", "vmmemWindowsSandbox")

function Get-E2ERunningSandbox {
    return @(Get-Process -Name $script:SandboxProcesses -ErrorAction SilentlyContinue)
}

# wsb.exe (Windows Sandbox from the Microsoft Store, Windows 11 24H2 and later), or $null.
function Get-E2EWsb {
    $cmd = Get-Command wsb.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

# What the PC has, collected once. Each fact can be given by a test instead (Get-E2EHostProblems).
function Get-E2EHostFacts {
    $os = Get-CimInstance Win32_OperatingSystem
    $cs = Get-CimInstance Win32_ComputerSystem
    $firmware = $false
    try { $firmware = [bool]((Get-CimInstance Win32_Processor | Select-Object -First 1).VirtualizationFirmwareEnabled) } catch { }
    $version = $null
    try {
        $pkg = Get-AppxPackage -Name "MicrosoftWindows.WindowsSandbox" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($pkg) { $version = "$($pkg.Version)" }
    } catch { }
    $exe = Join-Path $env:SystemRoot "System32\WindowsSandbox.exe"
    return [pscustomobject]@{
        build             = [int] $os.BuildNumber
        caption           = "$($os.Caption)"
        sku               = [int] $os.OperatingSystemSKU
        architecture      = "$env:PROCESSOR_ARCHITECTURE"
        sandboxInstalled  = (Test-Path -LiteralPath $exe)
        sandboxExe        = $exe
        sandboxVersion    = $version
        hypervisorPresent = [bool] $cs.HypervisorPresent
        firmwareVirtualization = $firmware
        running           = (@(Get-E2ERunningSandbox).Count -gt 0)
        wsb               = (Get-E2EWsb)
    }
}

Add-E2ETexts @{
    "host.home.what"       = @("Windows Sandbox needs Windows 11 Pro, Enterprise or Education; this PC has {0}.",
                               "Windows サンドボックスには Windows 11 Pro / Enterprise / Education が必要です（この PC は {0}）。")
    "host.home.fix"        = @("Use a PC with one of those editions.", "これらのエディションの PC で実行してください。")
    "host.home.alt"        = @("In a virtual machine of your own: msiexec /i <package> /l*v install.log, check it, then msiexec /x <package>; kompou inspect <package> lists what to check.",
                               "手元の仮想マシンで msiexec /i <パッケージ> /l*v install.log で入れて確かめ、msiexec /x <パッケージ> で外してください。確かめる項目は kompou inspect <パッケージ> で分かります。")
    "host.feature.what"    = @("The Windows Sandbox feature is not turned on.", "Windows サンドボックスの機能が有効になっていません。")
    "host.feature.fix"     = @("Turn on ""Windows Sandbox"" in Windows Features (optionalfeatures.exe), or run ""Enable-WindowsOptionalFeature -Online -FeatureName Containers-DisposableClientVM"" in an elevated PowerShell, then restart Windows.",
                               "「Windows の機能の有効化または無効化」（optionalfeatures.exe）で「Windows サンドボックス」を有効にするか、管理者の PowerShell で ""Enable-WindowsOptionalFeature -Online -FeatureName Containers-DisposableClientVM"" を実行し、Windows を再起動してください。")
    "host.virt.what"       = @("Virtualization is turned off in the firmware (BIOS/UEFI), so Windows Sandbox cannot start.",
                               "ファームウェア（BIOS/UEFI）で仮想化が無効なため、Windows サンドボックスを起動できません。")
    "host.virt.fix"        = @("Turn on Intel VT-x / AMD-V (SVM) in the firmware settings and restart.",
                               "ファームウェアの設定で Intel VT-x / AMD-V（SVM）を有効にして再起動してください。")
    "host.running.what"    = @("Another Windows Sandbox is running; only one can run at a time.",
                               "別の Windows サンドボックスが動いています。同時に動かせるのは 1 つだけです。")
    "host.running.fix"     = @("Close its window and try again, or add -Force to close it.",
                               "そのウィンドウを閉じてからもう一度実行するか、-Force を付けて閉じさせてください。")
    "host.old.warning"     = @("This PC runs Windows build {0}; the sandbox E2E supports Windows 11 22H2 (build 22621) and later. It may work, but this is not checked.",
                               "この PC の Windows はビルド {0} です。サンドボックス E2E の対応は Windows 11 22H2（ビルド 22621）以降です。動く可能性はありますが確かめていません。")
}

# The first problem that stops a run, as [pscustomobject]@{ id; what; fix; alternative }, or $null.
# -Facts: from Get-E2EHostFacts (tests pass their own).
function Get-E2EHostProblem($Facts) {
    $isHome = ($Facts.caption -match "Home") -or ($Facts.sku -in @(98, 99, 100, 101))
    if ($isHome) {
        return [pscustomobject]@{ id = "home"; what = (Get-E2EText "host.home.what" $Facts.caption); fix = (Get-E2EText "host.home.fix"); alternative = (Get-E2EText "host.home.alt") }
    }
    if (-not $Facts.sandboxInstalled) {
        return [pscustomobject]@{ id = "feature"; what = (Get-E2EText "host.feature.what"); fix = (Get-E2EText "host.feature.fix"); alternative = (Get-E2EText "host.home.alt") }
    }
    if (-not $Facts.hypervisorPresent -and -not $Facts.firmwareVirtualization) {
        return [pscustomobject]@{ id = "virtualization"; what = (Get-E2EText "host.virt.what"); fix = (Get-E2EText "host.virt.fix"); alternative = (Get-E2EText "host.home.alt") }
    }
    if ($Facts.running) {
        return [pscustomobject]@{ id = "running"; what = (Get-E2EText "host.running.what"); fix = (Get-E2EText "host.running.fix"); alternative = "" }
    }
    return $null
}

# Warnings that do not stop a run (texts).
function Get-E2EHostWarnings($Facts) {
    $w = @()
    if ($Facts.build -lt 22621) { $w += Get-E2EText "host.old.warning" $Facts.build }
    return $w
}

# The target of a link (symbolic link or junction), so that a mapped host folder is a real one.
function Resolve-E2ERealPath([string] $path) {
    $full = [IO.Path]::GetFullPath($path)
    $item = Get-Item -LiteralPath $full -Force -ErrorAction SilentlyContinue
    if ($item -and $item.LinkType -and $item.Target) {
        $target = @($item.Target)[0]
        if (-not [IO.Path]::IsPathRooted($target)) { $target = Join-Path (Split-Path -Parent $full) $target }
        return Resolve-E2ERealPath $target
    }
    return $full.TrimEnd("\")
}

function ConvertTo-E2EXmlText([string] $s) {
    return [Security.SecurityElement]::Escape($s)
}

# The text of a .wsb file. -MappedFolders: objects with HostFolder, SandboxFolder and ReadOnly.
function New-E2EWsb($MappedFolders, [string] $LogonCommand, [bool] $Networking = $false, [int] $MemoryInMB = 4096) {
    $lines = @("<Configuration>")
    $lines += "  <Networking>$(if ($Networking) { 'Default' } else { 'Disable' })</Networking>"
    $lines += "  <vGPU>Disable</vGPU>"
    $lines += "  <AudioInput>Disable</AudioInput>"
    $lines += "  <VideoInput>Disable</VideoInput>"
    $lines += "  <ClipboardRedirection>Enable</ClipboardRedirection>"
    $lines += "  <MemoryInMB>$MemoryInMB</MemoryInMB>"
    $lines += "  <MappedFolders>"
    foreach ($m in $MappedFolders) {
        $ro = if ($m.ReadOnly) { "true" } else { "false" }
        $lines += "    <MappedFolder>"
        $lines += "      <HostFolder>$(ConvertTo-E2EXmlText $m.HostFolder)</HostFolder>"
        $lines += "      <SandboxFolder>$(ConvertTo-E2EXmlText $m.SandboxFolder)</SandboxFolder>"
        $lines += "      <ReadOnly>$ro</ReadOnly>"
        $lines += "    </MappedFolder>"
    }
    $lines += "  </MappedFolders>"
    $lines += "  <LogonCommand>"
    $lines += "    <Command>$(ConvertTo-E2EXmlText $LogonCommand)</Command>"
    $lines += "  </LogonCommand>"
    $lines += "</Configuration>"
    return ($lines -join "`r`n") + "`r`n"
}

# Writes text as UTF-8 without a BOM (Set-Content -Encoding UTF8 writes one in Windows PowerShell 5.1).
function Write-E2EFile([string] $path, [string] $text) {
    [IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding $false))
}

function Start-E2ESandbox([string] $WsbPath) {
    $exe = Join-Path $env:SystemRoot "System32\WindowsSandbox.exe"
    Start-Process -FilePath $exe -ArgumentList "`"$WsbPath`"" | Out-Null
}

# Closes every running sandbox: wsb stop when there is wsb.exe, otherwise ends its processes.
function Stop-E2ESandbox {
    $wsb = Get-E2EWsb
    if ($wsb) {
        try {
            $list = (& $wsb list --raw 2>$null | Out-String) | ConvertFrom-Json
            foreach ($sb in @($list.WindowsSandboxEnvironments)) {
                $id = if ($sb.Id) { $sb.Id } else { "$sb" }
                & $wsb stop --id $id 2>$null | Out-Null
            }
        } catch { }
    }
    Start-Sleep -Seconds 2
    Get-Process -Name "WindowsSandboxRemoteSession", "WindowsSandboxClient", "WindowsSandboxServer" -ErrorAction SilentlyContinue |
        Stop-Process -Force -ErrorAction SilentlyContinue
}

# Waits until no sandbox runs; $true when it closed within the time.
function Wait-E2ESandboxExit([int] $Seconds = 60) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $deadline) {
        if (@(Get-E2ERunningSandbox).Count -eq 0) { return $true }
        Start-Sleep -Seconds 1
    }
    return $false
}

Export-ModuleMember -Function Get-E2ERunningSandbox, Get-E2EWsb, Get-E2EHostFacts, Get-E2EHostProblem,
    Get-E2EHostWarnings, Resolve-E2ERealPath, New-E2EWsb, Write-E2EFile, Start-E2ESandbox, Stop-E2ESandbox,
    Wait-E2ESandboxExit

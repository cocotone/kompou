# Checks of the installed state, shared by tests/smoke/roundtrip.ps1 (CI) and the sandbox E2E guest
# (Run-Scenario.ps1). Dot-source it: . "$PSScriptRoot\Checks.ps1"
#
# An expectation is a list of items: [pscustomobject]@{ kind; target; ... }. ConvertTo-ExpectItems
# makes them from the lists of roundtrip.ps1 (-Paths, -RegistryKeys, ...) or from the "expect" object
# of a scenario (paths, registryKeys, ...); the guest also makes them from `kompou inspect`.
# Get-Mismatches lists the items whose presence differs from what is expected.
#
# Kinds and their targets:
#   path                 a file or folder
#   registryKey          "HKLM:\Software\Me" (a PowerShell path, 64-bit view in 64-bit PowerShell),
#                        or with .hive/.key/.view set: that key in that registry view (32 or 64)
#   registryValue        "<key>|<regex>": a value of the key whose "name=data" matches the regex
#                        (.hive/.key/.view/.pattern as for registryKey)
#   environmentVariable  "User:NAME" or "Machine:NAME"
#   pathEntry            "User:C:\dir" or "Machine:C:\dir" (an entry of the stored PATH)
#   service              a service name
#   runningService       a service that must be running (checked only when the item must exist)
#   firewallRule         the display name of a Windows Firewall rule
#   scheduledTask        "\Folder\Name"
#   comClass             a CLSID or ProgId that a new process can create (instantiates it), or with
#                        .hive/.key/.view set: only that its registration key exists
#
# Runs on Windows PowerShell 5.1 and PowerShell 7. Saved as UTF-8 with a BOM.

function New-ExpectItem([string] $kind, [string] $target) {
    return [pscustomobject]@{ kind = $kind; target = $target; hive = $null; key = $null; view = $null; pattern = $null; component = $null }
}

# The item kinds, in the order Get-Mismatches checks them, with their parameter names in
# roundtrip.ps1 (PascalCase) and in a scenario (camelCase).
$script:ExpectKinds = [ordered]@{
    paths                = "path"
    registryKeys         = "registryKey"
    registryValues       = "registryValue"
    environmentVariables = "environmentVariable"
    pathEntries          = "pathEntry"
    services             = "service"
    firewallRules        = "firewallRule"
    scheduledTasks       = "scheduledTask"
    comClasses           = "comClass"
    runningServices      = "runningService"
}

# Items from lists keyed by kind: a hashtable or an object (ConvertFrom-Json) with keys such as
# "paths" or "Paths". Other keys are left alone.
function ConvertTo-ExpectItems($lists) {
    $items = @()
    if ($null -eq $lists) { return $items }
    foreach ($listName in $script:ExpectKinds.Keys) {
        $values = $null
        if ($lists -is [System.Collections.IDictionary]) {
            foreach ($k in $lists.Keys) { if ($k -ieq $listName) { $values = $lists[$k] } }
        } else {
            $p = $lists.PSObject.Properties | Where-Object { $_.Name -ieq $listName } | Select-Object -First 1
            if ($p) { $values = $p.Value }
        }
        foreach ($v in @($values)) {
            if ($null -ne $v -and "$v" -ne "") { $items += New-ExpectItem $script:ExpectKinds[$listName] "$v" }
        }
    }
    return $items
}

function Split-Scoped([string] $spec) {
    $scope, $value = $spec -split ":", 2
    if ($scope -notin @("User", "Machine") -or -not $value) { throw "expected 'User:...' or 'Machine:...', got '$spec'" }
    return $scope, $value
}

# Reads the stored (registry) value, not this process's copy, so changes made by msiexec are visible.
function Get-StoredEnvironment([string] $scope, [string] $variable) {
    return [Environment]::GetEnvironmentVariable($variable, [EnvironmentVariableTarget]::$scope)
}

function Test-PathEntry([string] $spec) {
    $scope, $dir = Split-Scoped $spec
    $value = Get-StoredEnvironment $scope "PATH"
    if (-not $value) { return $false }
    $want = $dir.TrimEnd("\")
    foreach ($entry in $value -split ";") {
        if ($entry.TrimEnd("\") -ieq $want) { return $true }
    }
    return $false
}

# True when a new PowerShell process can create the COM class (by CLSID "{...}" or by ProgId), so
# that this process does not keep an in-process server loaded during an uninstallation.
# GetTypeFromCLSID returns a type even for a class that is not registered; only CreateInstance fails.
# Its exception ends just that statement, so it is caught: without the catch the script went on to
# "exit 0" and an unregistered CLSID counted as creatable.
function Test-ComClass([string] $class) {
    $type = if ($class.StartsWith("{")) { "[Type]::GetTypeFromCLSID([guid]'$class')" } else { "[Type]::GetTypeFromProgID('$class')" }
    $script = "`$t = $type; if (-not `$t) { exit 2 }; try { `$o = [Activator]::CreateInstance(`$t) } catch { exit 3 }; if (-not `$o) { exit 3 }; exit 0"
    & powershell.exe -NoProfile -NonInteractive -Command $script 2>&1 | Out-Null
    $created = $LASTEXITCODE -eq 0
    # "Cannot create" is an answer, not a failure: do not leave its exit code to the caller (a pwsh step
    # of GitHub Actions ends with the last $LASTEXITCODE).
    $global:LASTEXITCODE = 0
    return $created
}

# The service, firewall rules or scheduled tasks with exactly this name. -Name, -DisplayName, -TaskPath and -TaskName take
# wildcards: a rule named "Me [UDP]" was not found. Get-Service does not find such a name escaped either (measured in
# Windows PowerShell 5.1 and PowerShell 7), so its names are compared.
function Get-ExactService([string] $name) {
    return Get-Service -ErrorAction SilentlyContinue | Where-Object { $_.Name -eq $name } | Select-Object -First 1
}
function Get-ExactFirewallRule([string] $displayName) {
    return Get-NetFirewallRule -DisplayName ([WildcardPattern]::Escape($displayName)) -ErrorAction SilentlyContinue
}
function Get-ExactScheduledTask([string] $task) {
    $i = $task.LastIndexOf("\") + 1
    return Get-ScheduledTask -TaskPath ([WildcardPattern]::Escape($task.Substring(0, $i))) `
        -TaskName ([WildcardPattern]::Escape($task.Substring($i))) -ErrorAction SilentlyContinue
}

# Opens a key in a registry view: hive "HKLM", "HKCU", "HKCR" or "HKU"; view 32 or 64 (anything
# else: the default view of this process). Returns $null when the key does not exist.
function Open-RegistryKey([string] $hive, [string] $key, $view) {
    $h = switch ($hive.ToUpper()) {
        "HKLM" { [Microsoft.Win32.RegistryHive]::LocalMachine }
        "HKCU" { [Microsoft.Win32.RegistryHive]::CurrentUser }
        "HKCR" { [Microsoft.Win32.RegistryHive]::ClassesRoot }
        "HKU"  { [Microsoft.Win32.RegistryHive]::Users }
        default { throw "unknown registry hive '$hive'" }
    }
    $v = switch ("$view") {
        "32" { [Microsoft.Win32.RegistryView]::Registry32 }
        "64" { [Microsoft.Win32.RegistryView]::Registry64 }
        default { [Microsoft.Win32.RegistryView]::Default }
    }
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey($h, $v)
    try { return $base.OpenSubKey($key) } finally { $base.Dispose() }
}

function Test-RegistryValueMatch($regKey, [string] $pattern) {
    foreach ($n in $regKey.GetValueNames()) { if ("$n=$($regKey.GetValue($n))" -match $pattern) { return $true } }
    return $false
}

# True when the item exists (a registry value: when one of the key's values matches).
function Test-ExpectItem($item) {
    switch ($item.kind) {
        "path" { return Test-Path -LiteralPath $item.target }
        { $_ -in @("registryKey", "registryValue", "comClass") -and $item.hive } {
            $k = Open-RegistryKey $item.hive $item.key $item.view
            if (-not $k) { return $false }
            try {
                if ($item.kind -eq "registryValue") { return Test-RegistryValueMatch $k $item.pattern }
                return $true
            } finally { $k.Dispose() }
        }
        "registryKey" { return Test-Path -LiteralPath $item.target }
        "registryValue" {
            $key, $pattern = $item.target -split "\|", 2
            if (-not (Test-Path -LiteralPath $key)) { return $false }
            $regKey = Get-Item -LiteralPath $key
            return Test-RegistryValueMatch $regKey $pattern
        }
        "environmentVariable" {
            $scope, $variable = Split-Scoped $item.target
            return [bool](Get-StoredEnvironment $scope $variable)
        }
        "pathEntry" { return Test-PathEntry $item.target }
        "service" { return [bool](Get-ExactService $item.target) }
        "runningService" {
            $s = Get-ExactService $item.target
            return [bool]($s -and $s.Status -eq "Running")
        }
        "firewallRule" { return [bool](Get-ExactFirewallRule $item.target) }
        "scheduledTask" { return [bool](Get-ExactScheduledTask $item.target) }
        "comClass" { return Test-ComClass $item.target }
        default { throw "unknown expectation kind '$($item.kind)'" }
    }
}

# How an item is named in a report: "path C:\x", "registry key HKLM:\y", ...
function Format-ExpectItem($item) {
    $label = switch ($item.kind) {
        "path" { "path" }
        "registryKey" { "registry key" }
        "registryValue" { "registry value" }
        "environmentVariable" { $null }
        "pathEntry" { "PATH entry" }
        "service" { "service" }
        "runningService" { "running service" }
        "firewallRule" { "firewall rule" }
        "scheduledTask" { "scheduled task" }
        "comClass" { "COM class" }
    }
    if ($item.kind -eq "environmentVariable") {
        $scope, $variable = Split-Scoped $item.target
        return "$scope environment variable $variable"
    }
    if ($item.kind -eq "runningService") {
        $s = Get-ExactService $item.target
        return "running service $($item.target) (status: $($s.Status))"
    }
    $text = "$label $($item.target)"
    if ($item.view -and $item.hive) { $text += " ($($item.view)-bit view)" }
    return $text
}

# Returns the items whose presence differs from $shouldExist, as text. Running services are only
# checked when the items must exist.
function Get-Mismatches($items, [bool] $shouldExist) {
    $bad = @()
    foreach ($item in @($items)) {
        if ($null -eq $item) { continue }
        if ($item.kind -eq "runningService" -and -not $shouldExist) { continue }
        if ((Test-ExpectItem $item) -ne $shouldExist) { $bad += Format-ExpectItem $item }
    }
    return $bad
}

# "<target>|<regex>": the SDDL of a file, folder or registry key (a PowerShell path), or of a service
# ("service:<name>"), must match the regex. Returns the problem as text, or $null.
function Get-AclMismatch([string] $spec) {
    $target, $pattern = $spec -split "\|", 2
    if ($target -like "service:*") {
        $sddl = (& sc.exe sdshow $target.Substring(8) | Out-String).Trim()
        $global:LASTEXITCODE = 0  # a missing service shows in the text; do not leave sc.exe's exit code
    }
    else {
        # Get-Acl -LiteralPath of Windows PowerShell 5.1 finds no registry key at all ("Cannot find path ... because it does
        # not exist"), and -Path would take a [ in a name as a wildcard: a key is asked itself. Not with .Sddl, which PowerShell 7
        # adds to its answer only after a first Get-Acl.
        $item = Get-Item -LiteralPath $target -Force -ErrorAction SilentlyContinue
        if ($item -is [Microsoft.Win32.RegistryKey]) { $sddl = $item.GetAccessControl().GetSecurityDescriptorSddlForm("All") }
        else { $sddl = (Get-Acl -LiteralPath $target).Sddl }
    }
    if ($sddl -notmatch $pattern) { return "permissions of $target ($sddl) do not match '$pattern'" }
    return $null
}

# The text of a file: UTF-8, UTF-16 with a byte order mark, or otherwise the ANSI code page (Windows Installer writes .ini
# files in it). Get-Content without -Encoding differs: Windows PowerShell 5.1, which the sandbox has, reads UTF-8 without a
# byte order mark as ANSI, PowerShell 7 reads ANSI as UTF-8. The file may be open in a program that writes to it.
function Read-FileText([string] $file) {
    $stream = New-Object IO.FileStream (Convert-Path -LiteralPath $file), "Open", "Read", "ReadWrite, Delete"
    try {
        $bytes = New-Object IO.MemoryStream
        $stream.CopyTo($bytes)
    } finally { $stream.Dispose() }
    $read = { param($encoding) $bytes.Position = 0; (New-Object IO.StreamReader $bytes, $encoding, $true).ReadToEnd() }
    try { return & $read (New-Object Text.UTF8Encoding $false, $true) }   # throws at bytes that are not UTF-8
    catch { return & $read ([Text.Encoding]::GetEncoding(0)) }
}

# "<file>|<regex>": the text of the file must match the regex. Returns the problem as text, or $null.
function Get-FileContentMismatch([string] $spec) {
    $file, $pattern = $spec -split "\|", 2
    $text = if (Test-Path -LiteralPath $file) { Read-FileText $file } else { "" }
    if ($text -notmatch $pattern) { return "the text of $file does not match '$pattern':`n$text" }
    return $null
}

# The text of a verbose msiexec log (UTF-16).
function Read-MsiLog([string] $path) {
    if (-not (Test-Path -LiteralPath $path)) { return "" }
    return Get-Content -LiteralPath $path -Raw -Encoding Unicode
}

# Regexes the log must match and regexes it must not match. Returns the problems as text.
function Get-LogPatternMismatches([string] $logText, $patterns, $absentPatterns) {
    $bad = @()
    foreach ($pat in @($patterns)) { if ($pat -and $logText -notmatch $pat) { $bad += "the log does not match '$pat'" } }
    foreach ($pat in @($absentPatterns)) { if ($pat -and $logText -match $pat) { $bad += "the log matches '$pat', which must not appear" } }
    return $bad
}

# Snapshots for the leftover check: the names of files, folders, registry keys and values, services,
# scheduled tasks, firewall rules and environment variables. Comparing the one taken before a
# scenario with the one after its last step shows what nobody declared and nothing removed.
# Dot-source it. Runs in the sandbox (Windows PowerShell 5.1). Saved as UTF-8 with a BOM.

if (-not ("KompouE2ESnapshot" -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.IO;
using Microsoft.Win32;

public static class KompouE2ESnapshot {
    public static void Files(string root, int depth, ICollection<string> into) {
        if (depth < 0) return;
        string[] entries;
        try { entries = Directory.GetFileSystemEntries(root); } catch { return; }
        foreach (string e in entries) {
            FileAttributes a;
            try { a = File.GetAttributes(e); } catch { continue; }
            bool dir = (a & FileAttributes.Directory) != 0;
            into.Add("file:" + e + (dir ? "\\" : ""));
            if (dir && (a & FileAttributes.ReparsePoint) == 0) Files(e, depth - 1, into);
        }
    }

    public static void Registry(RegistryKey key, string name, int depth, ICollection<string> into) {
        into.Add("key:" + name);
        try { foreach (string v in key.GetValueNames()) into.Add("value:" + name + "|" + v); } catch { }
        if (depth <= 0) return;
        string[] subs;
        try { subs = key.GetSubKeyNames(); } catch { return; }
        foreach (string s in subs) {
            RegistryKey k = null;
            try { k = key.OpenSubKey(s); } catch { }
            if (k == null) continue;
            using (k) Registry(k, name + "\\" + s, depth - 1, into);
        }
    }

    public static void Registry(RegistryHive hive, string hiveName, string path, int depth, ICollection<string> into) {
        using (RegistryKey b = RegistryKey.OpenBaseKey(hive, RegistryView.Registry64)) {
            RegistryKey k = null;
            try { k = b.OpenSubKey(path); } catch { }
            if (k == null) return;
            using (k) Registry(k, hiveName + "\\" + path, depth, into);
        }
    }
}
"@
}

# The places a snapshot looks at.
function Get-E2ESnapshotRoots {
    $roots = @($env:ProgramFiles, ${env:ProgramFiles(x86)}, $env:ProgramData, $env:LOCALAPPDATA, $env:APPDATA,
        [Environment]::GetFolderPath("Desktop"), [Environment]::GetFolderPath("CommonDesktopDirectory"),
        (Join-Path $env:SystemRoot "Fonts"))
    return @($roots | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -Unique)
}

# Takes a snapshot: a sorted list of "kind:name" strings.
function Get-E2ESnapshot {
    $set = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($r in Get-E2ESnapshotRoots) { [KompouE2ESnapshot]::Files($r, 10, $set) }
    [KompouE2ESnapshot]::Registry([Microsoft.Win32.RegistryHive]::LocalMachine, "HKLM", "SOFTWARE", 8, $set)
    [KompouE2ESnapshot]::Registry([Microsoft.Win32.RegistryHive]::LocalMachine, "HKLM", "SYSTEM\CurrentControlSet\Services", 2, $set)
    [KompouE2ESnapshot]::Registry([Microsoft.Win32.RegistryHive]::CurrentUser, "HKCU", "Software", 8, $set)
    [KompouE2ESnapshot]::Registry([Microsoft.Win32.RegistryHive]::CurrentUser, "HKCU", "Environment", 0, $set)
    foreach ($s in @(Get-Service -ErrorAction SilentlyContinue)) { [void] $set.Add("service:$($s.Name)") }
    try { foreach ($t in @(Get-ScheduledTask -ErrorAction Stop)) { [void] $set.Add("task:$($t.TaskPath)$($t.TaskName)") } } catch { }
    try { foreach ($f in @(Get-NetFirewallRule -ErrorAction Stop)) { [void] $set.Add("firewall:$($f.DisplayName)") } } catch { }
    foreach ($scope in "User", "Machine") {
        $vars = [Environment]::GetEnvironmentVariables([EnvironmentVariableTarget]::$scope)
        foreach ($name in $vars.Keys) { [void] $set.Add("env:${scope}:$name") }
        $path = $vars["Path"]
        if ($path) { foreach ($e in ("$path" -split ";")) { if ($e) { [void] $set.Add("pathentry:${scope}:$($e.TrimEnd('\'))") } } }
    }
    $list = New-Object 'System.Collections.Generic.List[string]' $set
    $list.Sort([StringComparer]::OrdinalIgnoreCase)
    return ,$list
}

function Save-E2ESnapshot($Snapshot, [string] $Path) {
    [IO.File]::WriteAllLines($Path, [string[]] @($Snapshot), (New-Object Text.UTF8Encoding $false))
}

# The noise patterns (regexes) of noise.json: things Windows and Windows Installer change by themselves.
function Get-E2ENoise([string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return @() }
    $json = Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json
    return @($json.patterns)
}

# What the second snapshot has and the first does not, without the noise. Only the topmost new entry
# of a tree is listed (a new folder, not every file in it).
function Compare-E2ESnapshot($Before, $After, $Noise) {
    $old = New-Object 'System.Collections.Generic.HashSet[string]' ([string[]] @($Before)), ([StringComparer]::OrdinalIgnoreCase)
    $new = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($e in $After) {
        if ($old.Contains($e)) { continue }
        $noisy = $false
        foreach ($p in $Noise) { if ($e -match $p) { $noisy = $true; break } }
        if (-not $noisy) { [void] $new.Add($e) }
    }
    # A container of an entry: the folder of a file ("file:C:\a\b" -> "file:C:\a\"), the key of a
    # value or of a key ("value:HKLM\a|v" -> "key:HKLM\a", "key:HKLM\a\b" -> "key:HKLM\a").
    function Get-Container([string] $e) {
        if ($e -like "file:*") {
            $p = $e.Substring(5).TrimEnd("\")
            $i = $p.LastIndexOf("\")
            if ($i -lt 3) { return $null }
            return "file:" + $p.Substring(0, $i + 1)
        }
        if ($e -like "value:*") { return "key:" + $e.Substring(6).Split("|")[0] }
        if ($e -like "key:*") {
            $p = $e.Substring(4)
            $i = $p.LastIndexOf("\")
            if ($i -lt 0) { return $null }
            return "key:" + $p.Substring(0, $i)
        }
        return $null
    }
    $added = @()
    foreach ($e in $After) {
        if (-not $new.Contains($e)) { continue }
        $c = Get-Container $e
        $underNew = $false
        while ($c) {
            if ($new.Contains($c)) { $underNew = $true; break }
            $c = Get-Container $c
        }
        if (-not $underNew) { $added += $e }
    }
    return $added
}

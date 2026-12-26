# Expected state derived from a package ("expect": "auto"): what `kompou inspect` lists for each
# component, split by whether Windows Installer actually installed the component. Dot-source it after
# Checks.ps1.
#
# Runs in the sandbox, so that folders such as %LOCALAPPDATA% resolve for the sandbox's user.
# Runs on Windows PowerShell 5.1 only, as the sandbox does: the JSON reader below needs System.Web.Extensions, which
# PowerShell 7 (.NET) does not have. Saved as UTF-8 with a BOM.

# Runs `kompou inspect` and returns the report. -Properties: "NAME=value" strings (as for msiexec).
function Get-E2EInspect([string] $Kompou, [string] $Msi, [string[]] $Properties, [string] $OutFile) {
    $cliArgs = @("inspect", $Msi, "-o", $OutFile)
    foreach ($p in @($Properties)) { if ($p) { $cliArgs += "--set"; $cliArgs += $p } }
    # Windows PowerShell 5.1 turns a native program's stderr into errors, which "Stop" would throw.
    $ErrorActionPreference = "Continue"
    $output = & $Kompou @cliArgs 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $OutFile)) { throw "kompou inspect $Msi failed: $output" }
    return ConvertFrom-E2EJson (Get-Content -LiteralPath $OutFile -Raw -Encoding UTF8)
}

# ConvertFrom-Json for kompou inspect's output. Windows Installer properties are case-sensitive, so a
# package can have both FAIL and Fail, which ConvertFrom-Json refuses (PowerShell's properties are
# not). A later key that differs only in case gets " (2)", " (3)" ... appended.
if (-not ("KompouE2EJson" -as [type])) {
    Add-Type -ReferencedAssemblies System.Web.Extensions -TypeDefinition @"
using System;
using System.Collections;
using System.Collections.Generic;
using System.Management.Automation;
using System.Web.Script.Serialization;

public static class KompouE2EJson {
    public static object Parse(string text) {
        var s = new JavaScriptSerializer();
        s.MaxJsonLength = int.MaxValue;
        s.RecursionLimit = 1000;
        return Convert(s.DeserializeObject(text));
    }

    static object Convert(object value) {
        var map = value as IDictionary<string, object>;
        if (map != null) {
            var o = new PSObject();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var e in map) {
                string name = e.Key;
                for (int n = 2; !seen.Add(name); n++) name = e.Key + " (" + n + ")";
                o.Properties.Add(new PSNoteProperty(name, Convert(e.Value)));
            }
            return o;
        }
        var list = value as object[];
        if (list != null) {
            var a = new object[list.Length];
            for (int i = 0; i < list.Length; i++) a[i] = Convert(list[i]);
            return a;
        }
        if (value is decimal) return (double) (decimal) value;
        return value;   // string, bool, int, long or null, as ConvertFrom-Json gives them
    }
}
"@
}
function ConvertFrom-E2EJson([string] $Text) {
    return [KompouE2EJson]::Parse($Text)
}

$script:E2EInstaller = $null
function Get-E2EInstaller {
    if (-not $script:E2EInstaller) { $script:E2EInstaller = New-Object -ComObject WindowsInstaller.Installer }
    return $script:E2EInstaller
}

function Invoke-E2EInstallerProperty([string] $name, [object[]] $arguments) {
    $i = Get-E2EInstaller
    return $i.GetType().InvokeMember($name, [Reflection.BindingFlags]::GetProperty, $null, $i, $arguments)
}

# 5 = installed, -1 = unknown to Windows Installer (MsiQueryProductState).
function Get-E2EProductState([string] $ProductCode) {
    try { return [int](Invoke-E2EInstallerProperty "ProductState" @($ProductCode)) } catch { return -1 }
}

# Component id -> $true when Windows Installer installed it for the product (it has a path).
function Get-E2EInstalledComponents($Inspect) {
    $map = @{}
    $pc = $Inspect.package.productCode
    foreach ($c in @($Inspect.components)) {
        $installed = $false
        if ($c.guid) {
            try { $installed = [bool]("" + (Invoke-E2EInstallerProperty "ComponentPath" @($pc, $c.guid))) } catch { $installed = $false }
        }
        $map[$c.id] = $installed
    }
    return $map
}

# Component id -> $true when an installation with the properties inspect was given installs it,
# without installing anything: its condition holds and one of its features is selected (by default,
# or by ADDLOCAL with the features above, less REMOVE with the features below).
function Get-E2EPredictedComponents($Inspect) {
    $features = @($Inspect.features)
    $parent = @{}; foreach ($f in $features) { $parent[$f.id] = $f.parent }
    $list = { param($v) @("$v" -split "," | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
    $add = & $list $Inspect.properties.ADDLOCAL
    $remove = & $list $Inspect.properties.REMOVE
    $selected = @{}
    foreach ($f in $features) {
        if ($add) { $selected[$f.id] = $add -contains "ALL" } else { $selected[$f.id] = [bool] $f.selectedByDefault }
    }
    foreach ($id in $add) { $p = $id; while ($p -and $selected.ContainsKey($p)) { $selected[$p] = $true; $p = $parent[$p] } }
    foreach ($f in $features) {
        $p = $f.id
        while ($p) { if ($remove -contains $p -or $remove -contains "ALL") { $selected[$f.id] = $false; break }; $p = $parent[$p] }
    }
    $map = @{}
    foreach ($c in @($Inspect.components)) {
        $map[$c.id] = [bool] $c.conditionResult -and [bool] (@($c.features) | Where-Object { $selected[$_] })
    }
    return $map
}

function New-E2ERegistryItem([string] $kind, [string] $actualKey, $view, [string] $pattern) {
    $hive, $key = $actualKey -split "\\", 2
    $target = if ($pattern) { "$actualKey|$pattern" } else { $actualKey }
    $item = New-ExpectItem $kind $target
    $item.hive = $hive; $item.key = $key; $item.view = $view; $item.pattern = $pattern
    return $item
}

# The items each component installs: component id -> list of items, each with .removed (gone after an
# uninstallation, unless the component is permanent).
function Get-E2EComponentItems($Inspect) {
    $byComponent = @{}
    $components = @{}
    foreach ($c in @($Inspect.components)) { $byComponent[$c.id] = New-Object System.Collections.ArrayList; $components[$c.id] = $c }
    function Add-Item([string] $component, $item, [bool] $removed = $true) {
        if (-not $component -or -not $byComponent.ContainsKey($component)) { return }
        $item | Add-Member -NotePropertyName removed -NotePropertyValue $removed -Force
        $item.component = $component
        [void] $byComponent[$component].Add($item)
    }
    foreach ($f in @($Inspect.files)) { Add-Item $f.component (New-ExpectItem "path" $f.path) }
    foreach ($f in @($Inspect.duplicateFiles)) { Add-Item $f.component (New-ExpectItem "path" $f.path) }
    foreach ($f in @($Inspect.fonts)) { Add-Item $f.component (New-ExpectItem "path" $f.path) }
    foreach ($s in @($Inspect.shortcuts)) { Add-Item $s.component (New-ExpectItem "path" $s.path) }
    foreach ($d in @($Inspect.createFolders)) { Add-Item $d.component (New-ExpectItem "path" $d.path.TrimEnd("\")) }
    foreach ($r in @($Inspect.registry)) {
        if ($r.action -eq "write") {
            $pattern = "^" + [regex]::Escape("$($r.name)") + "="
            Add-Item $r.component (New-E2ERegistryItem "registryValue" $r.actualKey 64 $pattern)
        } elseif ($r.action -in @("createKey", "createKeyDeleteOnUninstall")) {
            # A key created on its own can stay when uninstall analysis says so ("+");
            # Set-E2EEmptiedKeys finds those that go all the same.
            $stays = $false
            foreach ($l in @($Inspect.uninstall.leftovers)) {
                if ($l.kind -eq "registry" -and $l.component -eq $r.component -and "$($l.text)".IndexOf($r.key, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $stays = $true }
            }
            Add-Item $r.component (New-E2ERegistryItem "registryKey" $r.actualKey 64 $null) (-not $stays)
        }
    }
    foreach ($e in @($Inspect.environment)) {
        if ($e.operation -ne "set") { continue }
        $scope = if ($e.scope -eq "user") { "User" } else { "Machine" }
        if ($e.part -eq "all") { Add-Item $e.component (New-ExpectItem "environmentVariable" "${scope}:$($e.name)") ([bool] $e.removeOnUninstall) }
        elseif ($e.name -ieq "PATH" -and $e.value) {
            foreach ($entry in ("$($e.value)" -split ";")) {
                if ($entry) { Add-Item $e.component (New-ExpectItem "pathEntry" "${scope}:$($entry.TrimEnd('\'))") ([bool] $e.removeOnUninstall) }
            }
        }
    }
    foreach ($s in @($Inspect.services)) {
        if (-not $s.installed) { continue }
        $deleted = @($s.onUninstall) -contains "delete"
        Add-Item $s.component (New-ExpectItem "service" $s.name) $deleted
        if (@($s.onInstall) -contains "start") { Add-Item $s.component (New-ExpectItem "runningService" $s.name) $deleted }
    }
    foreach ($cls in @($Inspect.comClasses)) {
        $c = $components[$cls.component]
        $view = if ($c -and -not $c.win64) { 32 } else { 64 }
        $item = New-E2ERegistryItem "comClass" "HKCR\CLSID\$($cls.clsid)" $view $null
        $item.target = "$($cls.clsid) (registration)"
        Add-Item $cls.component $item
        if ($cls.context) { Add-Item $cls.component (New-E2ERegistryItem "registryKey" "HKCR\CLSID\$($cls.clsid)\$($cls.context)" $view $null) }
        foreach ($progId in @($cls.progId, $cls.versionIndependentProgId)) {
            if ($progId) { Add-Item $cls.component (New-E2ERegistryItem "registryKey" "HKCR\$progId" 64 $null) }
        }
    }
    foreach ($a in @($Inspect.fileAssociations)) {
        Add-Item $a.component (New-E2ERegistryItem "registryKey" "HKCR\$($a.extension)" 64 $null)
        # The verbs go under the ProgId when there is one, otherwise under the extension.
        $owner = if ($a.progId) { "HKCR\$($a.progId)" } else { "HKCR\$($a.extension)" }
        if ($a.progId) { Add-Item $a.component (New-E2ERegistryItem "registryKey" $owner 64 $null) }
        foreach ($v in @($a.verbs)) { if ($v.verb) { Add-Item $a.component (New-E2ERegistryItem "registryKey" "$owner\shell\$($v.verb)\command" 64 $null) } }
    }
    foreach ($t in @($Inspect.typeLibraries)) { Add-Item $t.component (New-E2ERegistryItem "registryKey" "HKCR\TypeLib\$($t.libId)" 64 $null) }
    # Fonts are registered by their file name under the Fonts key.
    foreach ($f in @($Inspect.fonts)) {
        if (-not $f.path) { continue }
        $pattern = "=" + [regex]::Escape((Split-Path -Leaf $f.path)) + "$"
        $item = New-E2ERegistryItem "registryValue" "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts" 64 $pattern
        $item | Add-Member -NotePropertyName system -NotePropertyValue $true   # a key of Windows: not a container of the package
        Add-Item $f.component $item
    }
    # .ini files that the package writes lines to.
    $iniSeen = @{}
    foreach ($i in @($Inspect.iniFiles)) {
        if (-not $i.path -or $i.action -notin @("addLine", "createLine", "addTag") -or $iniSeen.ContainsKey($i.path)) { continue }
        $iniSeen[$i.path] = $true
        Add-Item $i.component (New-ExpectItem "path" $i.path)
    }
    return $byComponent
}

# Folders and registry keys the package creates for what it installs: the folders of its own
# directories (not the standard ones) that hold an installed item, and the keys of its registry
# values. -Existing: those that already existed before the installation (left out).
function Get-E2EContainerItems($Inspect, $Items, $Existing) {
    $result = @()
    $seen = @{}
    $dirs = @($Inspect.directories | Where-Object { $_.origin -in @("table", "property") -and $_.path } | ForEach-Object { $_.path.TrimEnd("\") })
    foreach ($item in @($Items)) {
        if ($item.kind -eq "path") {
            foreach ($d in $dirs) {
                if ($item.target.StartsWith($d + "\", [StringComparison]::OrdinalIgnoreCase) -and -not $seen.ContainsKey("p|$d")) {
                    $seen["p|$d"] = $true
                    if (-not ($Existing -contains "p|$d")) { $result += New-ExpectItem "path" $d }
                }
            }
        } elseif ($item.kind -in @("registryValue", "registryKey") -and $item.hive -and $item.hive -ne "HKCR" -and -not $item.PSObject.Properties["system"]) {
            # The key of a value, and the keys above it that did not exist before.
            foreach ($k in (Get-E2EKeyChain "$($item.hive)\$($item.key)" ($item.kind -eq "registryValue"))) {
                if ($seen.ContainsKey("k|$k")) { continue }
                $seen["k|$k"] = $true
                if (-not ($Existing -contains "k|$k")) { $result += New-E2ERegistryItem "registryKey" $k 64 $null }
            }
        }
    }
    return $result
}

# A key and the keys above it, down to the second level ("HKCU\Software\A\B" -> itself (when
# -IncludeSelf), "HKCU\Software\A").
function Get-E2EKeyChain([string] $key, [bool] $IncludeSelf = $true) {
    $parts = $key -split "\\"
    $chain = @()
    $last = if ($IncludeSelf) { $parts.Count } else { $parts.Count - 1 }
    for ($n = $last; $n -ge 3; $n--) { $chain += ($parts[0..($n - 1)] -join "\") }
    return $chain
}

# Which of the package's folders and keys exist now (call before installing it).
function Get-E2EExistingContainers($Inspect) {
    $existing = @()
    foreach ($d in @($Inspect.directories | Where-Object { $_.origin -in @("table", "property") -and $_.path })) {
        $p = $d.path.TrimEnd("\")
        if (Test-Path -LiteralPath $p) { $existing += "p|$p" }
    }
    $checked = @{}
    foreach ($r in @($Inspect.registry)) {
        if (-not $r.actualKey) { continue }
        foreach ($k in (Get-E2EKeyChain $r.actualKey $true)) {
            if ($checked.ContainsKey($k)) { continue }
            $checked[$k] = $true
            $hive, $sub = $k -split "\\", 2
            $rk = Open-RegistryKey $hive $sub 64
            if ($rk) { $existing += "k|$k"; $rk.Dispose() }
        }
    }
    return $existing
}

# After an uninstallation: marks the keys of createKey ("+") that are gone as .removed. Windows Installer
# deletes a key that is empty once it has removed a value of it, or of a key below it, whoever
# created the key. So a created key stays only
#   - when the package never had a value there (it stays even when it is empty), or
#   - when it still holds something, e.g. what the program wrote.
# (Measured on Windows 11.)
function Set-E2EEmptiedKeys($ByComponent, $Permanent) {
    $values = @(foreach ($id in $ByComponent.Keys) {
        if (-not $Permanent[$id]) { $ByComponent[$id] | Where-Object { $_.kind -eq "registryValue" -and $_.hive -and $_.removed } }
    })
    foreach ($id in $ByComponent.Keys) {
        if ($Permanent[$id]) { continue }
        foreach ($i in @($ByComponent[$id] | Where-Object { $_.kind -eq "registryKey" -and $_.hive -and -not $_.removed })) {
            $below = @($values | Where-Object {
                $_.hive -eq $i.hive -and "$($_.key)\".StartsWith("$($i.key)\", [StringComparison]::OrdinalIgnoreCase)
            })
            if (-not $below) { continue }
            $k = Open-RegistryKey $i.hive $i.key $i.view
            if ($k) {
                $holdsSomething = $k.ValueCount + $k.SubKeyCount -gt 0
                $k.Dispose()
                # Empty: left behind, unless only another component has the value, which may not have been installed.
                if ($holdsSomething -or -not @($below | Where-Object { $_.component -eq $id })) { continue }
            }
            $i.removed = $true
        }
    }
}

# The expected state after an installation, a repair or a change (-State installed), or after an
# uninstallation (-State removed), or after a failed first installation (-State rolledBack: what an
# uninstallation would keep is not kept then). Returns @{ present = items; absent = items; kept = items }.
# -Installed: component id -> installed, instead of asking Windows Installer (for tests).
function Get-E2EAutoExpectation($Inspect, [string] $State, $Existing = @(), $Installed = $null) {
    $byComponent = Get-E2EComponentItems $Inspect
    $permanent = @{}
    foreach ($c in @($Inspect.components)) { $permanent[$c.id] = [bool] $c.permanent }
    $present = @(); $absent = @(); $kept = @()
    if ($State -eq "installed") {
        $installed = if ($Installed) { $Installed } else { Get-E2EInstalledComponents $Inspect }
        $presentTargets = @{}
        foreach ($id in $byComponent.Keys) {
            if ($installed[$id]) { foreach ($i in $byComponent[$id]) { $present += $i; $presentTargets[$i.target] = $true } }
        }
        foreach ($id in $byComponent.Keys) {
            if ($installed[$id]) { continue }
            foreach ($i in $byComponent[$id]) {
                if ($i.kind -in @("path", "registryValue") -and -not $presentTargets.ContainsKey($i.target)) { $absent += $i }
            }
        }
        $present += Get-E2EContainerItems $Inspect $present $Existing
    } else {
        Set-E2EEmptiedKeys $byComponent $permanent
        $keptTargets = @{}
        foreach ($id in $byComponent.Keys) {
            foreach ($i in $byComponent[$id]) {
                if ($permanent[$id] -or -not $i.removed) { $kept += $i; $keptTargets[$i.target] = $true }
            }
        }
        foreach ($id in $byComponent.Keys) {
            if ($permanent[$id]) { continue }
            foreach ($i in $byComponent[$id]) {
                if ($i.removed -and -not $keptTargets.ContainsKey($i.target) -and $i.kind -ne "runningService") { $absent += $i }
            }
        }
        $all = @(); foreach ($id in $byComponent.Keys) { if (-not $permanent[$id]) { $all += $byComponent[$id] } }
        $containers = Get-E2EContainerItems $Inspect $all $Existing
        if ($State -eq "rolledBack") {
            # The rollback removes these too, unless they were there before. That is known of keys only: the
            # others are not checked (the list of leftovers shows them).
            $absent += @($kept | Where-Object { $_.kind -eq "registryKey" -and $_.hive -and -not ($Existing -contains "k|$($_.hive)\$($_.key)") })
            $kept = @()
        }
        # A folder or key that holds something kept stays.
        foreach ($c in $containers) {
            $holdsKept = $false
            foreach ($k in $kept) {
                $t = if ($k.hive) { "$($k.hive)\$($k.key)" } else { $k.target }
                $ct = if ($c.hive) { "$($c.hive)\$($c.key)" } else { $c.target }
                if ($t.StartsWith($ct, [StringComparison]::OrdinalIgnoreCase)) { $holdsKept = $true }
            }
            if (-not $holdsKept) { $absent += $c }
        }
    }
    return @{ present = $present; absent = $absent; kept = $kept }
}

# Detection script for a Win32 app in Microsoft Intune that installs the Visual C++ v14
# Redistributable ({{ARCH}}), written by extras\vcredist\make-template.bat of Kompou.
#
# The app:     {{REDIST}} packed with the Microsoft Win32 Content Prep Tool (IntuneWinAppUtil.exe)
# Install:     {{REDIST}} /install /quiet /norestart
# Uninstall:   {{REDIST}} /uninstall /quiet /norestart
# Return codes: 0 success, 1638 success (the same or a newer version is installed), 3010 soft reboot
# Detection:   this script (run as a 64-bit process: no)
# Your product's app then names this app as a dependency that is installed automatically.
#
# Intune counts the app as installed when the script exits with 0 and writes to the output.
# The redistributable writes the Version value (e.g. v14.44.35211.00) under HKLM in the 32-bit
# registry view on every Windows ({{CHECKED_ON}}, knowledge\vcredist.json).
$min = [version] "{{MIN_VERSION}}.0.0"
$base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry32)
$key = $base.OpenSubKey("{{REGISTRY_KEY}}")
if ($key) {
    $version = "$($key.GetValue('Version'))"
    if ($version -match '^v?(\d+)\.(\d+)\.(\d+)' -and ([version] "$($Matches[1]).$($Matches[2]).$($Matches[3])") -ge $min) {
        Write-Output "Visual C++ v14 Redistributable ({{ARCH}}) $version"
        exit 0
    }
}
exit 1

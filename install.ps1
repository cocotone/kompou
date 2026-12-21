# Installs Kompou on Windows, in your user profile (no administrator):
#
#   irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
#
# Settings, as environment variables (set them first, e.g. $env:KOMPOU_VERSION = "0.14.0"):
#   KOMPOU_VERSION           the release to install (default: the latest)
#   KOMPOU_INSTALL           where to install (default: %LOCALAPPDATA%\Programs\Kompou)
#   KOMPOU_ARCH              x64, x86 or arm64 (default: the CPU of Windows)
#   KOMPOU_NO_MODIFY_PATH=1  do not add the folder to your user PATH
#   KOMPOU_RELEASES_URL      replaces https://github.com/cocotone/kompou/releases (a mirror with the same layout:
#                            <url>/latest redirecting to <url>/tag/v<version>, the files in <url>/download/v<version>/)
# Run as a file, the same as arguments:
#   powershell -ExecutionPolicy Bypass -File install.ps1 [-Version 0.14.0] [-Dir C:\tools\kompou] [-Arch x64]
#                                                        [-NoModifyPath]
#
# What it does:
#   1. picks the zip of the GitHub release for the CPU: kompou-<version>-win-<x64|x86|arm64>.zip (kompou.exe,
#      kompou-gui.exe, esbuild.exe, docs, examples, extras)
#   2. checks its SHA-256 against SHA256SUMS-windows.txt of the same release (SHA256SUMS.txt in 1.3.0 and earlier
#      releases), and shows who signed kompou.exe
#   3. unpacks it into the folder, replacing an earlier installation made by this script (a folder that exists and
#      was not made by it is left alone: the script stops)
#   4. adds the folder to PATH: in GitHub Actions through $env:GITHUB_PATH, elsewhere in the user PATH (the
#      registry, HKCU\Environment) and in this PowerShell
# To uninstall: remove the folder, and the folder from the user PATH (Settings > System > About > Advanced system
# settings > Environment Variables).
# Runs on Windows PowerShell 5.1 and PowerShell 7. A failure is an error, which ends a -File run with exit code 1
# and leaves the PowerShell of `irm | iex` open.

function Install-Kompou {
  $ErrorActionPreference = "Stop"
  $ProgressPreference = "SilentlyContinue"  # Windows PowerShell 5.1 downloads far more slowly with the progress bar
  $marker = ".kompou-install"
  function Say([string] $message) { Write-Host "kompou-install: $message" }
  function Fail([string] $message) { throw "kompou-install: $message" }

  # ---- settings: the environment, then the arguments of a -File run
  $version = "$env:KOMPOU_VERSION"
  $dir = "$env:KOMPOU_INSTALL"
  $arch = "$env:KOMPOU_ARCH"
  $modifyPath = -not ($env:KOMPOU_NO_MODIFY_PATH -and $env:KOMPOU_NO_MODIFY_PATH -ne "0")
  $releases = if ($env:KOMPOU_RELEASES_URL) { $env:KOMPOU_RELEASES_URL } else { "https://github.com/cocotone/kompou/releases" }
  $releases = $releases.TrimEnd("/")
  for ($i = 0; $i -lt $args.Count; $i++) {
    $a = "$($args[$i])"
    switch -Regex ($a) {
      "^-(Version|Dir|Arch)$" {
        if ($i + 1 -ge $args.Count) { Fail "$a needs a value" }
        $value = "$($args[++$i])"
        switch ($Matches[1]) { "Version" { $version = $value } "Dir" { $dir = $value } "Arch" { $arch = $value } }
      }
      "^-NoModifyPath$" { $modifyPath = $false }
      default { Fail "unknown argument $a (-Version, -Dir, -Arch, -NoModifyPath)" }
    }
  }
  $version = $version.Trim().TrimStart("v")
  if (-not $dir) {
    if (-not $env:LOCALAPPDATA) { Fail "LOCALAPPDATA is not set; choose a folder with KOMPOU_INSTALL" }
    $dir = Join-Path $env:LOCALAPPDATA "Programs\Kompou"
  }
  $dir = [System.IO.Path]::GetFullPath($dir).TrimEnd("\")

  # ---- the zip for this CPU: the CPU of Windows, also from a 32-bit or emulated PowerShell
  if (-not $arch) {
    $native = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment").PROCESSOR_ARCHITECTURE
    $arch = switch ($native) { "AMD64" { "x64" } "ARM64" { "arm64" } "x86" { "x86" } default { Fail "no zip for the CPU $native" } }
  }
  $arch = $arch.ToLower()
  if ($arch -notin @("x64", "x86", "arm64")) { Fail "unknown architecture '$arch' (x64, x86 or arm64)" }

  # GitHub needs TLS 1.2, which Windows PowerShell 5.1 does not always offer by default.
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

  # ---- the version: the tag that <releases>/latest redirects to
  if (-not $version) {
    try {
      $request = [System.Net.WebRequest]::Create("$releases/latest")
      $request.Method = "HEAD"
      $request.AllowAutoRedirect = $false
      $response = $request.GetResponse()
      $location = $response.Headers["Location"]
      $response.Close()
    } catch {
      Fail "no release found at $releases (or it cannot be reached): $($_.Exception.Message)"
    }
    if ("$location" -notmatch "/tag/v([^/]+)$") { Fail "no release found at $releases" }
    $version = $Matches[1]
  }
  if ($version -notmatch "^\d+\.\d+\.\d+") { Fail "unexpected version '$version' (expected x.y.z)" }

  # ---- the folder: new, empty, or an earlier installation made by this script
  if (-not (Split-Path -Parent $dir)) { Fail "cannot install into $dir" }
  if (Test-Path -LiteralPath $dir) {
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) { Fail "$dir exists and is not a folder" }
    $made = Test-Path -LiteralPath (Join-Path $dir $marker) -PathType Leaf
    if (-not $made -and (Get-ChildItem -LiteralPath $dir -Force | Select-Object -First 1)) {
      Fail "$dir exists and was not made by this script; remove it, or choose another folder with KOMPOU_INSTALL"
    }
  }
  $file = "kompou-$version-win-$arch.zip"
  $sums = "SHA256SUMS-windows.txt"
  $base = "$releases/download/v$version"

  $tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("kompou-install-" + [guid]::NewGuid().ToString("N"))
  $stage = $null
  New-Item -ItemType Directory $tmp | Out-Null
  try {
    # ---- download and check
    Say "downloading $file (Kompou $version)"
    try { Invoke-WebRequest "$base/$file" -OutFile (Join-Path $tmp $file) -UseBasicParsing }
    catch { Fail "cannot download $base/$file (is there a $arch zip in release v$version?): $($_.Exception.Message)" }
    try { Invoke-WebRequest "$base/$sums" -OutFile (Join-Path $tmp $sums) -UseBasicParsing }
    catch {
      # Releases 1.3.0 and earlier name the file SHA256SUMS.txt.
      $first = $_.Exception.Message
      $sums = "SHA256SUMS.txt"
      try { Invoke-WebRequest "$base/$sums" -OutFile (Join-Path $tmp $sums) -UseBasicParsing }
      catch { Fail "cannot download $base/SHA256SUMS-windows.txt ($first) or $base/$sums`: $($_.Exception.Message)" }
    }
    $expected = $null
    foreach ($line in Get-Content (Join-Path $tmp $sums)) {
      $parts = $line.Trim() -split "\s+", 2
      if ($parts.Count -eq 2 -and $parts[1].TrimStart("*") -eq $file) { $expected = $parts[0].ToLower(); break }
    }
    if (-not $expected) { Fail "$sums does not list $file" }
    $actual = (Get-FileHash (Join-Path $tmp $file) -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $expected) { Fail "SHA-256 of $file is $actual, but $sums says $expected" }
    Say "SHA-256 checked against $sums"

    # ---- unpack next to the folder, then put it in place
    $parent = Split-Path -Parent $dir
    New-Item -ItemType Directory -Force $parent | Out-Null
    $stage = Join-Path $parent (".kompou-install." + [guid]::NewGuid().ToString("N").Substring(0, 8))
    $new = Join-Path $stage "new"
    New-Item -ItemType Directory $new | Out-Null
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    try { [System.IO.Compression.ZipFile]::ExtractToDirectory((Join-Path $tmp $file), $new) }
    catch { Fail "cannot unpack $file`: $($_.Exception.Message)" }
    foreach ($f in "kompou.exe", "esbuild.exe") {
      if (-not (Test-Path -LiteralPath (Join-Path $new $f) -PathType Leaf)) { Fail "$file has no $f" }
    }
    Set-Content -LiteralPath (Join-Path $new $marker) -Value $version -Encoding Ascii

    $signature = Get-AuthenticodeSignature (Join-Path $new "kompou.exe")
    if ($signature.Status -eq "Valid") { Say "kompou.exe is signed by $($signature.SignerCertificate.Subject)" }
    else { Write-Warning "kompou-install: kompou.exe has no valid signature ($($signature.Status))" }

    if (Test-Path -LiteralPath $dir) {
      $old = Join-Path $stage "previous"
      try { Move-Item -LiteralPath $dir $old }
      catch { Fail "cannot move the earlier installation out of $dir (close kompou-gui and anything running from it): $($_.Exception.Message)" }
      try { Move-Item -LiteralPath $new $dir }
      catch {
        Move-Item -LiteralPath $old $dir -ErrorAction SilentlyContinue
        Fail "cannot move the new installation to $dir`: $($_.Exception.Message)"
      }
    } else {
      try { Move-Item -LiteralPath $new $dir }
      catch { Fail "cannot move the new installation to $dir`: $($_.Exception.Message)" }
    }
  } finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    if ($stage) { Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue }
  }

  $kompou = Join-Path $dir "kompou.exe"
  $installed = & $kompou --version 2>&1
  if ($LASTEXITCODE -ne 0) { Fail "$kompou does not run: $installed" }
  Say "installed $installed in $dir"

  # ---- PATH
  $sameDir = { param($p) $p -and ([Environment]::ExpandEnvironmentVariables($p).TrimEnd("\") -eq $dir) }
  if ($env:GITHUB_PATH) {
    $dir | Out-File -FilePath $env:GITHUB_PATH -Encoding utf8 -Append
    Say "added $dir to PATH for the next steps of the job (`$env:GITHUB_PATH)"
  } elseif (-not $modifyPath) {
    Say "add $dir to PATH to run kompou"
  } else {
    # The user PATH as it is stored (REG_EXPAND_SZ, %...% not expanded), so that its other entries stay as they are.
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("Environment", $true)
    try {
      $stored = $key.GetValue("Path", "", [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
      $entries = @("$stored" -split ";" | Where-Object { $_ })
      if (-not ($entries | Where-Object { & $sameDir $_ })) {
        $key.SetValue("Path", (($entries + $dir) -join ";"), [Microsoft.Win32.RegistryValueKind]::ExpandString)
        Say "added $dir to your user PATH"
        # Tell Explorer, so that programs started from now on see the new PATH.
        try {
          if (-not ("KompouInstall.Native" -as [type])) {
            Add-Type -Namespace KompouInstall -Name Native -MemberDefinition @"
[DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint Msg, UIntPtr wParam, string lParam, uint fuFlags, uint uTimeout, out UIntPtr lpdwResult);
"@
          }
          $result = [UIntPtr]::Zero
          [KompouInstall.Native]::SendMessageTimeout([IntPtr]0xffff, 0x1A, [UIntPtr]::Zero, "Environment", 2, 5000, [ref] $result) | Out-Null
        } catch {
          Say "open a new terminal to use kompou (could not tell Windows that PATH changed)"
        }
      }
    } finally {
      $key.Close()
    }
    if (-not (@($env:Path -split ";") | Where-Object { & $sameDir $_ })) { $env:Path = "$env:Path;$dir" }
    Say "kompou is on PATH in this PowerShell and in terminals opened from now on"
  }
  Say "next: kompou init my-installer"
}

Install-Kompou @args

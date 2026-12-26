# Drives the installer dialogs of a package through a scripted path and takes screenshots.
#
#   pwsh tests/smoke/uiwalk.ps1 -Arguments "/i", "out/app.msi" -OutDir shots -Steps `
#        "shot:welcome", "click:Next", "click:I agree to these license terms", "click:Next", `
#        "click:Install", "wait:Finish", "shot:finish", "click:Finish" -ExpectExitCode 0
#
# Steps (controls are matched by their text without the & mnemonic, e.g. "Next", "Install"):
#   shot:<name>    save a PNG of the active installer dialog as <OutDir>/<name>.png
#   click:<text>   wait until a visible, enabled control with that text exists, then click it
#                  (buttons, check boxes and radio buttons)
#   wait:<text>    wait until a visible, enabled control with that text exists
#   gone:<text>    wait until no visible control with that text exists
#   sleep:<ms>     pause
# The installer runs with full UI (msiexec <Arguments> /l*v <OutDir>/<log>). The script fails when a
# step times out or msiexec exits with a code other than -ExpectExitCode.
param(
    [Parameter(Mandatory)] [string[]] $Arguments,
    [Parameter(Mandatory)] [string[]] $Steps,
    [string] $OutDir = "ui-shots",
    [string] $Log = "uiwalk.log",
    [int] $ExpectExitCode = 0,
    [int] $TimeoutSeconds = 120
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

# The C# part only wraps Win32 and is compiled with Add-Type's default references. Passing
# -ReferencedAssemblies would shrink that set to a minimum on PowerShell 7 (no Regex, no HashSet), and
# System.Drawing.Common's own references differ between .NET versions, so the bitmap work stays in
# PowerShell, where System.Drawing binds at run time on both Windows PowerShell 5.1 and PowerShell 7.
Add-Type -AssemblyName System.Drawing
if (-not ("KompouUiWalk" -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

public static class KompouUiWalk {
    delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr hwnd, StringBuilder sb, int max);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT r);
    [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr hwnd);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    const uint BM_CLICK = 0x00F5;

    static string ClassOf(IntPtr h) { var sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
    static string TextOf(IntPtr h) { var sb = new StringBuilder(4096); GetWindowText(h, sb, 4096); return sb.ToString(); }

    /// "&Next" -> "Next", "次へ(&N)" -> "次へ", "B&rowse..." -> "Browse...".
    public static string Plain(string s) { return Regex.Replace(s, @"\(&.\)", "").Replace("&", "").Trim(); }

    /// The installer dialog the user would interact with: visible, enabled, owned by a process in `pids`.
    public static IntPtr ActiveDialog(int[] pids) {
        IntPtr found = IntPtr.Zero;
        var set = new HashSet<int>(pids);
        EnumWindows((h, l) => {
            uint pid; GetWindowThreadProcessId(h, out pid);
            if (!set.Contains((int)pid) || !IsWindowVisible(h) || !IsWindowEnabled(h)) return true;
            string c = ClassOf(h);
            if (c == "MsiDialogCloseClass" || c == "MsiDialogNoCloseClass") { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static IntPtr FindControl(IntPtr dialog, string text) {
        IntPtr found = IntPtr.Zero;
        string want = Plain(text);
        EnumChildWindows(dialog, (h, l) => {
            if (IsWindowVisible(h) && IsWindowEnabled(h) && Plain(TextOf(h)) == want) { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static string Describe(IntPtr dialog) {
        var sb = new StringBuilder();
        sb.AppendLine("dialog '" + TextOf(dialog) + "' (" + ClassOf(dialog) + ")");
        EnumChildWindows(dialog, (h, l) => {
            sb.AppendLine("  " + ClassOf(h) + (IsWindowVisible(h) ? "" : " [hidden]") + (IsWindowEnabled(h) ? "" : " [disabled]") +
                          " '" + TextOf(h).Replace("\r", " ").Replace("\n", " ") + "'");
            return true;
        }, IntPtr.Zero);
        return sb.ToString();
    }

    public static void Click(IntPtr control) { PostMessage(control, BM_CLICK, IntPtr.Zero, IntPtr.Zero); }

    /// Width and height of the window, for the bitmap Save-Shot draws it into.
    public static int[] Size(IntPtr hwnd) {
        RECT r; GetWindowRect(hwnd, out r);
        return new int[] { r.Right - r.Left, r.Bottom - r.Top };
    }

    /// Draws the window into a device context (PW_RENDERFULLCONTENT).
    public static void Render(IntPtr hwnd, IntPtr hdc) { PrintWindow(hwnd, hdc, 2); }
}
"@
}

function Save-Shot([IntPtr] $hwnd, [string] $path) {
    $w, $h = [KompouUiWalk]::Size($hwnd)
    $bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $hdc = $g.GetHdc()
            try { [KompouUiWalk]::Render($hwnd, $hdc) } finally { $g.ReleaseHdc($hdc) }
        } finally { $g.Dispose() }
        $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally { $bmp.Dispose() }
}

$log = Join-Path $OutDir $Log
$proc = Start-Process msiexec.exe -ArgumentList ($Arguments + @("/l*v", "`"$log`"")) -PassThru
$deadline = { (Get-Date).AddSeconds($TimeoutSeconds) }

function Get-Dialog([datetime] $until) {
    while ((Get-Date) -lt $until) {
        $pids = @(Get-Process msiexec -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
        if ($pids.Count) {
            $d = [KompouUiWalk]::ActiveDialog([int[]]$pids)
            if ($d -ne [IntPtr]::Zero) { return $d }
        }
        if ($proc.HasExited) { throw "msiexec exited (code $($proc.ExitCode)) while waiting for a dialog" }
        Start-Sleep -Milliseconds 200
    }
    throw "no installer dialog appeared"
}

function Wait-Control([string] $text) {
    $until = & $deadline
    while ((Get-Date) -lt $until) {
        $d = Get-Dialog $until
        $c = [KompouUiWalk]::FindControl($d, $text)
        if ($c -ne [IntPtr]::Zero) { return @($d, $c) }
        Start-Sleep -Milliseconds 250
    }
    $d = Get-Dialog (Get-Date).AddSeconds(2)
    throw "timed out waiting for '$text'. Current dialog:`n$([KompouUiWalk]::Describe($d))"
}

try {
    foreach ($step in $Steps) {
        $kind, $arg = $step -split ":", 2
        Write-Host "step $step"
        switch ($kind) {
            "shot" {
                Start-Sleep -Milliseconds 600  # let the dialog finish painting
                $d = Get-Dialog (& $deadline)
                Save-Shot $d (Join-Path $OutDir "$arg.png")
            }
            "click" { $d, $c = Wait-Control $arg; [KompouUiWalk]::Click($c); Start-Sleep -Milliseconds 400 }
            "wait" { $null = Wait-Control $arg }
            "gone" {
                $until = & $deadline
                $gone = $false
                while (-not $gone -and (Get-Date) -lt $until) {
                    $d = Get-Dialog $until
                    $gone = [KompouUiWalk]::FindControl($d, $arg) -eq [IntPtr]::Zero
                    if (-not $gone) { Start-Sleep -Milliseconds 250 }
                }
                if (-not $gone) { throw "timed out waiting for '$arg' to go. Current dialog:`n$([KompouUiWalk]::Describe($d))" }
            }
            "sleep" { Start-Sleep -Milliseconds ([int]$arg) }
            default { throw "unknown step '$step'" }
        }
    }
    if (-not $proc.WaitForExit($TimeoutSeconds * 1000)) { throw "msiexec did not exit" }
    if ($proc.ExitCode -ne $ExpectExitCode) { throw "msiexec exit code $($proc.ExitCode), expected $ExpectExitCode (log: $log)" }
    Write-Host "OK: msiexec exit code $($proc.ExitCode)"
} catch {
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    throw
}

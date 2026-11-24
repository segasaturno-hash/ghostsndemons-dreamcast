param([string]$Elf, [string]$Shot, [int]$Wait = 12, [switch]$Keep, [int]$Extra = 0, [int]$ExtraMs = 600)
# -Extra n: n capturas mas, cada ExtraMs, como <Shot>_1.png, <Shot>_2.png...
# Lanza Flycast con un .elf, espera, captura SOLO la ventana del juego (PrintWindow,
# aunque este tapada) y guarda el texto de la consola serie de Flycast en <Shot>.txt.
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class W {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public static IntPtr FindGameWindow(uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p == pid && IsWindowVisible(h)) {
        var sb = new StringBuilder(256); GetWindowText(h, sb, 256);
        string t = sb.ToString();
        if (t.StartsWith("Flycast") && !t.Contains("Serial")) { found = h; return false; }
      }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@
[W]::SetProcessDPIAware() | Out-Null
$fc = "E:\Emulators\flycast-2.7"
Get-Process flycast -ErrorAction SilentlyContinue | Stop-Process -Force
$p = Start-Process "$fc\flycast.exe" -ArgumentList "`"$Elf`"" -WorkingDirectory $fc -PassThru
Start-Sleep $Wait

# texto de la consola serie (proceso aparte: hay que adjuntarse a la consola de Flycast)
$txt = [IO.Path]::ChangeExtension($Shot, ".txt")
powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "read_console.ps1") -ProcId $p.Id -Out $txt

# ventana del juego
$h = [W]::FindGameWindow([uint32]$p.Id)
function Capture($file) {
  $r = New-Object W+RECT
  [W]::GetWindowRect($h, [ref]$r) | Out-Null
  $w = $r.R - $r.L; $hh = $r.B - $r.T
  $bmp = New-Object System.Drawing.Bitmap $w, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [W]::PrintWindow($h, $hdc, 2) | Out-Null
  $g.ReleaseHdc($hdc)
  $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
  "captura $w x $hh -> $file"
}
if ($h -ne [IntPtr]::Zero) {
  Capture $Shot
  for ($i = 1; $i -le $Extra; $i++) {
    Start-Sleep -Milliseconds $ExtraMs
    Capture ($Shot -replace '\.png$', "_$i.png")
  }
} else { "no encuentro la ventana del juego" }
"serie -> $txt"
if (-not $Keep) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }

# Installs the real package, runs it beside a test player and looks at the result.
# usage: windows-live.ps1 SETUP TESTS SHOTS
param([string]$Setup, [string]$Tests, [string]$Shots)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class Win {
  public delegate bool Each(IntPtr w, IntPtr p);
  public struct Point { public int X, Y; }
  public struct Rect { public int L, T, R, B; }
  [DllImport("user32")] public static extern bool EnumWindows(Each e, IntPtr p);
  [DllImport("user32")] public static extern uint GetWindowThreadProcessId(IntPtr w, out uint pid);
  [DllImport("user32")] public static extern bool IsWindowVisible(IntPtr w);
  [DllImport("user32")] public static extern bool GetWindowRect(IntPtr w, out Rect r);
  [DllImport("user32")] public static extern IntPtr WindowFromPoint(Point p);
  [DllImport("user32")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr Style(IntPtr w, int i);
  public static IntPtr Card(uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((w, p) => { uint o; GetWindowThreadProcessId(w, out o); Rect r;
      if (o == pid && IsWindowVisible(w) && GetWindowRect(w, out r) && r.R - r.L > 300) found = w; return true; }, IntPtr.Zero);
    return found;
  }
}
"@
New-Item -ItemType Directory -Force $Shots | Out-Null
$failed = 0
function Check($ok, $what) { if ($ok) { "ok   $what" } else { "FAIL $what"; $script:failed++ } }
function Shot($name) {
  $s = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $b = New-Object System.Drawing.Bitmap $s.Width, $s.Height
  $g = [System.Drawing.Graphics]::FromImage($b)
  $g.CopyFromScreen($s.Location, [System.Drawing.Point]::Empty, $s.Size)
  $b.Save("$Shots\$name.png"); $g.Dispose(); return $b
}
# A plain window behind the card shows whether its corners are really transparent.
$back = Start-Process powershell -PassThru -WindowStyle Hidden -ArgumentList '-Command', 'Add-Type -AssemblyName System.Windows.Forms; $f = New-Object Windows.Forms.Form; $f.WindowState = "Maximized"; $f.FormBorderStyle = "None"; $f.BackColor = "SeaGreen"; $f.Text = "Backdrop"; [void]$f.ShowDialog()'
$env:HUM_DEMO = "75"
$player = Start-Process $Tests -ArgumentList "demo" -PassThru -WindowStyle Hidden
$env:HUM_DEMO = ""
Start-Sleep 4

$p = Start-Process $Setup -ArgumentList "/S" -PassThru -Wait
$hum = "$env:LOCALAPPDATA\Programs\HUM\hum.exe"
Check ($p.ExitCode -eq 0 -and (Test-Path $hum)) "silent install"
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot" # Only what the package brought along.
[void][Win]::SetCursorPos(5, 600)
$before = [Win]::GetForegroundWindow()
$empty = Shot "before"
$main = Start-Process $hum -ArgumentList "start" -PassThru
Start-Sleep 8
Check (-not $main.HasExited) "hum is running"
$card = [Win]::Card($main.Id)
Check ($card -ne [IntPtr]::Zero) "card is visible"
Check ([Win]::GetForegroundWindow() -eq $before) "the card did not take focus"
$r = New-Object Win+Rect; [void][Win]::GetWindowRect($card, [ref]$r)
"card window $($r.L),$($r.T) - $($r.R),$($r.B)"
$image = Shot "compact"
# The same pixels before HUM started, so a wallpaper gradient does not matter.
$corner = $image.GetPixel($r.L + 3, $r.T + 3); $was = $empty.GetPixel($r.L + 3, $r.T + 3)
Check ($corner -eq $was) "transparent around the card ($corner / $was)"
$middle = $image.GetPixel($r.L + 200, $r.T + 50)
Check ($middle -ne $empty.GetPixel($r.L + 200, $r.T + 50) -and ($middle.R + $middle.G + $middle.B) -gt 0) "the card is painted ($middle)"

$x = $r.L + 200; $y = $r.T + 60
$at = New-Object Win+Point; $at.X = $x; $at.Y = $y
$p = Start-Process $hum -ArgumentList "safe" -PassThru -Wait
[void][Win]::SetCursorPos($x, $y); Start-Sleep 1
Check ([Win]::WindowFromPoint($at) -ne $card) "safe mode lets clicks through"
[void][Win]::SetCursorPos(5, 600)
$p = Start-Process $hum -ArgumentList "expand" -PassThru -Wait
Check ($p.ExitCode -eq 0) "expand from the command line"
[void][Win]::SetCursorPos($x, $y); Start-Sleep 2
Check ([Win]::WindowFromPoint($at) -eq $card) "the open panel takes the pointer"
[void](Shot "pinned")
$edge = New-Object Win+Point; $edge.X = $r.L + 3; $edge.Y = $r.T + 3
[void][Win]::SetCursorPos($edge.X, $edge.Y); Start-Sleep 1
Check ([Win]::WindowFromPoint($edge) -ne $card) "the glow margin lets clicks through"
$main.Refresh()
"memory $([int]($main.WorkingSet64 / 1MB)) MB, CPU $([int]$main.TotalProcessorTime.TotalSeconds) s"

[void](Start-Process $hum -ArgumentList "settings" -PassThru)
Start-Sleep 10
[void](Shot "settings")
# The worst case for an update: another settings window that is only just starting.
[void](Start-Process $hum -ArgumentList "settings" -PassThru)
$p = Start-Process "$env:LOCALAPPDATA\Programs\HUM\uninstall.exe" -ArgumentList "/S" -PassThru -Wait
for ($i = 0; $i -lt 40 -and (Test-Path $hum); $i++) { Start-Sleep -Milliseconds 500 }
Check (-not (Test-Path (Split-Path $hum))) "uninstall removes everything, even while running"
Check (-not (Get-Process hum -ErrorAction SilentlyContinue)) "no process left"
Stop-Process $back, $player -ErrorAction SilentlyContinue
exit $failed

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
  [DllImport("user32")] public static extern void mouse_event(uint what, int x, int y, uint data, IntPtr extra);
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
# Real input. Asking which window is under the pointer does not prove that the
# window reacts to it.
function PointAt($x, $y) {
  foreach ($d in 6, 3, 0) { [void][Win]::SetCursorPos($x - $d, $y); [Win]::mouse_event(1, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 70 }
}
function Press { [Win]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 90 }
function Release { [Win]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 90 }
function Under($x, $y) { $p = New-Object Win+Point; $p.X = $x; $p.Y = $y; return [Win]::WindowFromPoint($p) -eq $card }
function Count { return @(Get-Process hum -ErrorAction SilentlyContinue).Count }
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
# This spot belongs to the card only while it is open.
$low = $r.T + 150
PointAt $x $low; Start-Sleep 1
Check (-not (Under $x $low)) "the compact card leaves the space below it free"
PointAt $x $y; Start-Sleep 2
PointAt $x $low; Start-Sleep -Milliseconds 150
Check (Under $x $low) "hovering opens the card"
[void](Shot "hover")
PointAt 5 600; Start-Sleep 2
PointAt $x $low; Start-Sleep -Milliseconds 300
Check (-not (Under $x $low)) "leaving closes it again"
PointAt 5 600
$at = New-Object Win+Point; $at.X = $x; $at.Y = $y
$p = Start-Process $hum -ArgumentList "safe" -PassThru -Wait
[void][Win]::SetCursorPos($x, $y); Start-Sleep 1
Check ([Win]::WindowFromPoint($at) -ne $card) "safe mode lets clicks through"
PointAt ($r.L + 277) ($r.T + 121); Press; Release; Start-Sleep 3
Check ((Count) -eq 1) "a click in safe mode does not reach HUM"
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

PointAt ($r.L + 150) ($r.T + 60); Press
for ($i = 1; $i -le 12; $i++) { [void][Win]::SetCursorPos($r.L + 150 - 10 * $i, $r.T + 60 + 8 * $i); Start-Sleep -Milliseconds 40 }
Start-Sleep -Milliseconds 200; Release; Start-Sleep -Milliseconds 400
$to = New-Object Win+Rect; [void][Win]::GetWindowRect($card, [ref]$to)
Check ([Math]::Abs($to.L - $r.L + 120) -le 3 -and [Math]::Abs($to.T - $r.T - 96) -le 3) "dragging moves the card ($($to.L - $r.L), $($to.T - $r.T))"
[void](Shot "dragged")
PointAt ($to.L + 277) ($to.T + 121); Press; Release
for ($i = 0; $i -lt 20 -and (Count) -lt 2; $i++) { Start-Sleep -Milliseconds 500 }
Check ((Count) -eq 2) "clicking the settings button opens settings"
if ((Count) -lt 2) { [void](Start-Process $hum -ArgumentList "settings" -PassThru) }
Start-Sleep 10
[void](Shot "settings")
# What HUM starts when you click Update, while both of its windows are open.
$old = @(Get-Process hum).Id
$p = Start-Process $Setup -ArgumentList "/S /UPDATE /D=$(Split-Path $hum)" -PassThru
# Not -Wait: that also waits for the HUM which the installer starts.
[void]$p.Handle; [void]$p.WaitForExit(60000)
for ($i = 0; $i -lt 30 -and (Count) -lt 1; $i++) { Start-Sleep -Milliseconds 500 }
Start-Sleep 4
$new = @(Get-Process hum -ErrorAction SilentlyContinue)
Check ($p.HasExited -and $p.ExitCode -eq 0 -and $new.Count -eq 1 -and $old -notcontains $new[0].Id) "an update replaces HUM and starts it again"
$card = if ($new.Count) { [Win]::Card($new[0].Id) } else { [IntPtr]::Zero }
$after = New-Object Win+Rect; [void][Win]::GetWindowRect($card, [ref]$after)
Check ($card -ne [IntPtr]::Zero -and $after.L -eq $to.L -and $after.T -eq $to.T) "the card is back where it was"
[void](Start-Process $hum -ArgumentList "settings" -PassThru)
# The worst case for an update: another settings window that is only just starting.
[void](Start-Process $hum -ArgumentList "settings" -PassThru)
$p = Start-Process "$env:LOCALAPPDATA\Programs\HUM\uninstall.exe" -ArgumentList "/S" -PassThru -Wait
for ($i = 0; $i -lt 40 -and (Test-Path $hum); $i++) { Start-Sleep -Milliseconds 500 }
Check (-not (Test-Path (Split-Path $hum))) "uninstall removes everything, even while running"
Check (-not (Get-Process hum -ErrorAction SilentlyContinue)) "no process left"
Stop-Process $back, $player -ErrorAction SilentlyContinue
exit $failed

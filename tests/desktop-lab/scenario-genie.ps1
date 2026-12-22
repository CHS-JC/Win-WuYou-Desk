# Every way a window can be minimized: each has to pour into its icon.
Start-Atrium @{ genieMinimize = $true; genieSpeed = 'slow' }
function Pours([string]$how, [IntPtr]$h, [scriptblock]$act) {
    [void][Lab.Native]::ForceForeground($h)
    [Lab.Native]::Glide(500, 330, 150); Start-Sleep -Milliseconds 1600
    $before = (CoreLog).Length
    & $act
    Burst $how 700
    [void](Until { [Lab.Native]::IsMinimized($h) } 2500); Start-Sleep -Milliseconds 900
    $log = (CoreLog).Substring($before)
    $id = '{0:X16}' -f $h.ToInt64()
    Check "$how`: minimized" ([Lab.Native]::IsMinimized($h)) ''
    $said = ($log -split "`n" | Where-Object { $_ -match 'genie' } | Select-Object -Last 4) -join ' / '
    Check "$how`: pours into its icon" ($log -match "genie: minimize of $id, first frame") $said
    [Lab.Native]::Show($h, 9); Start-Sleep -Milliseconds 700
}
$red = Open-App Red 300 90 560 380
Pours 'button' $red { $r = [Lab.Native]::Frame($red); [Lab.Native]::Click($r.Right - 118, $r.Top + 14) }
Pours 'button-quick' $red { $r = [Lab.Native]::Frame($red); [Lab.Native]::Click($r.Right - 118, $r.Top + 14, 0) }
Pours 'win-down' $red { [Lab.Native]::Keys(0x5B, 0x28) }
Pours 'win-m' $red { [Lab.Native]::Keys(0x5B, 0x4D) }
Pours 'app-itself' $red { $r = [Lab.Native]::Frame($red); [Lab.Native]::Click($r.Left + 80, $r.Top + 62) }
$n = Start-Process notepad -PassThru; Start-Sleep -Seconds 3
$note = [Lab.Native]::MainWindow($n.Id)
if ($note -eq [IntPtr]::Zero) {
    $np = Get-Process notepad -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($np) { $note = [Lab.Native]::MainWindow($np.Id) }
}
if ($note -ne [IntPtr]::Zero) { Pours 'notepad-button' $note { $r = [Lab.Native]::Frame($note); [Lab.Native]::Click($r.Right - 118, $r.Top + 14) } }
Start-Process explorer 'C:\Windows'; Start-Sleep -Seconds 4
$ex = [Lab.Native]::Foreground()
Note "explorer: $([Lab.Native]::Title($ex))"
Pours 'explorer-button' $ex { $r = [Lab.Native]::Frame($ex); [Lab.Native]::Click($r.Right - 118, $r.Top + 14) }
[Lab.Native]::Show($ex, 6)

# As most people use Windows: every window maximized. The strip has to be in view and usable all the same.
Start-Atrium @{ stageManager = $true; genieMinimize = $true; stageMinimize = $true }
$red = Open-App Red 420 90 520 360 maximized
$green = Open-App Green 460 130 520 360 maximized
$blue = Open-App Blue 380 110 520 360 maximized
[Lab.Native]::Glide([int]([Lab.Native]::ScreenW / 2), 300, 200); Start-Sleep -Milliseconds 1200
Shot 'three-maximized'
$strip = [Lab.Native]::Named('Atrium Stage Manager')
Check 'the strip is out beside a maximized window' ([Lab.Native]::Visible($strip)) ''
$b = [Lab.Native]::Frame($blue); $f = [Lab.Native]::Frame($strip)
Check 'the maximized window leaves the strip its place' ($b.Left -ge $f.Right - 60) "window from $($b.Left), strip to $($f.Right)"
$cx = $f.Left + [int](($f.Right - $f.Left) * 0.45); $mid = [int](($f.Top + $f.Bottom) / 2)
[Lab.Native]::Click($cx, $mid - 74, 500); Burst 'pick-upper' 900; Start-Sleep -Milliseconds 900
Shot 'picked'
Check 'a click on a card swaps maximized apps' ([Lab.Native]::IsMinimized($blue) -and -not [Lab.Native]::IsMinimized($green)) ''
Check 'it comes back maximized' ([Lab.Native]::IsMaximized($green)) ''
# Moved over the strip by hand, a window hides it; let go beside it, the strip is back.
$wa = [Lab.Native]::WorkArea()
Check 'maximized windows end at the strip for Windows too' ($wa.Left -gt 150) "work area from $($wa.Left)"
[Lab.Native]::Show($green, 9); Start-Sleep -Milliseconds 1200; Shot 'restored'
Check 'the strip stays beside an ordinary window' ([Lab.Native]::Visible($strip)) ''
Stop-Atrium
$wa = [Lab.Native]::WorkArea()
Check 'the screen is whole again after quitting' ($wa.Left -eq 0) "work area from $($wa.Left)"

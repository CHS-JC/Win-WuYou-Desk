# Ordinary windows: each app opened takes the stage, the others wait in the strip; a card brings its app back.
Start-Atrium @{ stageManager = $true; genieMinimize = $true; stageMinimize = $true }
$red = Open-App Red 420 90 520 360
$green = Open-App Green 460 130 520 360
$blue = Open-App Blue 380 110 520 360
Shot 'three-opened'
$w = @{ Red = $red; Green = $green; Blue = $blue }
function State { ($w.Keys | Sort-Object | ForEach-Object { "$_=" + $(if ([Lab.Native]::IsMinimized($w[$_])) { 'strip' } else { 'stage' }) }) -join ' ' }
Check 'the app opened last is alone on the stage' ((State) -eq 'Blue=stage Green=strip Red=strip') (State)
$strip = [Lab.Native]::Named('Atrium Stage Manager')
Check 'the strip is out' ([Lab.Native]::Visible($strip)) ''
$f = [Lab.Native]::Frame($strip)
$cx = $f.Left + [int](($f.Right - $f.Left) * 0.45); $mid = [int](($f.Top + $f.Bottom) / 2)
Note "strip $($f.Left),$($f.Top) $($f.Right),$($f.Bottom)"
# Two cards, one above the middle and one below it: the upper one waits longest (Red).
[Lab.Native]::Glide($cx, $mid - 74, 200); Start-Sleep -Milliseconds 500; Shot 'hover-upper-card'
[Lab.Native]::Down(); Start-Sleep -Milliseconds 60; [Lab.Native]::Up()
Burst 'pick-red' 900
[void](Until { -not [Lab.Native]::IsMinimized($red) }); Start-Sleep -Milliseconds 700
Shot 'red-picked'
Check 'a click on a card swaps the stage' ((State) -eq 'Blue=strip Green=strip Red=stage') (State)
Check 'the app picked has the keyboard' ([Lab.Native]::Foreground() -eq $red) ([Lab.Native]::Title([Lab.Native]::Foreground()))
# Brought to the front some other way.
[Lab.Native]::Show($green, 9); [void][Lab.Native]::ForceForeground($green); Start-Sleep -Milliseconds 1500
Shot 'green-activated'
Check 'an app brought up another way takes the stage' ((State) -eq 'Blue=strip Green=stage Red=strip') (State)
# A card dragged onto the stage makes a group.
[Lab.Native]::Glide($cx, $mid - 74, 200); Start-Sleep -Milliseconds 300
[Lab.Native]::Down(); Start-Sleep -Milliseconds 120; [Lab.Native]::Glide(780, 480, 500); Start-Sleep -Milliseconds 200; Shot 'card-carried'; [Lab.Native]::Up()
Start-Sleep -Milliseconds 1800; Shot 'group-of-two'
$up = @($w.Values | Where-Object { -not [Lab.Native]::IsMinimized($_) }).Count
Check 'a card dragged onto the stage joins it' ($up -eq 2) (State)
# The shortcut: the one in front alone, and the group again.
[Lab.Native]::Keys(0x11, 0x12, 0x47); Start-Sleep -Milliseconds 1600; Shot 'shortcut-alone'
$up = @($w.Values | Where-Object { -not [Lab.Native]::IsMinimized($_) }).Count
Check 'Ctrl+Alt+G leaves the window in front alone' ($up -eq 1) (State)
[Lab.Native]::Keys(0x11, 0x12, 0x47); Start-Sleep -Milliseconds 1600; Shot 'shortcut-group'
$up = @($w.Values | Where-Object { -not [Lab.Native]::IsMinimized($_) }).Count
Check 'pressed again, the group is back' ($up -eq 2) (State)
# Minimize by its button: into the strip. The one that joined last is in front of the other.
$front = [Lab.Native]::Foreground()
$r = [Lab.Native]::Frame($front)
[Lab.Native]::Click($r.Right - 118, $r.Top + 14, 700); Burst 'minimize-front' 900; Start-Sleep -Milliseconds 700
Shot 'front-minimized'
Check 'minimized on the stage, it goes to the strip' ([Lab.Native]::IsMinimized($front)) (State)
# All quit: every window back.
Stop-Atrium
$left = @($w.Values | Where-Object { [Lab.Native]::IsMinimized($_) }).Count
Check 'quitting brings every window back' ($left -eq 0) (State)

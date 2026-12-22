# Folders and files: the search service, the file manager wherever Atrium opens a folder, and other programs' folders
# only while that is asked for.
Add-Type -AssemblyName System.Windows.Forms
$folder = Join-Path $OutDir 'Lab Folder'
New-Item -ItemType Directory -Force (Join-Path $folder 'Inner') | Out-Null
Set-Content (Join-Path $folder 'Ledger of lab 7431.txt') 'x'
$verb = 'HKCU:\Software\Classes\Directory\shell\open\command'
$had = Test-Path $verb
Start-Atrium @{ filesDefault = $true; winKeyStart = $true }
$search = Join-Path $AtriumDir 'AtriumSearch.exe'
function Ask([string]$words) { $f = Join-Path $script:dir 'find.txt'; Start-Process $search -ArgumentList '--find', $words -RedirectStandardOutput $f -Wait -WindowStyle Hidden; Get-Content $f -Raw }
function FilesWindow { $p = Get-Process AtriumFiles -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Sort-Object StartTime | Select-Object -Last 1; if ($p) { $p.MainWindowHandle } else { [IntPtr]::Zero } }
function CloseFiles { Get-Process AtriumFiles -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep -Milliseconds 500 }

# The search: every name on the drives, and files made while it runs.
$sw = [Diagnostics.Stopwatch]::StartNew()
$ready = Until { $script:answer = Ask 'Ledger lab 7431'; $answer -match 'hits among' -and $answer -notmatch 'still reading' } 120000
Check 'the search service knows the drives' $ready "after $([int]$sw.Elapsed.TotalSeconds) s: $(($answer -split "`n")[-2])"
Check 'it finds a file by words of its name' ($answer -match 'Ledger of lab 7431\.txt') ''
Set-Content (Join-Path $folder 'Newborn quokka.txt') 'x'
$sw.Restart()
Check 'a file made just now is found' (Until { (Ask 'newborn quokka') -match 'Newborn quokka\.txt' } 15000) "$($sw.ElapsedMilliseconds) ms"
Remove-Item (Join-Path $folder 'Newborn quokka.txt')
Check 'a deleted one is not' (Until { (Ask 'newborn quokka') -notmatch 'Newborn quokka\.txt' } 15000) ''
$p = Get-Process AtriumSearch -ErrorAction SilentlyContinue
if ($p) { Note "AtriumSearch: $([int]($p.WorkingSet64 / 1MB)) MB in use, $([int]($p.PrivateMemorySize64 / 1MB)) MB private" }

# Win+E.
$sw.Restart(); [Lab.Native]::Keys(0x5B, 0x45)
$opened = Until { (FilesWindow) -ne [IntPtr]::Zero } 5000
Check 'Win+E opens the file manager' $opened "$($sw.ElapsedMilliseconds) ms"
Start-Sleep -Milliseconds 1200; Shot 'win-e'
Check 'it has the keyboard' ([Lab.Native]::Foreground() -eq (FilesWindow)) ([Lab.Native]::Title([Lab.Native]::Foreground()))
$p = Get-Process AtriumFiles | Select-Object -First 1
if ($p) { Note "AtriumFiles: $([int]($p.WorkingSet64 / 1MB)) MB in use, $([int]($p.PrivateMemorySize64 / 1MB)) MB private" }
CloseFiles

# The start menu finds files.
[Lab.Native]::Keys(0x5B); Start-Sleep -Milliseconds 1500
[System.Windows.Forms.SendKeys]::SendWait('ledger lab'); Start-Sleep -Milliseconds 1500
Shot 'start-search'
[System.Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep -Milliseconds 400; [System.Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep -Milliseconds 800

# A folder opened by another program: the plain way, and by the verb's name.
foreach ($way in '', 'open') {
    $i = [Diagnostics.ProcessStartInfo]::new($folder); $i.UseShellExecute = $true; $i.Verb = $way
    $sw.Restart(); [void][Diagnostics.Process]::Start($i)
    Check "a folder of another program opens in it (verb '$way')" (Until { (FilesWindow) -ne [IntPtr]::Zero } 6000) "$($sw.ElapsedMilliseconds) ms"
    Start-Sleep -Milliseconds 900; Shot "folder-$way"
    CloseFiles
}
Stop-Atrium
Check 'nothing of it stays in the registry' ((Test-Path $verb) -eq $had) ''
Check 'the search ends with Atrium' (Until { -not (Get-Process AtriumSearch -ErrorAction SilentlyContinue) } 12000) ''
$i = [Diagnostics.ProcessStartInfo]::new($folder); $i.UseShellExecute = $true
[void][Diagnostics.Process]::Start($i); Start-Sleep -Milliseconds 3000; Shot 'explorer-again'
Check 'folders open in File Explorer again' ((FilesWindow) -eq [IntPtr]::Zero) ''

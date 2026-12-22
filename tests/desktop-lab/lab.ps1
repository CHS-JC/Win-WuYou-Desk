<#
.SYNOPSIS
  Runs Atrium.exe on a real Windows desktop, drives it with real input, and records what the windows did.

.DESCRIPTION
  For the CI runner (or a spare machine): it starts apps, moves the pointer, clicks and presses keys.
  Every scenario writes screenshots, a window trace and Atrium's own core.log to -OutDir, and its checks
  to results.json. A failed check fails the script unless -ReportOnly is given.
#>
param(
    [Parameter(Mandatory)][string]$AtriumDir,
    [Parameter(Mandatory)][string]$OutDir,
    [string[]]$Scenario = @('stage', 'stage-maximized', 'genie', 'files'),
    [switch]$ReportOnly,
    # Pictures and logs go into the job's log too (artifact storage may be full): tests/desktop-lab/unpack-log.py.
    [switch]$ToLog
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
Add-Type -Path (Join-Path $here 'Native.cs') -ReferencedAssemblies System.Drawing, System.Windows.Forms
[Lab.Native]::MakeDpiAware()
[void][Lab.Native]::SetResolution(1600, 900)

$data = Join-Path $env:LOCALAPPDATA 'Atrium'
$results = [System.Collections.Generic.List[object]]::new()
$script:shot = 0

function Note([string]$text) { Write-Host ("[{0:HH:mm:ss.fff}] {1}" -f (Get-Date), $text) }
function Check([string]$name, [bool]$ok, [string]$detail = '') {
    $results.Add([pscustomobject]@{ scenario = $script:scenarioName; check = $name; ok = $ok; detail = $detail })
    Note ("{0} {1} {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail)
}
function Shot([string]$name) {
    $script:shot++
    [Lab.Native]::Screenshot((Join-Path $script:dir ('{0:000}-{1}.png' -f $script:shot, $name)))
}
# Frames of a short motion, one after another, with the time of each in its name.
function Burst([string]$name, [int]$ms) {
    $script:shot++
    [Lab.Native]::Burst((Join-Path $script:dir ('{0:000}-{1}' -f $script:shot, $name)), $ms)
}
function Until([scriptblock]$cond, [int]$ms = 4000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $ms) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 50 }
    return [bool](& $cond)
}
function CoreLog { [Lab.Native]::ReadShared((Join-Path $data 'logs\core.log')) }

# Small apps of their own name, so that the bar and Stage Manager see different programs.
function Build-Apps {
    $script:appDir = Join-Path $OutDir 'apps'
    New-Item -ItemType Directory -Force $script:appDir | Out-Null
    foreach ($a in @(@('Red', '#C0392B'), @('Green', '#1E8449'), @('Blue', '#2471A3'), @('Violet', '#7D3C98'))) {
        $src = (Get-Content (Join-Path $here 'TestApp.cs') -Raw).Replace('$NAME$', $a[0]).Replace('$COLOR$', $a[1])
        $exe = Join-Path $script:appDir "Lab$($a[0]).exe"
        $file = Join-Path $script:appDir "Lab$($a[0]).cs"
        Set-Content -LiteralPath $file -Value $src -Encoding UTF8
        & "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe "/out:$exe" /r:System.Windows.Forms.dll /r:System.Drawing.dll $file
        if ($LASTEXITCODE) { throw "csc failed for $($a[0])" }
    }
}
function Open-App([string]$name, [int]$x, [int]$y, [int]$w, [int]$h, [string]$state = 'normal') {
    $p = Start-Process (Join-Path $script:appDir "Lab$name.exe") -ArgumentList $x, $y, $w, $h, $state -PassThru
    if (-not (Until { [Lab.Native]::MainWindow($p.Id) -ne [IntPtr]::Zero } 8000)) { throw "$name did not open" }
    $hwnd = [Lab.Native]::MainWindow($p.Id)
    [void][Lab.Native]::ForceForeground($hwnd)
    Start-Sleep -Milliseconds 1400
    return $hwnd
}
function Close-Apps { Get-Process -Name 'Lab*', notepad, AtriumFiles -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep -Milliseconds 400 }

function Start-Atrium([hashtable]$settings) {
    if (Test-Path $data) { Remove-Item $data -Recurse -Force }
    New-Item -ItemType Directory -Force $data | Out-Null
    $base = @{ version = 3; startOnLogin = $false; autoUpdate = $false; widgets = $false; language = 'en'; pins = @();
        notifyListener = $false; notifyWeChat = $false; notifyFeishu = $false; autoHide = 'never'; trayHost = $false }
    foreach ($k in $settings.Keys) { $base[$k] = $settings[$k] }
    [IO.File]::WriteAllText((Join-Path $data 'settings.json'), ($base | ConvertTo-Json -Depth 5))
    $script:atrium = Start-Process (Join-Path $AtriumDir 'Atrium.exe') -ArgumentList '--debug-capturable' -PassThru
    if (-not (Until { (CoreLog) -match 'genie:|stage: |bar: ' } 15000)) { Note 'no log yet' }
    Start-Sleep -Seconds 3
}
function Stop-Atrium {
    if ($script:atrium -and -not $script:atrium.HasExited) {
        Start-Process (Join-Path $AtriumDir 'Atrium.exe') -ArgumentList '--exit' -Wait
        if (-not $script:atrium.WaitForExit(8000)) { Check 'Atrium quits when asked' $false; $script:atrium.Kill() }
    }
    if (Test-Path (Join-Path $data 'logs')) { Copy-Item (Join-Path $data 'logs\*') $script:dir -Force }
    if (Test-Path (Join-Path $data 'settings.json')) { Copy-Item (Join-Path $data 'settings.json') $script:dir -Force }
}

Build-Apps
Note "screen $([Lab.Native]::ScreenW)x$([Lab.Native]::ScreenH)"
[Lab.Native]::SetAnimations($true)
Note "consoles hidden: $([Lab.Native]::HideConsoles())"
foreach ($name in $Scenario) {
    $script:scenarioName = $name
    $script:dir = Join-Path $OutDir $name
    New-Item -ItemType Directory -Force $script:dir | Out-Null
    $script:shot = 0
    Note "==== $name"
    try { . (Join-Path $here "scenario-$name.ps1") } catch { Check 'scenario ran to its end' $false "$_ $($_.ScriptStackTrace)" } finally {
        try { Shot 'end' } catch { Note "no last screenshot: $_" }
        Stop-Atrium
        Close-Apps
    }
}
ConvertTo-Json @($results) -Depth 4 | Set-Content (Join-Path $OutDir 'results.json') -Encoding UTF8
if ($ToLog) {
    foreach ($file in Get-ChildItem $OutDir -Recurse -File | Where-Object { $_.FullName -notlike "$OutDir\apps\*" }) {
        $rel = $file.FullName.Substring($OutDir.Length + 1)
        $text = if ($file.Extension -eq '.png') { $rel = $rel -replace 'png$', 'jpg'; [Lab.Native]::Jpeg64($file.FullName, 1920, 55) }
                else { [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes([Lab.Native]::ReadShared($file.FullName))) }
        Write-Host "@@FILE $rel"
        for ($i = 0; $i -lt $text.Length; $i += 8000) { Write-Host ('@@' + $text.Substring($i, [Math]::Min(8000, $text.Length - $i))) }
        Write-Host '@@END'
    }
}
$bad = @($results | Where-Object { -not $_.ok })
Note ("{0} checks, {1} failed" -f $results.Count, $bad.Count)
$bad | Format-Table -AutoSize -Wrap | Out-String -Width 220 | Write-Host
if ($bad.Count -and -not $ReportOnly) { exit 1 }
exit 0

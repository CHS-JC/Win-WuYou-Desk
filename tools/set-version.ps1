<#
.SYNOPSIS
  Gives WuYou its next version number, everywhere the number stands.
.DESCRIPTION
  Run it with every round of changes to the program, before the package is made, so that each installed WuYou tells
  which one it is. Without arguments the last part goes up by one (3.4.1 to 3.4.2); -Minor is for larger additions
  (3.4.2 to 3.5.0). tools/lint.ps1 checks that all places agree.
#>
[CmdletBinding(DefaultParameterSetName = 'Next')]
param(
    [Parameter(ParameterSetName = 'Exact', Position = 0, Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [Parameter(ParameterSetName = 'Next')][switch]$Minor,
    [string]$Root = (Split-Path $PSScriptRoot -Parent)
)
$ErrorActionPreference = 'Stop'

$project = [IO.File]::ReadAllText((Join-Path $Root 'native/CMakeLists.txt'))
$now = [regex]::Match($project, 'project\(\w+ VERSION (\d+)\.(\d+)\.(\d+)')
if (-not $now.Success) { throw 'native/CMakeLists.txt has no version.' }
$major, $middle, $last = 1..3 | ForEach-Object { [int]$now.Groups[$_].Value }
if (-not $Version) {
    $Version = if ($Minor) { "$major.$($middle + 1).0" } else { "$major.$middle.$($last + 1)" }
}
if ([version]$Version -lt [version]"$major.$middle.$last") { throw "WuYou is $major.$middle.$last already; $Version would be older." }
$commas = $Version.Replace('.', ',')

# File, what stands before the number, the number, and how often it is there.
$places = @(
    @('native/CMakeLists.txt', '(?<=project\(\w+ VERSION )\d+\.\d+\.\d+', $Version, 1),
    @('native/core/core.manifest', '(?<=<assemblyIdentity type="win32" name="WuYou" version=")\d+\.\d+\.\d+', $Version, 1),
    @('native/core/core.rc', '(?<=(?:FILE|PRODUCT)VERSION )\d+,\d+,\d+', $commas, 2),
    @('native/core/core.rc', '(?<="(?:File|Product)Version", ")\d+\.\d+\.\d+', $Version, 2),
    @('settings/WuYou.Settings/WuYou.Settings.csproj', '(?<=<Version>)\d+\.\d+\.\d+', $Version, 1),
    @('settings/WuYou.Settings/app.manifest', '(?<=<assemblyIdentity version=")\d+\.\d+\.\d+', $Version, 1),
    @('rust/Cargo.toml', '(?<=\[workspace\.package\]\r?\nversion = ")\d+\.\d+\.\d+', $Version, 1),
    @('rust/Cargo.lock', '(?<=name = "wuyou-\w+"\r?\nversion = ")\d+\.\d+\.\d+', $Version, 5),
    @('rust/taskmanager/app.rc', '(?<=(?:FILE|PRODUCT)VERSION )\d+,\d+,\d+', $commas, 2),
    @('rust/taskmanager/app.rc', '(?<="(?:File|Product)Version", ")\d+\.\d+\.\d+', $Version, 2)
)
$texts = [ordered]@{}
foreach ($place in $places) {
    $file, $pattern, $number, $count = $place
    if (-not $texts.Contains($file)) { $texts[$file] = [IO.File]::ReadAllText((Join-Path $Root $file)) }
    $found = [regex]::Matches($texts[$file], $pattern).Count
    if ($found -ne $count) { throw "${file}: the number is there $found time(s) instead of $count. Nothing was changed." }
    $texts[$file] = [regex]::Replace($texts[$file], $pattern, $number)
}
foreach ($file in $texts.Keys) { [IO.File]::WriteAllText((Join-Path $Root $file), $texts[$file]) } # (none has a BOM)
Write-Host "WuYou $Version (it was $major.$middle.$last)"

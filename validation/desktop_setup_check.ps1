# Installs KerfKite's Windows Setup as a user does and works the installed desktop editor, for the automated checks:
# over the files of the previous release, with the program running, without the desktop editor, and out again. Give it
# the Setup made with --setup-for-checks, as GitHub's runners are Windows Server, which the released Setup turns away.
# It changes the KerfKite of the account it runs in: not for a computer somebody uses.
param(
    [Parameter(Mandatory=$true)][string]$Setup,
    [Parameter(Mandatory=$true)][string]$Previous,
    [Parameter(Mandatory=$true)][string]$Released
)
$ErrorActionPreference = 'Stop'
$installed = Join-Path $env:LOCALAPPDATA 'Programs\KerfKite Studio'
$program = Join-Path $installed 'kerfkite-desktop.exe'
$start = [Environment]::GetFolderPath('Programs')
$desktop = [Environment]::GetFolderPath('Desktop')
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio'
$openWith = 'HKCU:\Software\Classes\Applications\kerfkite-desktop.exe'
function Require($condition, $what) { if (-not $condition) { throw $what } }
function Run($file, $arguments, $wanted) {
    $run = Start-Process $file -ArgumentList $arguments -Wait -PassThru
    Require ($run.ExitCode -eq $wanted) "$file $arguments ended with $($run.ExitCode), not $wanted"
}
Require (-not (Test-Path $installed)) 'KerfKite is installed on this computer. This check is for a computer without it.'

if ((Get-CimInstance Win32_OperatingSystem).ProductType -ne 1) {
    Run $Released '/S' 1150
    Require (-not (Test-Path $installed)) 'The released Setup installed something on Windows Server'
}

# The previous release as its Setup leaves it, and what its user keeps.
7z x -y "-o$installed" '-x!$PLUGINSDIR' $Previous | Out-Null
Require ($LASTEXITCODE -eq 0) 'The previous Setup could not be unpacked'
New-Item -Force $uninstallKey | Set-ItemProperty -Name DisplayVersion -Value 'previous'
$kept = @{}
foreach ($file in "$env:LOCALAPPDATA\KerfKite Studio\Data\settings.json", "$env:APPDATA\KerfKite\editor\kept.json", "$env:USERPROFILE\Documents\kept.cncstudio.json") {
    New-Item -ItemType File -Force $file -Value '{"kept":true}' | Out-Null
    $kept[$file] = (Get-FileHash $file).Hash
}
function Require-Kept { foreach ($file in $kept.Keys) { Require ((Get-FileHash $file).Hash -eq $kept[$file]) "$file was changed" } }

Write-Output '== Setup over the previous release'
Run $Setup '/S' 0
foreach ($name in 'KerfKite.exe', 'KerfKiteNative.exe', 'kerfkite-studio.exe', 'kerfkite-desktop.exe', 'Qt6Core.dll', 'plugins\platforms\qwindows.dll',
    'msvcp140.dll', 'vcruntime140.dll', 'kerfkite-step.exe', 'kerfkite-pendant-tls.exe', 'desktop-notices\LGPL-3.0.txt') {
    Require (Test-Path (Join-Path $installed $name)) "$name was not installed"
}
foreach ($folder in $start, $desktop) {
    foreach ($name in 'KerfKite Studio.lnk', 'KerfKite Desktop.lnk') { Require (Test-Path (Join-Path $folder $name)) "$name is not in $folder" }
}
Require ((Get-ItemProperty $uninstallKey).DisplayVersion -ne 'previous') 'The version in Installed apps is the previous one'
Require (Test-Path "$openWith\SupportedTypes") 'KerfKite Desktop is not offered under Open with'
python (Join-Path $PSScriptRoot 'desktop_editor_smoke.py') $program --step
Require ($LASTEXITCODE -eq 0) 'The installed desktop editor does not work'

Write-Output '== Setup while the program runs changes nothing'
$before = (Get-Item $program).LastWriteTimeUtc
$running = Start-Process $program -PassThru
Start-Sleep -Seconds 5
try { Run $Setup '/S' 32 } finally { $running | Stop-Process -Force; $running.WaitForExit() }
Require ((Get-Item $program).LastWriteTimeUtc -eq $before) 'Setup replaced the program while it ran'

Write-Output '== Setup again, then out'
Run $Setup '/S' 0
Run (Join-Path $installed 'Uninstall.exe') '/S' 0
# The uninstaller goes on from a copy of itself. Its last act is to take its entry out of Installed apps.
for ($i = 0; ((Test-Path $installed) -or (Test-Path $uninstallKey)) -and $i -lt 60; $i++) { Start-Sleep -Seconds 1 }
if (Test-Path $installed) { throw "Left behind: $(Get-ChildItem -Recurse -Name $installed)" }
foreach ($folder in $start, $desktop) { Require (-not (Get-ChildItem $folder -Filter 'KerfKite*')) "A shortcut is left in $folder" }
foreach ($key in $uninstallKey, $openWith) { Require (-not (Test-Path $key)) "$key is left behind" }
Require-Kept
Write-Output 'Setup installs, upgrades, refuses while the program runs, and removes.'

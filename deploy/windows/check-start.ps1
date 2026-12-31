# SPDX-License-Identifier: GPL-3.0-or-later
# Last step of the CI job `windows-desktop` (#2055): builds the ZIP, unpacks it into a fresh folder,
# starts the program as on a computer without Qt and Visual Studio, and closes it.
$ErrorActionPreference = 'Stop'; $PSNativeCommandUseErrorActionPreference = $true
$work = "$env:RUNNER_TEMP\windows-zip"
$target, $empty, $user = "$work\Mein Büro", "$work\empty", "$work\user"
New-Item -ItemType Directory $work, $target, $empty, "$user\AppData\Roaming", "$user\AppData\Local\Temp" | Out-Null
python "$PSScriptRoot\package.py" build $env:QT_KIT "$env:VCToolsRedistDir/x64/Microsoft.VC143.CRT" $env:GITHUB_SHA $work $target
$folder = "$target\Subathon"
Get-ChildItem "$folder\*140*.dll" | ForEach-Object { "$($_.Name) $($_.VersionInfo.FileVersion)" }

$start = [Diagnostics.ProcessStartInfo]::new("$folder\subathon_desktop.exe")
$start.UseShellExecute = $false
$start.WorkingDirectory = $empty
$start.RedirectStandardError = $true
$start.Environment.Clear()
$variables = @{
  SystemDrive = $env:SystemDrive; SystemRoot = $env:SystemRoot; windir = $env:windir
  USERPROFILE = $user; APPDATA = "$user\AppData\Roaming"; LOCALAPPDATA = "$user\AppData\Local"
  TEMP = "$user\AppData\Local\Temp"; TMP = "$user\AppData\Local\Temp"
  PATH = "$env:SystemRoot\System32;$env:SystemRoot"
  QT_QUICK_BACKEND = 'software'; QT_FORCE_STDERR_LOGGING = '1'
}
foreach ($name in $variables.Keys) { $start.Environment[$name] = $variables[$name] }

$process = [Diagnostics.Process]::Start($start)
$errors = $process.StandardError.ReadToEndAsync()
try {
  $clock = [Diagnostics.Stopwatch]::StartNew()
  if (-not $process.WaitForInputIdle(30000)) { throw 'The program was not ready within 30 seconds' }
  while ($process.MainWindowHandle -eq [IntPtr]::Zero -or $process.MainWindowTitle -cne 'Subathon') {
    if ($clock.Elapsed.TotalSeconds -ge 30) { throw "No window 'Subathon' within 30 seconds: '$($process.MainWindowTitle)'" }
    Start-Sleep -Milliseconds 100
    $process.Refresh()
  }
  "The window opened after $($clock.Elapsed)"
  $process.Refresh()
  $process.Modules.FileName | Set-Content -Encoding utf8NoBOM "$work\modules.txt"
  python "$PSScriptRoot\package.py" modules "$work\modules.txt" $folder $env:SystemRoot
  if (-not $process.CloseMainWindow()) { throw 'The window took no close request' }
  if (-not $process.WaitForExit(10000)) { throw 'The program did not end within ten seconds' }
  if ($process.ExitCode -ne 0) { throw "The program ended with $($process.ExitCode)" }
} finally {
  if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
  $text = $errors.GetAwaiter().GetResult()
  Write-Host "Error output of the program: [$text]"
}
if ($text -ne '') { throw 'The error output is not empty' }
'The program started from the ZIP and ended with 0'

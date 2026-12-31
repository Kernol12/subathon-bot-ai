# SPDX-License-Identifier: GPL-3.0-or-later
# Last step of the CI job `windows-desktop` (#2055): builds the ZIP, unpacks it into a fresh folder,
# starts the program as on a computer without Qt and Visual Studio, and closes it.
$ErrorActionPreference = 'Stop'; $PSNativeCommandUseErrorActionPreference = $true
$work = "$env:RUNNER_TEMP\windows-zip"
$target, $empty, $user = "$work\Mein Büro", "$work\empty", "$work\user"
New-Item -ItemType Directory $work, $target, $empty, "$user\AppData\Roaming", "$user\AppData\Local\Temp" | Out-Null
python "$PSScriptRoot\package.py" build $env:QT_KIT build/desktop/desktop/subathon_desktop.exe "$env:VCToolsVersion" $env:GITHUB_SHA $work $target
$folder = "$target\Subathon"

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

$errors = $null
$process = [Diagnostics.Process]::Start($start)
try {
  $errors = $process.StandardError.ReadToEndAsync()
  $clock = [Diagnostics.Stopwatch]::StartNew()
  if (-not $process.WaitForInputIdle(30000)) { throw 'The program was not ready within 30 seconds' }
  while ($process.MainWindowHandle -eq [IntPtr]::Zero -or $process.MainWindowTitle -cne 'Subathon') {
    if ($clock.Elapsed.TotalSeconds -ge 30) { throw "No window 'Subathon' within 30 seconds: '$($process.MainWindowTitle)'" }
    Start-Sleep -Milliseconds 100
    $process.Refresh()
  }
  $clock.Stop()
  if ($clock.Elapsed.TotalSeconds -ge 30) { throw "The window opened too late, after $($clock.Elapsed)" }
  "The window opened after $($clock.Elapsed)"
  $process.Refresh()
  $process.Modules.FileName | Set-Content -Encoding utf8NoBOM "$work\modules.txt"
  python "$PSScriptRoot\package.py" modules "$work\modules.txt" $folder $env:SystemRoot
  if (-not $process.CloseMainWindow()) { throw 'The window took no close request' }
  if (-not $process.WaitForExit(10000)) { throw 'The program did not end within ten seconds' }
  if ($process.ExitCode -ne 0) { throw "The program ended with $($process.ExitCode)" }
} finally {
  # No wait without a limit: the pipe may stay open after the end of the program.
  $text = $null
  try {
    if (-not $process.HasExited) { $process.Kill(); Write-Host "Ended by force: $($process.WaitForExit(10000))" }
    if ($errors -and [Threading.Tasks.Task]::WaitAny([Threading.Tasks.Task[]]@($errors), 10000) -eq 0 -and
        $errors.IsCompletedSuccessfully) { $text = $errors.Result }
    Write-Host "Error output of the program: [$text]"
  } finally { $process.Dispose() }
}
if ($null -eq $text) { throw 'The error output could not be read' }
if ($text -ne '') { throw 'The error output is not empty' }
'The program started from the ZIP and ended with 0'

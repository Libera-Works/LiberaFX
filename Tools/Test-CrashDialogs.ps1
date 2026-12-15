# Checks Tools/CrashDialogs.psm1: after Disable-CrashDialogs a crashing child process ends at once with its
# exception code, instead of waiting on the Windows crash dialog ("Debug or Close"), and Format-CrashExitCode
# names the code. Run by docs-links next to Test-EngineLockCancel.ps1.
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { 'Test-CrashDialogs: skipped (not Windows)'; return }
Import-Module (Join-Path $PSScriptRoot 'CrashDialogs.psm1') -Force

function Assert-That([bool] $Condition, [string] $Message) { if (-not $Condition) { throw "Test-CrashDialogs: $Message" } }

Assert-That ((Format-CrashExitCode -1073741819) -eq 'crashed: exception 0xC0000005 (access violation)') 'access violation name'
Assert-That ($null -eq (Format-CrashExitCode 0)) 'exit 0 is no crash'
Assert-That ($null -eq (Format-CrashExitCode 1)) 'exit 1 is no crash'

Disable-CrashDialogs
# The child writes through a bad pointer in native code (memset at address 16): an access violation .NET cannot
# turn into an exception, so the process crashes. With the error mode inherited, no dialog keeps it alive.
$crash = @'
Add-Type -Namespace LiberaFxCrashProbe -Name Native -MemberDefinition '[System.Runtime.InteropServices.DllImport("msvcrt.dll")] public static extern System.IntPtr memset(System.IntPtr d, int c, System.UIntPtr n);'
[LiberaFxCrashProbe.Native]::memset([IntPtr]16, 1, [UIntPtr]4) | Out-Null
'@
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($crash))
$pwsh = (Get-Process -Id $PID).Path
$scratch = if (Test-Path -LiteralPath 'G:\libera_agent_test_work_space') { 'G:\libera_agent_test_work_space' } else { [IO.Path]::GetTempPath() }
$output = Join-Path $scratch "crash-dialog-probe-$PID.log"
$process = Start-Process -FilePath $pwsh -ArgumentList '-NoProfile', '-NonInteractive', '-EncodedCommand', $encoded -PassThru -NoNewWindow `
    -RedirectStandardOutput $output -RedirectStandardError "$output.err"
if (-not $process.WaitForExit(60000)) {
    Stop-Process -Id $process.Id -Force
    throw 'Test-CrashDialogs: the crashing child did not exit within 60 s (crash dialog shown?)'
}
$process.WaitForExit()
Remove-Item -LiteralPath $output, "$output.err" -ErrorAction SilentlyContinue
$note = Format-CrashExitCode $process.ExitCode
Assert-That ($null -ne $note) "the child should crash, got exit $($process.ExitCode)"
"Test-CrashDialogs: OK (child $note)"

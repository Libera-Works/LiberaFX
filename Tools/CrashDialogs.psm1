# Test runs must never stop on a Windows crash dialog ("Debug or Close", WerFault). When an engine crashes
# during a test, the dialog keeps the crashed process alive until someone clicks it, so the test waits for
# its timeout (or for hours) and the process holds its files.
#
#   Import-Module (Join-Path $PSScriptRoot 'CrashDialogs.psm1')
#   Disable-CrashDialogs
#
# Disable-CrashDialogs sets this process's error mode to SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
# SEM_NOOPENFILEERRORBOX. Child processes inherit the error mode (dotnet, Godot, Unity, Unreal started
# from here), so a crash ends the child at once with its exception code as the exit code (for example
# 0xC0000005 = -1073741819) and the test fails right away. Nothing outside the process tree changes:
# no registry, no machine setting. Format-CrashExitCode turns such an exit code into a readable note.

$script:CrashDialogsDisabled = $false

function Disable-CrashDialogs {
    if (-not $IsWindows -and $PSVersionTable.PSEdition -eq 'Core') { return }
    if ($script:CrashDialogsDisabled) { return }
    if (-not ('LiberaFx.CrashDialogs.NativeMethods' -as [type])) {
        Add-Type -Namespace LiberaFx.CrashDialogs -Name NativeMethods -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("kernel32.dll")]
public static extern uint SetErrorMode(uint mode);
[System.Runtime.InteropServices.DllImport("kernel32.dll")]
public static extern uint GetErrorMode();
'@
    }
    $mode = [LiberaFx.CrashDialogs.NativeMethods]::GetErrorMode()
    [void][LiberaFx.CrashDialogs.NativeMethods]::SetErrorMode($mode -bor 0x0001 -bor 0x0002 -bor 0x8000)
    $script:CrashDialogsDisabled = $true
}

# A Windows exception code as exit code (0xC0000005 ...) means the process crashed; returns a note or $null.
function Format-CrashExitCode([long] $ExitCode) {
    $code = $ExitCode -band [long]4294967295
    if (($code -band [long]0xF0000000L) -ne [long]0xC0000000L) { return $null }
    $names = @{
        0xC0000005L = 'access violation'; 0xC0000409L = 'stack buffer overrun / fast fail'
        0xC00000FDL = 'stack overflow'; 0xC000001DL = 'illegal instruction'; 0xC0000094L = 'integer divide by zero'
        0xC0000374L = 'heap corruption'; 0xC0000135L = 'DLL not found'; 0xC0000139L = 'entry point not found'
    }
    $name = $names[$code]
    return ('crashed: exception 0x{0:X8}{1}' -f $code, $(if ($name) { " ($name)" } else { '' }))
}

Export-ModuleMember -Function Disable-CrashDialogs, Format-CrashExitCode

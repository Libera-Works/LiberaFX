"""Checks what the scripts that are still PowerShell get from Tools/LiberaToolsBridge.py: a read Unreal log, as they read it. Without
PowerShell nobody uses the bridge, and nothing is checked. lock-enter: Test-EngineLockSlots.py, case bridge."""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from liberatools import files, paths

TOOLS = Path(__file__).resolve().parent
LOG = '''\ufeffLogX: Display: Found 3 automation tests based on 'Libera'
Test Started. Name={A} Path={Libera.A}
Test Completed. Result={Success} Name={A} Path={Libera.A}
Test Started. Name={B} Path={Libera.B}
LIBERA-SKIP [Libera.B] {gpu:sm5} no 炎 here
Test Completed. Result={Success} Name={B} Path={Libera.B}
Test Started. Name={C} Path={Libera.C}
Test Completed. Result={Fail} Name={C} Path={Libera.C}
'''
SCRIPT = r'''
param($python, $bridge, $work)
$ErrorActionPreference = 'Stop'
function Assert($Condition, $What) { if (-not $Condition) { throw "expected: $What" } }
$log = "$work/ue.log"
$outcome = & $python $bridge ue-log $log --exit-code -1 | ConvertFrom-Json
Assert ($outcome.Requested -eq 3 -and $outcome.Completed -eq 3 -and $outcome.Passed -eq 2 -and -not $outcome.Crash -and -not $outcome.CrashTest) "the counts: $outcome"
Assert (@($outcome.Failed).Count -eq 1 -and $outcome.Failed[0] -eq 'Libera.C') 'the failed test'
Assert (($outcome.Problems -join "`n") -eq "Libera.C failed.`nThe editor exited with code -1.") "the problems: $($outcome.Problems)"
Assert ($outcome.Skipped[0].Reason -eq ('no ' + [char]0x708E + ' here')) 'text survives the code page of the console'
$missing = & $python $bridge ue-log "$work/no.log" | ConvertFrom-Json
Assert ($missing.Requested -eq -1 -and @($missing.Problems).Count -eq 1) 'a log that was not written is a failed run'

$null = & $python $bridge lock-enter blender --owner-pid $PID --purpose x 2>&1
Assert ($LASTEXITCODE -eq 1) 'an error ends with 1'
'''


def main() -> int:
    if not shutil.which('pwsh'):
        print('Test-LiberaToolsBridge: skipped (no PowerShell here)')
        return 0
    work = Path(tempfile.mkdtemp(prefix='liberafx-bridge-', dir=paths.scratch_root()))
    try:
        (work / 'ue.log').write_text(LOG, encoding='utf-8')
        script = work / 'caller.ps1'
        script.write_text(SCRIPT, encoding='utf-8')
        code = subprocess.run(['pwsh', '-NoProfile', '-File', str(script), sys.executable, str(TOOLS / 'LiberaToolsBridge.py'), str(work)]).returncode
    finally:
        files.remove_tree(work, ignore_errors=True)
    print('Test-LiberaToolsBridge: OK' if code == 0 else 'FAIL: what the bridge gives PowerShell (see above)')
    return 1 if code else 0


if __name__ == '__main__':
    sys.exit(main())

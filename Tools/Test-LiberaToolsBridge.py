"""Checks what the scripts that are still PowerShell get from Tools/LiberaToolsBridge.py: the captures, refused skips and a read Unreal log,
as they read them. Without PowerShell nobody uses the bridge, and nothing is checked. The other commands: lock-* in
Test-EngineLockSlots.py (case bridge) and Test-EngineLockCancel.py, no-crash-dialogs in Test-CrashDialogs.py."""
import os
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
foreach ($folder in 'unity/A', 'unreal/FAIL_Libera.C') { [void](New-Item -ItemType Directory "$work/captures/$folder"); Set-Content "$work/captures/$folder/a.png" x }
$rows = @(& $python $bridge capture-summary "$work/captures" | ConvertFrom-Json)
Assert ($rows.Count -eq 2 -and $rows[0].Engine -eq 'unity' -and $rows[1].Images -eq 1 -and $rows[1].Failed -eq 1) "the summary: $rows"
Assert (@(& $python $bridge capture-summary "$work/none" | ConvertFrom-Json).Count -eq 0) 'no captures, no rows'

$log = "$work/ue.log"
$outcome = & $python $bridge ue-log $log --exit-code -1 | ConvertFrom-Json
Assert ($outcome.Requested -eq 3 -and $outcome.Completed -eq 3 -and $outcome.Passed -eq 2 -and -not $outcome.Crash -and -not $outcome.CrashTest) "the counts: $outcome"
Assert (@($outcome.Failed).Count -eq 1 -and $outcome.Failed[0] -eq 'Libera.C') 'the failed test'
Assert (($outcome.Problems -join "`n") -eq "Libera.C failed.`nThe editor exited with code -1.") "the problems: $($outcome.Problems)"
Assert ($outcome.Skipped[0].Reason -eq ('no ' + [char]0x708E + ' here')) 'text survives the code page of the console'
$missing = & $python $bridge ue-log "$work/no.log" | ConvertFrom-Json
Assert ($missing.Requested -eq -1 -and @($missing.Problems).Count -eq 1) 'a log that was not written is a failed run'

# Rows in, the places of the refused ones out.
$skips = @([pscustomobject]@{ Smoke = 'a'; Condition = 'argument:x' })
$ask = { ConvertTo-Json -Compress @($skips | Select-Object @{ n = 'Test'; e = 'Smoke' }, Condition) | & $python $bridge unallowed-skips godot | ConvertFrom-Json }
$env:LIBERAFX_REQUIRE_NO_SKIPS = $null
Assert (@(& $ask | Where-Object { $null -ne $_ }).Count -eq 0) 'by hand a skip is only reported'
$env:LIBERAFX_REQUIRE_NO_SKIPS = '1'
Assert ((@(& $ask | Where-Object { $null -ne $_ }) -join ',') -eq '0') 'one skip that is not allowed'
$allowed = (Get-Content -LiteralPath $args[0] -Raw | ConvertFrom-Json).skips | Where-Object engine -eq 'godot' | Select-Object -First 1
if ($allowed) { $skips = @([pscustomobject]@{ Smoke = $allowed.test.TrimEnd('*'); Condition = $allowed.condition }) + $skips }
$skips += [pscustomobject]@{ Smoke = 'manifest' }
Assert ((@(& $ask | Where-Object { $null -ne $_ }) -join ',') -eq $(if ($allowed) { '1,2' } else { '0,1' })) 'allowed ones are left out, a row without a condition is refused'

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
        code = subprocess.run(['pwsh', '-NoProfile', '-File', str(script), sys.executable, str(TOOLS / 'LiberaToolsBridge.py'), str(work),
                               str(TOOLS / 'test-skip-allowlist.json')], env=os.environ).returncode
    finally:
        files.remove_tree(work, ignore_errors=True)
    print('Test-LiberaToolsBridge: OK' if code == 0 else 'FAIL: what the bridge gives PowerShell (see above)')
    return 1 if code else 0


if __name__ == '__main__':
    sys.exit(main())

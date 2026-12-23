"""Test names as one text, for Select-Tests --tests / --selection-json and the local CI (local_ci, #313):
  dotnet:--switch  ctest:<name>  unreal:<test path>  godot:<smoke>  unity:<Class.Method>  suite:<id of test-impact.json>
and <kind>:* for every test of a kind."""
import dataclasses
import json
import os
import re
from collections.abc import Callable
from pathlib import Path

from . import test_skips, ue_automation_log

# The suite that runs the tests of each kind.
KIND_SUITES = {'dotnet': 'dotnet-smoke', 'ctest': 'native-ctest', 'unreal': 'unreal', 'godot': 'godot', 'unity': 'unity'}
EVERY = '*'


@dataclasses.dataclass
class Named:
    suites: list[str]
    tests: dict[str, list[str]]   # kind -> names, or ['*']


def read_test_names(texts: list[str]) -> Named:
    """Each text is a comma separated list, or @<file> with one name per line (a list of many Unity methods does not fit on a
    command line)."""
    names: list[str] = []
    for text in texts:
        names += Path(text[1:]).read_text(encoding='utf-8-sig').splitlines() if text.startswith('@') else text.split(',')
    named = Named([], {})
    for name in filter(None, map(str.strip, names)):
        kind, _, test = name.partition(':')
        if not test or kind != 'suite' and kind not in KIND_SUITES:
            raise ValueError(f"Not a test name: '{name}'. Use dotnet:, ctest:, unreal:, godot:, unity: or suite:, "
                             'for example godot:signal_value_smoke.')
        suite = test if kind == 'suite' else KIND_SUITES[kind]
        if suite not in named.suites:
            named.suites.append(suite)
        if kind == 'suite':   # a whole kind suite asked for by its id is every test of the kind
            kind, test = next((key for key, value in KIND_SUITES.items() if value == test), ''), EVERY
            if not kind:
                continue
        tests = named.tests.setdefault(kind, [])
        if test == EVERY:
            tests[:] = [EVERY]
        elif EVERY not in tests and test not in tests:
            tests.append(test)
    # The shader-sdk suite leaves its compile step to dotnet-smoke when both run; make sure that run really has it.
    dotnet = named.tests.get('dotnet')
    if 'shader-sdk' in named.suites and dotnet and not {EVERY, '--shader-sdk'} & set(dotnet):
        dotnet.append('--shader-sdk')
    return named


def failed_tests(suite: str, work: Path, since: float) -> list[str]:
    """The failed tests of a suite that just failed, read from the files its runner wrote since then. Nothing when they cannot
    be named (a build failed, the engine crashed outside a test, the file is from an earlier run): the whole suite failed then."""
    def lines(name: str) -> list[str] | None:
        file = work / name
        return test_skips.read_log(file) if file.is_file() and os.stat(file).st_mtime >= since else None

    if suite == 'dotnet-smoke':
        names = [line.split()[1] for line in lines('dotnet-results/summary.txt') or [] if line and not line.startswith('0 ')]
        # --documentation-names is not a switch: a check over several of them.
        return [] if '--documentation-names' in names else [f'dotnet:{name}' for name in names]
    if suite in ('native-ctest', 'native-fixture-ctest'):
        found = [re.match(r'\d+:(.+)$', line) for line in lines('native/Testing/Temporary/LastTestsFailed.log') or []]
        return [f'ctest:{match[1].strip()}' for match in found if match]
    if suite == 'unreal':
        return _failed_unreal(lines)
    if suite in ('godot', 'unity'):
        rows = json.loads('\n'.join(lines(f'{suite}/results.json') or ['[]']))
        # A Unity verification that depends on state is named with the ones before it in the same editor (unity_groups.py).
        names = list(dict.fromkeys(row.get('Sequence') or row['Smoke' if suite == 'godot' else 'Method'] for row in rows if row['Result'] == 'FAIL'))
        # "(shader warm-up)" and "shard 1" are not tests that can be run by name.
        return [] if any(name.startswith(('(', 'shard ')) for name in names) else [f'{suite}:{name}' for name in names]
    return []


def _failed_unreal(lines: Callable[[str], list[str] | None]) -> list[str]:
    names: list[str] = []
    for log in ('ue.log', 'ue-two-step-write.log', 'ue-two-step-read.log', 'ue-no-graphics.log'):
        text = lines(f'ue-out/{log}')
        if text is None:
            continue
        outcome = ue_automation_log.read_automation_log(text)
        if outcome.crash and not outcome.crash_test:
            return []
        skips = [skip for skip in outcome.skipped if log != 'ue.log' or not test_skips.runs_again(skip)]
        refused = [skip.test for skip in test_skips.unallowed_skips('unreal', skips)]
        names += [f'unreal:{name}' for name in (*outcome.failed, outcome.crash_test, *refused) if name]
    return list(dict.fromkeys(names))

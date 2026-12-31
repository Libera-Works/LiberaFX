"""Checks the local CI (Tools/LocalCi.py, #313) without engines: throw-away git repositories, a private queue and
liberatools/local_ci/stub_select_tests.py in place of Select-Tests.

Every scenario has its own folder, several run at a time. --scenario <names> runs some; --list names them. --mutations breaks the
logic on purpose, one place at a time in a copy of the scripts, and checks that the scenario meant to guard that place then fails
(run it after changing the CI)."""
import argparse
import concurrent.futures
import contextlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import traceback
from collections.abc import Callable
from pathlib import Path
from types import SimpleNamespace

from liberatools import engine_run, files, memory_watch, paths, processes, test_selection
from liberatools.local_ci import git as ci_git
from liberatools.local_ci import kept as ci_kept
from liberatools.local_ci import store
from liberatools.local_ci import tests as ci_tests
from liberatools.local_ci.stub_world import BATCH, GODOT_SOURCE, PATIENCE, SMOKES, World, check, wait_until

TOOLS = Path(__file__).resolve().parent
BETTER = 'better\n'


# --- Scenarios -------------------------------------------------------------------------------------------------------------
def conflict_at_submit(world: World) -> None:
    world.change('one', {'shared.txt': 'ONE\ntwo\nthree\n'})
    world.change('two', {'shared.txt': 'other\ntwo\nthree\n'})
    first = world.submit('one')
    second = world.ci('submit', '--commit', 'two', '--batch', BATCH)
    check(second.code == 1 and f'CONFLICT with waiting request {first}' in second.text and 'shared.txt' in second.text,
          f'the conflict names request and file: {second.text}')
    check(len(list((world.root / 'requests').iterdir())) == 1, 'nothing was queued')
    world.move_batch({'shared.txt': 'batch\ntwo\nthree\n'})
    third = world.ci('submit', '--commit', 'two', '--batch', BATCH)
    check(third.code == 1 and 'CONFLICT with batch head' in third.text, f'the conflict with the batch is named: {third.text}')
    check(world.ci('submit', '--commit', 'two', '--batch', 'main').code == 1, 'main is refused')
    misspelt = world.ci('submit', '--commit', 'one', '--batch', BATCH, '--tests', 'godot:nosuch').text
    check("no test 'godot:nosuch'" in misspelt, f'a misspelt test is refused: {misspelt}')
    # The batch moved under the waiting request: it is told at the next run.
    world.run_once()
    world.is_state(conflict=first)


def a_merge_commit_at_submit(world: World) -> None:
    """The refusal gives a command, and that command keeps the joined files without the merge commit."""
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': BETTER})
    world.git('merge', '-q', '--no-ff', '-m', 'joined', 'one')
    joined = world.git('rev-parse', 'HEAD')
    refused = world.ci('submit', '--commit', 'two', '--batch', BATCH)
    rebase, compare = f'git rebase {world.head()}', f'git diff --stat {joined} HEAD'
    check(refused.code == 1 and f'{rebase} && {compare}' in refused.text, f'the refusal gives the command: {refused.text}')
    world.git(*rebase.split()[1:])
    check(not world.git(*compare.split()[1:]), 'the files are those of the merged form')
    first = world.submit('two')
    # On top of a waiting request the command starts from that one.
    base = world.change('base', {'features/c.txt': BETTER})
    below = world.submit('base')
    world.change('side', {'features/d.txt': BETTER}, 'base')
    world.change('top', {'features/e.txt': BETTER}, 'base')
    world.git('merge', '-q', '--no-ff', '-m', 'joined again', 'side')
    check(f'git rebase {base} && ' in world.ci('submit', '--commit', 'top', '--batch', BATCH).text, 'stacked work starts from the request below')
    # A request below that has landed is no start any more: the branch went on.
    world.review(below, first)
    world.run_once()
    world.is_state(landed=(below, first))
    world.move_batch({'notes.md': 'later\n'})
    check(f'git rebase {world.head()} && ' in world.ci('submit', '--commit', 'top', '--batch', BATCH).text, 'after the landing it starts from the batch branch')


def conflict_of_stacked_work(world: World) -> None:
    """The queue: one that has nothing to do with it, the one it conflicts with, the one it is stacked on."""
    world.change('apart', {'features/a.txt': BETTER})
    world.change('rival', {'features/b.txt': 'rival\n'})
    world.change('base', {'shared.txt': 'first\ntwo\nthree\n'})
    world.change('top', {'shared.txt': 'second\ntwo\nthree\n', 'features/b.txt': BETTER}, 'base')
    apart, rival, base = map(world.submit, ('apart', 'rival', 'base'))
    refused = world.ci('submit', '--commit', 'top', '--batch', BATCH)
    check(refused.code == 1 and f'CONFLICT with waiting request {rival} (rival' in refused.text and 'features/b.txt' in refused.text,
          f'of {apart}, {rival} and {base} it names {rival} and the file: {refused.text}')
    check('shared.txt' not in refused.text, f'the file of the request below is no conflict: {refused.text}')


def green_lands_after_review(world: World) -> None:
    world.change('one', {'features/a.txt': BETTER})
    two = world.change('two', {'features/b.txt': BETTER})
    start, a, b = world.head(), world.submit('one'), world.submit('two', 'godot:e')
    world.run_once()
    world.is_state(green=(a, b))
    check(len(world.calls()) == 1 and world.calls()[0].endswith(' godot:a,godot:b,godot:e'), f'one run of the selected and the wanted tests: {world.calls()}')
    check(world.head() == start, 'nothing lands unreviewed')
    world.review(a)
    world.run_once()
    check(world.head() == start, 'one unreviewed request keeps the candidate from landing')
    world.review(b)
    world.run_once()
    world.is_state(landed=(a, b))
    check((world.batch / 'features/b.txt').read_text() == BETTER and not world.git('status', '--porcelain', at=world.batch),
          'the batch worktree moved along and is clean')
    check(not world.git('rev-list', '--min-parents=2', BATCH), 'the history is linear')
    result = world.result(b)
    check(result['rebase'] == f'git rebase --onto {world.head()} {two}' and result['landed'] == world.head(), 'the result says how to rebase stacked work')
    world.good('wait', '--id', b, '--until', 'landed')
    check(len(world.calls()) == 1, 'landing tests nothing again')


def change_that_needs_no_test(world: World) -> None:
    world.change('one', {'notes.md': 'text\n'})
    a = world.submit('one')
    world.review(a)
    world.run_once()
    world.is_state(landed=a)
    check(not world.calls() and world.result(a)['tests'].startswith('none'), f"nothing ran, and the result says so: {world.result(a)['tests']}")


def one_of_three_is_bad(world: World) -> None:
    world.config(retest='all')
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': 'BROKEN\n'})
    world.change('three', {'features/c.txt': BETTER})
    world.change('above', {'features/d.txt': BETTER}, 'two')
    a, b, c, d = map(world.submit, ('one', 'two', 'three', 'above'))
    world.run_once()
    world.is_state(green=(a, c), failed=b, blocked=d)
    failure = world.result(b)['failures'][0]
    check(failure['test'] == 'godot:b' and f'with request(s) {a}, fails with request {b} added' in failure['proof'], f"the proof: {failure['proof']}")
    check(f'request {b}: godot:b <- [runtime] b' in failure['guess'], f"the guess: {failure['guess']}")
    check('FAIL b is broken' in ' '.join(failure['excerpt']), 'the log excerpt is there')
    for step in failure['evidence']:
        kept = Path(step['log'], 'unity/b.Run.b-result.txt')
        check(kept.is_file() and kept.read_text().startswith(f"the numbers of {step['commit']}"), f"each run keeps its own copy of a verification's result file: {kept}")
    check(world.calls()[-1].endswith(' godot:a,godot:c'), f'the whole rest ran again: {world.calls()[-1]}')
    check(world.result(a)['retest'].startswith('all'), 'the result names the retest')
    check(all(call.endswith(' godot:b') for call in world.calls()[1:-1]), f'only the failed test ran to find the cause: {world.calls()}')
    check(world.ci('wait', '--id', b).code == 1, 'wait ends with 1')
    head = world.head()
    world.review(a, c)
    world.run_once()
    check(world.head() != head and world.in_batch('features/b.txt') == 'fine', 'the good ones land without the bad one')


def equally_likely_requests_are_halved(world: World) -> None:
    """Eight requests on top of each other that all name the test: one after the other would take six runs."""
    names, below = [f'change{number}' for number in range(1, 9)], BATCH
    for number, name in enumerate(names, 1):
        world.change(name, {'features/a.txt': f"{'BROKEN' if number >= 6 else 'better'} {number}\n"}, below)
        below = name
    requests = [world.submit(name) for name in names]
    world.run_once()
    world.is_state(green=tuple(requests[:5]), failed=requests[5], blocked=tuple(requests[6:]))
    steps = [name for name in steps_of(world) if name.startswith('first-')]
    check(steps == ['first-4', 'first-6', 'first-5'], f'the search takes the half each time: {steps}')


def rejected_during_the_search(world: World) -> None:
    world.config(collectMinutes=0, retest='all')
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': 'BROKEN GATE\n'})
    world.change('three', {'features/c.txt': 'FLAKY\n'})
    world.change('four', {'features/d.txt': BETTER})
    world.change('above', {'features/e.txt': BETTER}, 'two')
    a, b, c, d, e = map(world.submit, ('one', 'two', 'three', 'four', 'above'))
    go(world, 1)
    runner = world.start_runner()
    wait_until(lambda: 'rerun' in steps_of(world), 'the search for the cause starts')
    world.good('reject', '--id', b, '--note', 'the reviewer saw it first')
    go(world, 2)
    wait_until(lambda: world.state(a) == 'green', 'the others are green without it')
    world.stop_runner(runner)
    world.is_state(rejected=b, blocked=e, green=(a, c, d))
    steps = [path.name for path in sorted((world.root / 'runs').glob('*/*')) if not path.name.endswith('ownership')]
    check([name.split('-', 1)[1] for name in steps] == ['candidate', 'rerun', 'candidate'], f'no step of the search follows the rejection: {steps}')
    check(world.calls()[-1].endswith(' godot:a,godot:c,godot:d'), f'everything of the others ran again: {world.calls()[-1]}')
    check([note['test'] for note in world.result(a)['notes']] == ['godot:c'], f"what the search had found is still told: {world.result(a)['notes']}")


def a_failure_shows_while_the_run_goes_on(world: World) -> None:
    world.config(collectMinutes=0)
    world.change('one', {'features/net-a.txt': BETTER, 'features/b.txt': 'BROKEN LINGER\n'})
    a = world.submit('one')
    runner = world.start_runner()
    told = 'FAILED [godot] after 1s: godot:b'
    wait_until(lambda: told in world.told(), 'the log names the failed test')
    status = world.good('status')
    check(told in status and 'passed [dotnet-smoke] after 1s' in status, f'status tells how the suites ended: {status}')
    step = next((world.root / 'runs').glob('*/*-candidate'))
    check(world.state(a) == 'testing' and not (step / 'results.json').exists(), 'the run still goes on')
    check((step / 'unity/b.Run.b-result.txt').exists() and (step / 'progress.jsonl').exists(), 'the logs of the red suite are kept before the run ends')
    world.good('stop', '--now')
    runner.wait(PATIENCE)


def two_rejected_and_a_restart(world: World) -> None:
    """The coordinator knows the reasons already: nothing more is searched, the rest is tested again without them."""
    world.config(collectMinutes=0, retest='all')
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': 'BROKEN GATE\n'})
    world.change('three', {'features/c.txt': 'BROKEN\n'})
    a, b, c = map(world.submit, ('one', 'two', 'three'))
    go(world, 1)
    runner = world.start_runner()
    wait_until(lambda: 'rerun' in steps_of(world), 'the search for the cause starts')
    waiting = subprocess.Popen(world.command('wait', '--id', a), env=engine_run.environment(world.variables), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    for name in (b, c):
        world.good('reject', '--id', name, '--note', 'the reason is clear')
    world.good('stop', '--now')
    runner.wait(PATIENCE)   # the test of the search never ends by itself, so --now does not wait for it
    time.sleep(3)   # a restart that takes some seconds
    runner = world.start_runner()
    told = waiting.communicate(timeout=PATIENCE)[0]
    check(waiting.returncode == 0 and 'NO RUNNER' not in told, f'the one who waits hears only the result: {told}')
    world.stop_runner(runner)
    world.is_state(green=a, rejected=(b, c))
    check(world.calls()[-1].endswith(' godot:a'), f'only the rest is tested: {world.calls()[-1]}')


def a_file_in_no_feature(world: World) -> None:
    world.config(checkHandIns=False)   # what a landing finds itself: a gap can also open when another request goes
    # x is in no feature until a later request lists it; y and z never are; the last one stands on y.
    world.change('one', {'features/a.txt': BETTER, 'files/x': 'x'})
    world.change('two', {'features/b.txt': 'BROKEN\n', 'files/y': 'y'})
    world.change('three', {'features/c.txt': BETTER, 'Tools/owned.txt': 'files/x\n'})
    world.change('four', {'features/d.txt': BETTER, 'files/z': 'z'})
    world.change('above', {'features/e.txt': BETTER}, 'two')
    a, b, c, d, e = map(world.submit, ('one', 'two', 'three', 'four', 'above'))
    world.run_once()
    world.is_state(green=(a, c), failed=(b, d), blocked=e)
    check(len(world.calls()) == 1 and world.calls()[0].endswith(' godot:*,dotnet:*'), f'the two are refused before any test runs: {world.calls()}')
    failure = world.result(b)['failures'][0]
    check(failure['test'] == 'Select-Tests --check' and failure['excerpt'][-1].endswith('files/y'), f"the file is named: {failure['excerpt']}")
    check(f'with request(s) {a}, there with request {b} added' in failure['proof'], f"the proof: {failure['proof']}")
    check(not world.result(a)['notes'], 'the others carry no note')
    world.review(a, c)
    world.run_once()
    world.is_state(landed=a)
    # A script that is not Python (#315) is refused in its own words.
    world.change('script', {'features/a.txt': 'fine again', 'files/s.ps1': 's', 'Tools/owned.txt': 'files/x\nfiles/s.ps1\n'})
    s = world.submit('script')
    world.run_once()
    world.is_state(failed=s)
    excerpt = world.result(s)['failures'][0]['excerpt']
    check(excerpt == [f'files/s.ps1 {test_selection.SYSTEM_SCRIPT_NOTE}'], f'the script is named, with the reason: {excerpt}')
    # A gap that the batch already has is nobody's fault, but it is said; the request that closes it is clean.
    world.move_batch({'files/old': 'x'})
    world.change('five', {'features/d.txt': BETTER})
    f = world.submit('five')
    world.run_once()
    world.is_state(green=f)
    note = world.result(f)['notes'][0]
    check(note['verdict'] == 'older' and note['test'] == 'Select-Tests --check' and 'files/old' in ' '.join(note['excerpt']), f'the gap is noted: {note}')
    world.good('reject', '--id', f, '--note', 'not now')
    world.change('six', {'features/e.txt': BETTER, 'Tools/owned.txt': 'files/x\nfiles/old\n'})
    g = world.submit('six')
    world.run_once()
    world.is_state(green=g)
    check(not world.result(g)['notes'], 'closing the gap leaves no note')


def a_gap_at_submit(world: World) -> None:
    """What a landing refuses before its tests, `submit` refuses at once, for the queue with the new change on top."""
    def refused(name: str, *texts: str) -> None:
        there = len(list((world.root / 'requests').iterdir()))
        done = world.ci('submit', '--commit', name, '--batch', BATCH)
        check(done.code == 1 and all(text in done.text for text in ('Select-Tests --check fails because of it', *texts)), f'{name} is refused: {done.text}')
        check(len(list((world.root / 'requests').iterdir())) == there and not list(world.root.glob('selector-*')), 'nothing was queued or left behind')
    world.move_batch({'files/old': 'a gap that the batch has'})
    world.change('fine', {'features/a.txt': BETTER})
    fine = world.submit('fine')
    world.change('gap', {'features/b.txt': BETTER, 'files/x': 'x'})
    refused('gap', 'in no feature of Tools/test-features.json: files/x')
    check('files/old' not in world.ci('submit', '--commit', 'gap', '--batch', BATCH).text, 'only its own gap is told')
    world.change('script', {'files/s.ps1': 's', 'Tools/owned.txt': 'files/s.ps1\n'})
    refused('script', f'files/s.ps1 {test_selection.SYSTEM_SCRIPT_NOTE}')
    world.change('broken', {'Tools/owned.txt': 'CRASH\n'})
    refused('broken', 'the list cannot be read')
    world.change('impact', {'Tools/test-impact.json': '{ no json'})
    refused('impact', 'Select-Tests cannot select the tests')
    world.change('once', {'Tools/owned.txt': 'files/x\nCRASHONCE\n'})
    once = world.submit('once')
    check((world.root / 'check-crashed').exists(), 'the check broke once, and nobody was blamed')
    # "once" lists the file, and waits in the queue.
    gap = world.submit('gap')
    world.run_once()
    world.is_state(green=(fine, once, gap))


def the_real_check_apart(world: World) -> None:
    """The Select-Tests of this checkout finds all its files in the folder where `submit` runs it."""
    ci = store.Ci(world.folder / 'real', TOOLS.parent)
    head = ci_git.resolve(ci, 'HEAD', TOOLS.parent)
    with ci_tests.apart(ci, head) as run:
        code, lines, errors = run('--check')
        listed = len(ci_git.run(ci, 'ls-tree', '-r', '--name-only', head).lines)
        check(not errors and lines and lines[0].startswith(f'Ownership check: {listed} tracked files'), f'{code} {lines[:1]} {errors}')
        code, lines, errors = run('--base', f'{head}~1', '--head', head, '--no-uncommitted', '--selection-json', 'selection.json')
        check(code == 0 and not errors, f'the selection: {code} {lines} {errors}')


def called_from_another_checkout(world: World) -> None:
    other = world.folder / 'other'
    mine = world.change('mine', {'features/a.txt': BETTER})
    world.git('checkout', '-q', 'main')
    world.git('worktree', 'add', '-q', str(other), 'mine')
    shutil.copy(world.tools / 'LocalCi.py', other / 'Tools')
    shutil.copytree(world.tools / 'liberatools', other / 'Tools/liberatools', ignore=shutil.ignore_patterns('__pycache__'))

    def submit(place: Path, commit: str) -> tuple[int, str]:
        done = subprocess.run([sys.executable, str(other / 'Tools/LocalCi.py'), 'submit', '--root', str(world.root), '--commit', commit, '--batch', BATCH],
                              cwd=place, capture_output=True, text=True, encoding='utf-8', env=engine_run.environment(world.variables, {'PYTHONIOENCODING': 'utf-8'}))
        return done.returncode, done.stdout + done.stderr
    code, text = submit(world.batch, 'HEAD')
    check(code == 1 and mine[:9] in text and world.head()[:9] in text and not list((world.root / 'requests').iterdir()),
          f'HEAD is another commit where the caller is: {text}')
    code, text = submit(world.batch, mine)
    check(code == 0, f'a hash is the same everywhere: {text}')
    world.good('cancel', '--id', '1')
    code, text = submit(other, 'HEAD')
    check(code == 0, f'the caller is in the checkout of the script: {text}')


def the_check_breaks(world: World) -> None:
    world.config(checkHandIns=False)
    world.change('one', {'features/a.txt': BETTER, 'Tools/owned.txt': 'CRASHONCE\n'})
    a = world.submit('one')
    world.run_once()
    world.is_state(green=a)
    check((world.root / 'check-crashed').exists(), 'the check broke once, and nobody was blamed')
    world.change('two', {'features/b.txt': BETTER, 'Tools/owned.txt': 'CRASH\n'}, 'one')
    b = world.submit('two')
    world.run_once()
    world.is_state(failed=b)
    excerpt = world.result(b)['failures'][0]['excerpt']
    check('the list cannot be read' in ' '.join(excerpt), f'the output is there: {excerpt}')


def a_gap_that_shows_late(world: World) -> None:
    world.config(checkHandIns=False)
    # The request that lists x fails a test and is taken out; only then is x in no feature. x goes too, and a file that no rule
    # knows makes everything run again.
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': BETTER, 'files/x': 'x'})
    world.change('three', {'features/c.txt': 'BROKEN\n', 'Tools/owned.txt': 'files/x\n'})
    a, b, c = map(world.submit, ('one', 'two', 'three'))
    world.run_once()
    world.is_state(green=a, failed=(b, c))
    check(world.calls()[-1].endswith(' godot:a'), f'the rest ran again without the refused one: {world.calls()[-1]}')


def retest_affected_only(world: World) -> None:
    world.change('one', {'features/net1.txt': BETTER, 'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': 'BROKEN\n'})
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.is_state(green=a, failed=b)
    check(world.result(a)['retest'].startswith('affected'), 'the result names the retest')
    check(sum('dotnet:--net1' in call for call in world.calls()) == 1, f'what the removal does not touch ran once: {world.calls()}')


def names_of(call: str) -> set[str]:
    return set(call.split()[1].split(','))


def a_red_one(world: World) -> tuple[str, str]:
    """A run that selects every godot test, with b broken by the second request, which goes out."""
    world.change('one', {'everything.txt': BETTER, 'features/net1.txt': BETTER})
    world.change('two', {'features/b.txt': 'BROKEN\n'})
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.is_state(green=a, failed=b)
    return a, b


def a_repair_after_a_stop(world: World) -> None:
    # Everything ran, b failed, and the runner is stopped before it knows why. The repair comes as a request of its own.
    world.config(collectMinutes=0)
    world.change('one', {'everything.txt': BETTER, 'features/net1.txt': BETTER, 'features/b.txt': 'BROKEN GATE\n', 'features/d.txt': 'FLAKY\n'})
    go(world, 1)
    a, runner = world.submit('one'), world.start_runner()
    wait_until(lambda: 'rerun' in steps_of(world), 'the rerun starts')
    world.stop_runner(runner)
    tested = world.calls()[0].split()[0]
    world.change('two', {'features/b.txt': 'fine again\n', 'features/c.txt': BETTER}, 'one')
    b = world.submit('two', 'godot:e')
    before = len(world.calls())
    world.run_once()
    world.is_state(green=(a, b))
    # b and d failed (d only once, and the repair does not touch it), the repair touches c. e was asked for by name, but it
    # passed and nothing touches it.
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:b', 'godot:c', 'godot:d'}], f'only these run: {world.calls()[before:]}')
    kept = {entry['test']: entry for entry in world.result(a)['kept']}
    check(set(kept) == {'godot:*', 'dotnet:--net1'}, f'the rest is kept: {kept}')
    check(all(entry['commit'] == tested and entry['run'].endswith('/02-candidate') for entry in kept.values()), f'with the run and the commit: {kept}')
    check(set(kept['godot:*']['but']) == {'godot:b', 'godot:c', 'godot:d'}, f'and what it leaves out: {kept}')
    check(f'passed on {tested[:9]}' in (world.root / f'requests/{a}/result.txt').read_text(encoding='utf-8'), 'the text says it')
    world.review(a, b)
    world.run_once()
    world.is_state(landed=(a, b))
    check('2 test name(s) were kept' in world.result(a)['headline'], f"the landing counts them: {world.result(a)['headline']}")


def steps_of(world: World) -> list[str]:
    return [path.name.split('-', 1)[1] for path in sorted((world.root / 'runs').glob('*/*')) if path.name[:2].isdecimal() and not path.name.endswith('ownership')]


def go(world: World, *runs: int) -> None:
    world.write(world.root, {f'stub-state/go-{run}': '' for run in runs})


def repairs(world: World, name: str, *tests: str) -> str:
    return re.search(r'Request (\d+)', world.good('submit', '--commit', name, '--batch', BATCH, '--by', name, '--repairs', *tests))[1]


def a_repair_during_the_run(world: World) -> None:
    # b is red in everything that ran. Its repair says so and comes meanwhile: no search, a new candidate with it.
    world.config(collectMinutes=0)
    world.change('one', {'everything.txt': BETTER, 'features/net1.txt': BETTER, 'features/b.txt': 'BROKEN GATE\n'})
    a, runner = world.submit('one'), world.start_runner()
    wait_until(lambda: world.calls(), 'the candidate is tested')
    misspelt = world.ci('submit', '--commit', 'one', '--batch', BATCH, '--repairs', 'godot:nothing')
    check(misspelt.code == 1 and "no test 'godot:nothing'" in misspelt.text, f'a misspelt test is refused: {misspelt.text}')
    # Another repair of b is held back, so nobody takes it.
    world.change('no', {'features/b.txt': 'BROKEN\n'}, 'one')
    n = repairs(world, 'no', 'godot:b')
    world.good('hold', '--id', n, '--note', 'not yet')
    # The repair stands on a request that nobody named; that one comes along.
    world.change('below', {'features/c.txt': BETTER}, 'one')
    world.change('two', {'features/b.txt': 'fine again\n'}, 'below')
    b, c = world.submit('below'), repairs(world, 'two', 'godot:b')
    go(world, 1)
    wait_until(lambda: world.state(a) == 'green', 'the candidate with the repair is green')
    world.stop_runner(runner)
    world.is_state(green=(a, b, c), held=n)
    check(steps_of(world) == ['candidate', 'candidate'], f'nothing is searched: {steps_of(world)}')
    check([names_of(call) for call in world.calls()[1:]] == [{'godot:b', 'godot:c'}], f'the rest is kept: {world.calls()}')
    check(world.result(a)['repaired'] == [f'godot:b by request {c}'], f"the result says it: {world.result(a)['repaired']}")
    check(f'godot:b by request {c}' in (world.root / f'requests/{a}/result.txt').read_text(encoding='utf-8'), 'and the text')


def a_repair_in_a_run_that_stops(world: World) -> None:
    """#585: a run that ends without a verdict gives back every request it holds, also a repair that it took in later."""
    world.config(collectMinutes=60)   # what goes back stays in the queue until 'now'
    world.change('one', {'features/b.txt': 'BROKEN GATE\n'})
    a, runner = world.submit('one'), world.start_runner()
    world.good('now')
    wait_until(lambda: world.calls(), 'the candidate is tested')
    world.change('two', {'features/b.txt': 'fine again\n', 'features/c.txt': 'MEMORY\n'}, 'one')
    b = repairs(world, 'two', 'godot:b')
    go(world, 1)
    wait_until(lambda: 'out of memory' in world.detail(a), 'the candidate with the repair is stopped for memory')
    wait_until(lambda: world.state(b) != 'testing', 'the repair does not stay behind')
    check(world.state(a) == world.state(b) == 'waiting' and 'out of memory' in world.detail(b), f'both wait: {world.state(a)}, {world.state(b)}, {world.detail(b)}')
    # One that was left behind all the same is found by the next run of the same runner.
    for name in (b, a):   # b stands on a
        world.good('cancel', '--id', name)
    world.change('three', {'features/d.txt': BETTER})
    c = world.submit('three')
    world.write(world.root, {f'requests/{c}/state.json': '{ "state": "testing", "detail": "", "run": "20200101-000000", "updated": "" }'})
    world.change('four', {'features/a.txt': BETTER})
    d = world.submit('four')
    world.good('now')
    wait_until(lambda: world.state(d) == 'green', 'the next run ends')
    world.good('now')
    wait_until(lambda: world.state(c) == 'green', 'the lost request is tested after it')
    world.stop_runner(runner)
    check(f'Request {c} was in a run that did not end' in world.told(), 'the log says it')


def a_repair_during_the_search(world: World) -> None:
    # It comes while the search is on: the step that runs is the last one. What the search had found is kept.
    world.config(collectMinutes=0)
    world.change('one', {'features/a.txt': 'BROKEN GATE\n', 'features/b.txt': 'FLAKY\n'})
    a, runner = world.submit('one'), world.start_runner()
    go(world, 1)
    wait_until(lambda: 'rerun' in steps_of(world), 'the search starts')
    world.change('two', {'features/a.txt': 'fine again\n'}, 'one')
    b = repairs(world, 'two', 'godot:a')
    go(world, 2)
    wait_until(lambda: world.state(a) == 'green', 'the candidate with the repair is green')
    world.stop_runner(runner)
    world.is_state(green=(a, b))
    check(steps_of(world) == ['candidate', 'rerun', 'candidate'], f'the search ends: {steps_of(world)}')
    check([note['test'] for note in world.result(a)['notes']] == ['godot:b'], f"what it had found is told: {world.result(a)['notes']}")


def a_repair_that_is_none(world: World) -> None:
    # The second one says it repairs a and does not: it is tried once, then the search finds who brought a's failure.
    world.config(collectMinutes=0)
    world.change('one', {'features/a.txt': 'BROKEN GATE\n'})
    world.change('good', {'features/d.txt': BETTER})
    a, d, runner = world.submit('one'), world.submit('good'), world.start_runner()
    wait_until(lambda: world.calls(), 'the candidate is tested')
    world.change('two', {'features/c.txt': BETTER})
    b = repairs(world, 'two', 'godot:a')
    go(world, *range(1, 9))
    wait_until(lambda: world.state(b) == 'green', 'the rest is green')
    world.stop_runner(runner)
    world.is_state(failed=a, green=(b, d))
    check(steps_of(world)[:4] == ['candidate', 'candidate', 'rerun', 'without-requests'], f'tried once, then searched: {steps_of(world)}')


def a_repair_of_one_of_two(world: World) -> None:
    # Only a has a repair. b still needs its culprit, so the search runs, for both.
    world.config(collectMinutes=0)
    world.change('one', {'features/a.txt': 'BROKEN GATE\n'})
    world.change('other', {'features/b.txt': 'BROKEN\n'})
    a, o, runner = world.submit('one'), world.submit('other'), world.start_runner()
    wait_until(lambda: world.calls(), 'the candidate is tested')
    world.change('two', {'features/a.txt': 'fine again\n'}, 'one')
    b = repairs(world, 'two', 'godot:a')
    go(world, *range(1, 9))
    wait_until(lambda: world.state(o) == 'failed', 'the culprit of b is found')
    world.stop_runner(runner)
    check(steps_of(world)[:2] == ['candidate', 'rerun'], f'the search runs: {steps_of(world)}')
    world.is_state(failed=(o, a), blocked=b)


def a_suite_beside_a_single_test(world: World) -> None:
    # The selector of the commit leaves the suite out when single ctests stand beside it.
    world.change('one', {'Core/tests/cmake/some.cmake': 'add_test(NAME plain_tests COMMAND x)\n', 'features/a.txt': BETTER})
    a = world.submit('one', 'ctest:plain_tests', 'suite:native-fixture-ctest')
    world.run_once()
    world.is_state(green=a)
    check([names_of(call) for call in world.calls()] == [{'godot:a', 'ctest:plain_tests'}, {'suite:native-fixture-ctest'}], f'it has a call of its own: {world.calls()}')
    # Both calls count for the next candidate.
    world.good('reject', '--id', a, '--note', 'again')
    world.change('two', {'note.txt': 'x'}, 'one')
    b = world.submit('two', 'ctest:plain_tests', 'suite:native-fixture-ctest')
    world.run_once()
    world.is_state(green=b)
    check(len(world.calls()) == 2, f'nothing runs again: {world.calls()}')


def a_held_run(world: World) -> None:
    # A suite did not run although nothing failed: held, for somebody to look. What passed counts for the next try.
    world.change('one', {'features/a.txt': BETTER, 'features/net1.txt': BETTER})
    a = world.submit('one', 'suite:docs-links')
    world.write(world.root, {'stub-state/drop': ''})
    world.run_once()
    world.is_state(held=a)
    check('not run although' in world.detail(a), f'the reason is told: {world.detail(a)}')
    world.good('retry', '--id', a)
    world.run_once()
    world.is_state(green=a)
    check([names_of(call) for call in world.calls()[1:]] == [{'suite:docs-links'}], f'only what is missing runs: {world.calls()}')


def the_same_requests_again(world: World) -> None:
    """After a stop for memory the coordinator holds back what came later. The candidate has the same content, so only the suite without a verdict
    runs, and the later request lands afterwards, still reviewed."""
    world.config(collectMinutes=0)
    world.change('one', {'features/a.txt': 'MEMORY\n', 'features/net1.txt': BETTER})
    a, runner = world.submit('one'), world.start_runner()
    # Not its state: with nothing to collect the runner takes it again within some hundredths of a second.
    wait_until(lambda: 'back to waiting - [godot] not judged, the machine ran out of memory' in world.told(), 'the stop for memory sends the request back')
    world.stop_runner(runner)
    world.change('later', {'Tools/liberatools/new.py': '# decides how tests run\n', 'features/b.txt': BETTER})
    world.change('above', {'features/c.txt': BETTER}, 'later')
    b = world.submit('later')
    c = world.submit('above')
    world.good('review', '--id', b)
    world.good('hold', '--id', b, '--note', 'after the rerun')
    world.is_state(held=b, waiting=(a, c))
    check('after the rerun' in world.detail(b), f'the reason is told: {world.detail(b)}')
    world.write(world.root, {'stub-state/enough-memory': ''})
    before = len(world.calls())
    world.run_once()
    world.is_state(green=a, held=b, waiting=c)
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:a'}], f'only the suite without a verdict runs: {world.calls()[before:]}')
    world.good('review', '--id', a)
    world.good('review', '--id', c)
    world.good('retry', '--id', b)
    world.run_once()
    world.is_state(landed=(a, b, c))


def a_chain_of_repairs(world: World) -> None:
    # c passes, is changed and changed back: it is compared with the commit on which it ran last, not with the first one.
    world.config(collectMinutes=0)
    world.change('one', {'features/a.txt': BETTER, 'features/c.txt': 'first\n'})
    world.change('bad', {'features/b.txt': 'BROKEN\n'})
    a, bad = world.submit('one'), world.submit('bad')
    world.run_once()
    world.is_state(green=a, failed=bad)
    world.good('reject', '--id', a, '--note', 'c has to change')
    world.change('second', {'features/a.txt': BETTER, 'features/c.txt': 'second\n'})
    b, before = world.submit('second'), len(world.calls())
    world.run_once()
    world.is_state(green=b)
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:c'}], f'a is kept, c runs: {world.calls()[before:]}')
    world.good('reject', '--id', b, '--note', 'c was better before')
    c, before = world.submit('one'), len(world.calls())
    world.run_once()
    world.is_state(green=c)
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:c'}], f'c ran last as "second": {world.calls()[before:]}')


def a_stopped_run(world: World) -> None:
    # The .NET suite had ended; the godot one had not, so nothing of it counts.
    world.config(collectMinutes=0)
    world.change('one', {'features/net1.txt': BETTER, 'features/a.txt': 'GATE\n'})
    a, runner = world.submit('one'), world.start_runner()
    wait_until(lambda: (world.root / 'work/progress.jsonl').exists(), 'the first suite ends')
    world.stop_runner(runner)
    world.is_state(waiting=a)
    before = len(world.calls())
    go(world, 2)
    world.run_once()
    world.is_state(green=a)
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:a'}], f'only what had not ended runs: {world.calls()[before:]}')
    check([entry['test'] for entry in world.result(a)['kept']] == ['dotnet:--net1'], 'the ended suite is kept')


def nothing_is_kept_in_doubt(world: World) -> None:
    a, _ = a_red_one(world)

    def again(name: str, texts: dict[str, str], start: str = 'one') -> set[str]:
        nonlocal a
        world.good('reject', '--id', a, '--note', 'again')
        world.change(name, texts, start)
        world.git('commit', '-q', '--amend', '-m', name)
        a, before = world.submit(name), len(world.calls())
        world.run_once()
        world.is_state(green=a)
        return set().union(*map(names_of, world.calls()[before:]))
    everything = {'godot:*', 'dotnet:--net1'}
    check(again('same', {'note.txt': 'no test reads this'}) == set(), 'without a doubt all of it is kept')
    check(again('unknown', {'files/x': 'x', 'Tools/owned.txt': 'files/x\n'}) >= {'godot:*', 'dotnet:*'}, 'a file that no rule knows runs everything')
    check(again('tools', {'Tools/liberatools/files.py': '# changed'}) == everything, 'so does a change of the test tools')
    world.git('checkout', '-q', 'one')
    check(again('build', {'Core/CMakeLists.txt': '# changed'}) == everything, 'and one of the build')
    world.variables['LIBERAFX_LOCAL_TEST_PATHS'] = str(world.folder / 'engines.json')
    world.write(world.folder, {'engines.json': '{"GodotExe": "another"}'})
    check(again('engine', {'note.txt': 'the engine is another one'}, 'build') == everything, 'and another engine')
    check(again('engine2', {'note.txt': 'the same engine again'}, 'engine') == set(), 'which is then known')
    for file in world.root.glob('runs/*/*/results.json'):
        text = json.loads(file.read_text(encoding='utf-8'))
        file.write_text(json.dumps({**text, 'started': '2026-01-01T00:00:00+00:00'}), encoding='utf-8')
    check(again('old', {'note.txt': 'a day later'}, 'engine') == everything, 'and a run from another day')
    world.config(retest='all')
    check(again('all', {'note.txt': 'all'}, 'engine') == everything, 'and retest: all')


def another_batch_head(world: World) -> None:
    # Red, and then somebody moves the batch: what differs below the candidate selects tests like any change.
    world.change('one', {'features/a.txt': BETTER, 'features/c.txt': BETTER})
    a = world.submit('one')
    world.run_once()
    world.is_state(green=a)
    world.move_batch({'features/a.txt.note': 'x', 'features/d.txt': 'moved\n'})
    before = len(world.calls())
    world.run_once()
    world.is_state(green=a)
    check(world.calls()[before:] == [], f'd is not wanted by the request, a and c did not change: {world.calls()[before:]}')
    world.change('two', {'everything.txt': 'x'})
    b, before = world.submit('two'), len(world.calls())
    world.run_once()
    world.is_state(green=(a, b))
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:*'}], 'all of the kind never ran')
    world.move_batch({'features/e.txt': 'moved\n'})
    before = len(world.calls())
    world.run_once()
    world.is_state(green=(a, b))
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:e'}], f'what the new head changes runs: {world.calls()[before:]}')


def new_tests_run(world: World) -> None:
    """A pass of "every test of the kind" says nothing about a test that was not there yet (#541). No feature lists these, so nothing selects them."""
    a, _ = a_red_one(world)
    check('godot:*' in world.calls()[0], f'every test of the kind passed, or failed by name: {world.calls()}')

    def added(name: str, names: str, *tests: str) -> set[str]:
        world.change(name, {SMOKES: json.dumps({'smokes': dict.fromkeys(names, {})})}, 'one')
        request, before = world.submit(name, *tests), len(world.calls())
        world.run_once()
        world.is_state(green=request)
        world.good('reject', '--id', request, '--note', 'the next one')
        return set().union(*map(names_of, world.calls()[before:]))
    check(added('new', 'abcdeN', 'godot:N') == {'godot:N'}, f'the new one runs, the others are kept: {world.calls()}')
    world.good('reject', '--id', a, '--note', 'what comes next brings its commit along, which wants every test of the kind')
    check(added('unnamed', 'abcdeU') == {'godot:U'}, f'also when nobody names it, as all of the kind are wanted: {world.calls()}')
    check(added('renamed', 'abcdR', 'godot:R') == {'godot:R'}, f'e has another name now: that one runs, and nobody asks for e: {world.calls()}')
    check(added('old', 'abcde', 'godot:e') == set(), f'a test that was there is kept: {world.calls()}')


def names_of_new_tests(world: World) -> None:
    """Where each kind has its names, and the groups that a path in Unreal can name."""
    ci = SimpleNamespace(git_dir=world.repo / '.git', root=world.root)
    cpp, unity, cmake = 'Plugins/Unreal/Tests.cpp', 'Plugins/Unity/Editor/Tests/verifications.json', 'Core/tests/cmake/some.cmake'
    before = world.change('before', {cpp: 'TEST(A,\n    "Libera.Group.Old", 1)', unity: '{"verifications": {"N.Old.Run": {}}}', cmake: 'add_test(NAME old_more_tests COMMAND x)'})
    after = world.change('after', {cpp: 'TEST(A,\n    "Libera.Group.Renamed", 1) TEST(B, "Libera.Group", 2)', unity: '{"verifications": {"N.Old.Run": {}, "N.New.Run": {}}}',
                                   cmake: 'add_test(NAME old_more_tests COMMAND x)\nadd_test(NAME old_more COMMAND y)\nforeach(name a b)\nadd_test(NAME loop_${name} COMMAND z)\nendforeach()', 'Tests/Program.cs': '"--net1" "--net2"\n',
                                   SMOKES: '{"smokes": {"a": {}, "f": {}}}'}, 'before')
    found = ci_git.new_tests(ci, before, after)
    check(found == ['ctest:loop_a', 'ctest:loop_b', 'ctest:old_more', 'dotnet:--net2', 'godot:f', 'unity:N.New.Run', 'unreal:Libera.Group', 'unreal:Libera.Group.Renamed'], f'every kind: {found}')
    check(ci_git.new_tests(ci, after, after) == [], 'nothing is new to itself')
    check([ci_git.test_exists(ci, after, f'ctest:{name}') for name in ('loop_a', 'old_more_tests', 'loop_c', 'old')] == [True, True, False, False],
          'a name that a loop makes exists, and the beginning of a name does not')
    group, child = 'unreal:Libera.Group', 'unreal:Libera.Group.Renamed'
    check(ci_kept.concerns(group, [child]) and ci_kept.concerns(child, [group]) and ci_kept.concerns(child, ['unreal:*']), 'a group and its tests belong together')
    check(not ci_kept.concerns(group, ['unreal:Libera.GroupOfOthers', 'godot:*']) and not ci_kept.concerns('ctest:old', ['ctest:old.more']), 'a name that only starts the same does not')


def two_bad_ones_two_suites(world: World) -> None:
    # The dotnet suite fails first, so the godot tests get no turn in the same run.
    world.change('one', {'features/net1.txt': 'BROKEN\n'})
    world.change('two', {'features/b.txt': 'BROKEN\n'})
    world.change('three', {'features/c.txt': BETTER})
    a, b, c = map(world.submit, ('one', 'two', 'three'))
    world.run_once()
    world.is_state(failed=(a, b), green=c)


def clash_and_new_test(world: World) -> None:
    # c and d only fail together; the fourth brings a test that did not exist before it.
    world.change('one', {'features/c.txt': 'CLASH\n'})
    world.change('two', {'features/a.txt': BETTER})
    world.change('three', {'features/d.txt': 'CLASH\n'})
    a, b, c = map(world.submit, ('one', 'two', 'three'))
    world.run_once()
    world.is_state(green=(a, b), failed=c)
    check(f'with request(s) {a}, {b}, fails with request {c} added' in world.result(c)['failures'][0]['proof'], 'the later one is named, with what it was tested on')
    world.change('four', {'features/new.txt': 'BROKEN\n', SMOKES: world.in_batch(SMOKES).replace('"a": {},', '"a": {},\n  "new": {},')})
    d = world.submit('four')
    world.run_once()
    world.is_state(failed=d)
    check(world.result(d)['failures'][0]['evidence'][-1]['outcome'] == 'absent', 'a new test cannot fail without its request')


def older_failure(world: World) -> None:
    start = world.move_batch({'features/e.txt': 'BROKEN\n'})
    world.change('one', {'features/a.txt': BETTER})
    a = world.submit('one', 'godot:e')
    world.review(a)
    world.run_once()
    world.is_state(green=a)
    note = world.result(a)['notes'][0]
    check(note['verdict'] == 'older' and f'batch head {start[:9]}' in note['text'] and sum(bool(step['log']) for step in note['evidence']) >= 3,
          'the note names the batch head and the logs of every run')
    check(world.head() == start, 'a review alone does not accept the notes')
    check('Not from any request' in world.good('wait', '--id', a), 'the agent sees it was not its change')
    check('godot:e' in world.good('review', '--id', a, '--accept-notes'), 'accepting shows what is accepted')
    world.run_once()
    world.is_state(landed=a)


def broken_before_every_test(world: World) -> None:
    # The fixtures fail without any request too, so the wanted tests never get their turn: held, not tried for ever.
    world.move_batch({'prepare.txt': 'BROKEN\n'})
    world.change('one', {'features/a.txt': BETTER})
    a, runner = world.submit('one'), world.start_runner()
    world.good('now')
    wait_until(lambda: world.state(a) == 'held', 'the request is held')
    world.stop_runner(runner)
    check('suite:fixtures-regen keeps 1 test name(s) from running; not from any request' in world.detail(a), f'it says what is in the way: {world.detail(a)}')
    world.change('two', {'features/b.txt': BETTER})
    attempt = world.try_run('two', 'godot:b')
    world.run_once()
    world.is_state(failed=attempt)
    first = (world.root / f'requests/{attempt}/result.txt').read_text(encoding='utf-8').splitlines()[0]
    check('NOT TESTED, the fixtures could not be built or made: error: no fixtures' in first, f'the first line of the try says so: {first}')


def a_fixture_step_that_fails_once(world: World) -> None:
    world.change('one', {'features/a.txt': BETTER, 'prepare.txt': 'FLAKY\n'})
    a, attempt = world.submit('one'), world.try_run('one', 'godot:a')
    world.review(a)
    start = world.head()
    world.run_once()
    world.run_once()
    world.is_state(green=a, passed=attempt)
    note = world.result(a)['notes'][0]
    check(note['test'] == 'fixtures: --sparks sparks' and note['verdict'] == 'intermittent' and [step['outcome'] for step in note['evidence']] == ['fails', 'passes']
          and '(exit 5 at the first' in note['excerpt'][0], f'the note names the step and both attempts: {note}')
    check(world.head() == start, 'a review alone does not accept it')
    check('INTERMITTENT' in world.detail(attempt) and '--sparks' in world.detail(attempt), f'a try says it too: {world.detail(attempt)}')
    world.good('review', '--id', a, '--accept-notes')
    world.run_once()
    world.is_state(landed=a)


def an_engine_suite_without_tests(world: World) -> None:
    # There is no Unreal project for this CI: only the Unreal tests need it, not the build of the shipped plugin.
    attempt = world.try_run('main', 'suite:unreal-ship')
    world.run_once()
    world.is_state(passed=attempt)
    check(not (world.root / 'stamps/unreal.attempt.json').exists(), 'the build of the linked plugin is not concerned')


def pre_release_suites_are_refused(world: World) -> None:
    for suite in ('unreal-5.8', 'unreal-ship-clean', 'unity-7'):
        refused = world.ci('try', '--commit', 'main', '--tests', f'suite:{suite}')
        check(refused.code == 1 and 'belongs to the pre-release run' in refused.text, f'{suite} is refused: {refused.text}')
    check(not (world.root / 'requests').exists() or not any((world.root / 'requests').iterdir()), 'nothing was queued')


def logs_of_the_compile_suites(world: World) -> None:
    attempt = world.try_run('main', 'suite:unreal-ship,suite:unity-compile')
    world.run_once()
    world.is_state(passed=attempt)
    runs = world.root / 'runs'
    kept = {'/'.join(file.relative_to(runs).parts[2:]) for place in ('unreal-ship', 'unity-compile') for file in runs.glob(f'*/*/{place}/**/*') if file.is_file()}
    check(kept == {'unreal-ship/build.log', 'unity-compile/6000.3/player/A.rsp'}, f'the logs are with the run, the assemblies are not: {kept}')


def a_skip_fails_alone_too(world: World) -> None:
    # Run 20261223-151705: red beside engine tests, and green for the same four skips when only this suite ran again.
    world.change('one', {'skips.txt': 'a package that no project has compiled', 'features/a.txt': BETTER})
    a = world.submit('one')
    world.run_once()
    world.is_state(failed=a)
    world.change('two', {'skips.txt': 'without any engine test'})
    b = world.submit('two')
    world.run_once()
    world.is_state(failed=b)


def unreal_run_to_its_end(world: World) -> None:
    folder = world.folder / 'unreal'
    one = ['Test Started. Name={A} Path={Libera.A}', 'Test Completed. Result={Fail} Name={A} Path={Libera.A}']
    two = ['Test Started. Name={B} Path={Libera.B}', 'Test Completed. Result={Success} Name={B} Path={Libera.B}']

    def ran_all(**logs: list[str]) -> bool:
        world.write(folder, {f'ue-{name}.log': '\n'.join(lines) for name, lines in logs.items()})
        return ci_tests.unreal_ran_all(folder)
    check(not ran_all(), 'no log, no verdict')
    check(ran_all(first=['Found 2 automation tests', *one, *two]), 'a failed test does not keep the others from counting')
    check(not ran_all(second=['Found 2 automation tests', *one]), 'a test without an end')
    check(not ran_all(second=['Found 1 automation tests', *one, 'Fatal error!']), 'a crash')


def intermittent_failure(world: World) -> None:
    world.change('one', {'features/a.txt': 'FLAKY\n', 'features/net1.txt': BETTER})
    a, start = world.submit('one'), world.head()
    check(world.ci('review', '--id', a, '--accept-notes').code == 1, 'notes cannot be accepted before they exist')
    world.review(a)
    world.run_once()
    world.is_state(green=a)
    note = world.result(a)['notes'][0]
    check(note['verdict'] == 'intermittent' and [step['outcome'] for step in note['evidence']] == ['fails', 'passes'], 'both runs are in the note')
    check(world.head() == start, 'it does not land by itself')


def intermittent_beside_a_bad_one(world: World) -> None:
    world.change('one', {'features/a.txt': 'FLAKY\n'})
    world.change('two', {'features/b.txt': 'BROKEN\n'})
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.is_state(green=a, failed=b)
    check(len(world.result(a)['notes']) == 1, 'the intermittent failure is still told after the second, clean run')


def crash_in_the_middle(world: World) -> None:
    world.change('one', {'features/a.txt': 'GATE\n'})
    world.config(collectMinutes=0)
    a, runner = world.submit('one'), world.start_runner()
    wait_until(lambda: len(world.calls()) == 1, 'the run starts')
    child = world.json('runner.json')['child']
    runner.kill()
    runner.wait()
    world.is_state(testing=a)
    check(store.is_process(child['pid'], child['started']), 'the test process outlives the runner')
    world.change('fast', {'features/a.txt': 'fine again\n'})
    world.good('cancel', '--id', a)
    b = world.submit('fast')
    world.run_once()
    # With its start time: on a busy machine another program may have its process id by now.
    check(not store.is_process(child['pid'], child['started']), 'the next runner stops what the last one left')
    world.is_state(cancelled=a, green=b)
    check(len(world.calls()) == 2, f'nothing of the old run counts: {world.calls()}')


def half_done_run_starts_again(world: World) -> None:
    world.change('one', {'features/a.txt': BETTER})
    a = world.submit('one')
    # What a runner that died between testing and writing the candidate leaves behind.
    world.write(world.root, {f'requests/{a}/state.json': '{ "state": "testing", "detail": "", "run": "20200101-000000", "updated": "" }'})
    (world.root / 'runs/20200101-000000/01-candidate').mkdir(parents=True)
    world.run_once()
    world.is_state(green=a)
    check(len(world.calls()) == 1, 'it was tested, not taken as passed')
    # Moved but not written down: the branch has the candidate, so it landed.
    world.review(a)
    candidate = next((world.root / 'candidates').glob('*.json'))
    world.git('merge', '-q', '--ff-only', json.loads(candidate.read_text())['commit'], at=world.batch)
    world.run_once()
    world.is_state(landed=a)


def batch_moved_meanwhile(world: World) -> None:
    world.config(retest='all')
    world.change('one', {'features/a.txt': BETTER})
    a = world.submit('one')
    world.run_once()
    world.is_state(green=a)
    moved = world.move_batch({'features/b.txt': 'moved\n'})
    world.review(a)
    world.run_once()
    check(len(world.calls()) == 2, 'it was tested again on the new head')
    world.is_state(landed=a)
    check(world.git('rev-parse', f'{BATCH}~1') == moved, 'it sits on the new head')
    # Local changes in the way: the branch stays, and status says why.
    world.change('two', {'features/c.txt': BETTER})
    b = world.submit('two')
    world.review(b)
    world.write(world.batch, {'features/c.txt': 'local work\n'})
    head = world.head()
    world.run_once()
    check(world.head() == head and world.state(b) == 'green' and (world.batch / 'features/c.txt').read_text() == 'local work\n', 'local changes are never overwritten')
    check('does not let batch/1 move' in str(world.json('runner.json')['landing']), 'the runner says what is in the way')
    world.git('checkout', '-q', '--', 'features/c.txt', at=world.batch)
    world.run_once()
    world.is_state(landed=b)


def taken_back_after_green(world: World) -> None:
    world.config(retest='all')
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': BETTER})
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.change('three', {'features/c.txt': BETTER})
    c = world.submit('three')
    world.run_once()
    check(world.calls()[-1].endswith(' godot:c'), 'a later candidate stands on the green one and tests only what is new')
    world.good('reject', '--id', a, '--note', 'wrong idea')
    world.review(b, c)
    world.run_once()
    world.is_state(rejected=a, landed=(b, c))
    check(world.in_batch('features/a.txt') == 'fine', 'the rejected change is not in the batch')
    check(world.calls()[-1].endswith(' godot:b,godot:c'), 'the others were tested again without it')


def handed_in_again_after_green(world: World) -> None:
    world.config(retest='all')
    # One with a wrong list of tests, one with a wrong line. The runner has not taken the green candidate apart yet.
    world.change('one', {'features/a.txt': BETTER})
    world.change('two', {'features/b.txt': BETTER})
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.is_state(green=(a, b))
    check('brings nothing new' in world.ci('submit', '--commit', 'one', '--batch', BATCH).text, 'a commit of an open request is not taken twice')
    world.good('cancel', '--id', a)
    world.good('cancel', '--id', b)
    world.change('two-again', {'features/b.txt': 'even better\n'})
    c, d = world.submit('one', 'godot:e'), world.submit('two-again')
    world.review(c, d)
    world.run_once()
    world.is_state(cancelled=(a, b), landed=(c, d))
    check(world.calls()[-1].endswith(' godot:a,godot:b,godot:e'), f'both were tested again, with the wanted test: {world.calls()[-1]}')
    check(world.git('rev-list', '--count', f'main..{BATCH}') == '2', 'each change landed once')


GRAPH, GRAPH_DATA, GRAPH_SCRIPT = 'docs/design/feature-graph.md', 'Tools/test-features.json', 'Tools/Write-FeatureGraph.py'
WRITE_GRAPH = """import json, pathlib, sys
root = pathlib.Path(__file__).resolve().parent.parent
data = json.loads((root / 'Tools/test-features.json').read_text())
if data['a'] == data['b'] == 'changed' or 'impossible' in data.values():
    sys.exit('a and b do not go together')
(root / 'docs/design/feature-graph.md').write_text(' '.join(data.values()) + '\\n', newline='\\n')
"""


def graph(page: bool = True, **values: str) -> dict[str, str]:
    """The data one line each, so that changes to a and b merge; the page is one line, so that they conflict there."""
    data = {name: values.get(name, 'old') for name in ('a', 'm', 'n', 'o', 'b', 'p', 'q', 'r', 'c')}
    return {GRAPH_DATA: json.dumps(data, indent=1) + '\n'} | ({GRAPH: ' '.join(data.values()) + '\n'} if page else {})


def generated_page(world: World) -> None:
    world.move_batch({GRAPH_SCRIPT: WRITE_GRAPH, **graph()})
    world.change('one', {'features/a.txt': BETTER, **graph(a='first')})
    world.change('two', {'features/b.txt': BETTER, **graph(b='second')})
    world.write(world.repo, {'notes.md': 'the page is not in the last commit'})
    world.git('add', '-A')
    world.git('commit', '-q', '-m', 'notes', '--author', 'Somebody <somebody@example.invalid>')
    a, b = world.submit('one'), world.submit('two')
    world.run_once()
    world.is_state(green=(a, b))
    world.review(a, b)
    world.run_once()
    world.is_state(landed=(a, b))
    check(world.in_batch(GRAPH) == 'first old old old second old old old old', f'the page fits the data of both: {world.in_batch(GRAPH)}')
    check(len(world.calls()) == 1 and world.head().startswith(world.calls()[0].split()[0]), f'what was tested is what landed: {world.head()} {world.calls()}')
    check(world.git('log', '-4', '--format=%an %s', BATCH).splitlines()[:3] == ['Somebody notes', 'Test change two', 'Test change one'], 'the commits keep author and message')
    check(not world.git('status', '--porcelain', at=world.batch), 'the batch worktree is clean')
    # No conflict, but the author forgot the page. The commit is already on top of the batch.
    world.change('three', {'features/c.txt': BETTER, **graph(page=False, a='first', b='second', c='third')})
    c = world.submit('three')
    world.review(c)
    world.run_once()
    world.is_state(landed=c)
    check(world.in_batch(GRAPH).endswith('third'), f'the page was written again: {world.in_batch(GRAPH)}')
    check(not [*world.root.glob('generated-*'), *world.root.glob('index-*')], 'no folder is left behind')


def a_replay_is_remembered(world: World) -> None:
    """The script notes each time it runs, so the notes count the replays."""
    notes = world.folder / 'notes.txt'
    write = WRITE_GRAPH + f"with open(r'{notes}', 'a') as file:\n    file.write(' '.join(data.values()) + '\\n')\n"

    def replayed() -> list[str]:
        found = notes.read_text(encoding='utf-8').splitlines() if notes.exists() else []
        notes.unlink(missing_ok=True)
        return found
    world.move_batch({GRAPH_SCRIPT: write, **graph()})
    for name, change in (('one', {'a': 'first'}), ('two', {'b': 'second'}), ('three', {'c': 'third'}), ('four', {'n': 'fourth'})):
        world.change(name, {f'features/{change.popitem()[0] if False else dict(one="a", two="b", three="c", four="d")[name]}.txt': BETTER, **graph(**change)})
    a, b = world.submit('one'), world.submit('two')
    replayed()
    c = world.submit('three')
    again = [data for data in replayed() if 'third' not in data]
    check(not again, f'a hand-in replays only itself: {again}')
    world.run_once()
    check(not replayed(), 'the runner takes what the hand-ins found')
    world.is_state(green=(a, b, c))
    world.review(a, b, c)
    # The batch moves: nothing that was found on the old one counts.
    world.move_batch({'shared.txt': 'batch\ntwo\nthree\n'})
    world.run_once()
    world.run_once()
    world.is_state(landed=(a, b, c))
    check(world.in_batch('shared.txt').startswith('batch') and world.in_batch(GRAPH) == 'first old old old second old old old third',
          f"all is in the batch: {world.in_batch('shared.txt')} {world.in_batch(GRAPH)}")
    # Somebody cleaned the repository: a commit that is written down is not there any more.
    four = world.submit('four')
    for file in (world.root / 'replayed').iterdir():
        known = json.loads(file.read_text(encoding='utf-8'))
        file.write_text(json.dumps({**known, 'commit': known['commit'][::-1]}), encoding='utf-8')
    world.run_once()
    world.is_state(green=four)


def generated_page_beside_a_conflict(world: World) -> None:
    world.move_batch({GRAPH_SCRIPT: WRITE_GRAPH, **graph()})
    world.change('one', {'shared.txt': 'ONE\ntwo\nthree\n', **graph(a='first')})
    world.change('file', {'shared.txt': 'other\ntwo\nthree\n', **graph(b='second')})
    world.change('data', graph(a='other'))
    first = world.submit('one')
    for name, path, not_named in (('file', 'shared.txt', GRAPH_DATA), ('data', GRAPH_DATA, 'shared.txt')):
        refused = world.ci('submit', '--commit', name, '--batch', BATCH)
        check(refused.code == 1 and f'CONFLICT with waiting request {first}' in refused.text and path in refused.text and not_named not in refused.text,
              f'{name} is refused for {path}: {refused.text}')
    check(len(list((world.root / 'requests').iterdir())) == 1, 'nothing was queued')


def generator_that_fails(world: World) -> None:
    world.move_batch({GRAPH_SCRIPT: WRITE_GRAPH, **graph()})
    why = 'a and b do not go together'
    bad = world.change('bad', graph(page=False, c='impossible'))
    refused = world.ci('submit', '--commit', 'bad', '--batch', BATCH)
    check(refused.code == 1 and 'CONFLICT with batch head' in refused.text and why in refused.text and bad[:9] in refused.text, f'the text is told: {refused.text}')
    # Each is good; together they are not.
    world.change('one', graph(a='changed'))
    world.change('two', graph(b='changed'))
    first = world.submit('one')
    refused = world.ci('submit', '--commit', 'two', '--batch', BATCH)
    check(refused.code == 1 and f'CONFLICT with waiting request {first}' in refused.text and why in refused.text, f'the other request is named: {refused.text}')
    world.move_batch(graph(b='changed'))
    world.run_once()
    world.is_state(conflict=first)
    check(why in world.detail(first), f'the runner tells it too: {world.detail(first)}')


def the_queue_is_free_during_a_replay(world: World) -> None:
    """The generator of "slow" stands still until the test lets it go on; what happens meanwhile must count. It does so only on top of
    "one", when the list of the requests to replay is made already."""
    wait = "import time\nwhile data['c'] == 'late' and not (pathlib.Path(r'{0}') / 'go').exists():\n    (pathlib.Path(r'{0}') / 'replays').touch()\n    time.sleep(.05)\n"
    world.config(tellSeconds=0.2)
    world.move_batch({GRAPH_SCRIPT: WRITE_GRAPH, **graph()})
    for name, texts in (('one', {'features/a.txt': BETTER, **graph(c='late')}), ('rival', {'shared.txt': 'rival\ntwo\nthree\n'}), ('gone', {'features/b.txt': 'gone\n'})):
        world.change(name, texts)
    one, gone = world.submit('one'), world.submit('gone')

    def hand_in(name: str, texts: dict[str, str]) -> tuple[subprocess.Popen, Path]:
        place = world.folder / f'stop-{name}'
        place.mkdir()
        world.change(name, {**texts, GRAPH_SCRIPT: WRITE_GRAPH + wait.format(place), **graph(a=name)})
        process = subprocess.Popen(world.command('submit', '--commit', name, '--batch', BATCH), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True, encoding='utf-8', **processes.hidden_window())
        wait_until(lambda: (place / 'replays').exists(), f'{name} to be replayed')
        return process, place / 'go'
    slow, go = hand_in('slow', {'shared.txt': 'slow\ntwo\nthree\n', 'features/b.txt': BETTER})
    try:
        world.review(one)
        rival = world.submit('rival')
        world.good('cancel', '--id', gone)
        check(slow.poll() is None, 'review, submit and cancel do not wait for the replay of another')
    finally:
        go.touch()
        text = slow.communicate(timeout=PATIENCE)[0]
    check(slow.returncode == 1 and f'CONFLICT with waiting request {rival}' in text and gone not in text, f'what came and went during the replay counts: {text}')
    check(re.search(r'Still at work after \d+ s: putting request \d of \d on top of those before it\.', text) is not None, f'a slow hand-in says what it does: {text}')
    # A review alone changes nothing for a hand-in.
    calm, go = hand_in('calm', {'features/c.txt': BETTER})
    try:
        world.review(rival)
    finally:
        go.touch()
        text = calm.communicate(timeout=PATIENCE)[0]
    check(calm.returncode == 0 and 'looking again' not in text and len(list((world.root / 'requests').iterdir())) == 4, f'it is in the queue: {text}')


NODES, NODES_JA, NODE_SCRIPT = 'docs/site/node-reference.md', 'docs/site/ja/node-reference.md', 'Tools/Generate-NodeReference.py'
WRITE_NODES = """import pathlib, sys
root = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / 'Tools'))
places = __import__('Write-NodeAvailability').PLACES
names = ' '.join(path.stem for path in sorted((root / 'Editor/Assets/Nodes').glob('*.json')))
for folder, language in ((pathlib.Path(sys.argv[1]), 'en'), (pathlib.Path(sys.argv[1], 'ja'), 'ja')):
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'node-reference.md').write_text(f'{language} {places}: {names}\\n')
"""


def nodes(*names: str, pages: tuple[str, ...] = (NODES, NODES_JA)) -> dict[str, str]:
    """A file for each node, and one line in each page with all of them, so that two new nodes conflict in both."""
    texts = {NODES: f"en everywhere: {' '.join(names)}\n", NODES_JA: f"ja everywhere: {' '.join(names)}\n"}
    return {f'Editor/Assets/Nodes/{name}.json': '{}\n' for name in names} | {path: texts[path] for path in pages}


def two_pages_of_one_script(world: World) -> None:
    world.move_batch({NODE_SCRIPT: WRITE_NODES, 'Tools/Write-NodeAvailability.py': "PLACES = 'everywhere'\n", **nodes('Add', 'Wave')})
    world.change('one', {'features/a.txt': BETTER, **nodes('Add', 'Curl', 'Wave')})
    world.change('two', {'features/b.txt': BETTER, **nodes('Add', 'Noise', 'Wave')})
    # Its author wrote one page only.
    world.change('three', {'features/c.txt': BETTER, **nodes('Add', 'Sine', 'Wave', pages=(NODES,))})
    requests = [world.submit(name) for name in ('one', 'two', 'three')]
    world.run_once()
    world.review(*requests)
    world.run_once()
    world.is_state(landed=requests)
    for path, language in ((NODES, 'en'), (NODES_JA, 'ja')):
        check(world.in_batch(path) == f'{language} everywhere: Add Curl Noise Sine Wave', f'{path} has the nodes of all: {world.in_batch(path)}')
    # A script that the generator loads counts as its source.
    world.change('four', {'Tools/Write-NodeAvailability.py': "PLACES = 'somewhere'\n"})
    last = world.submit('four')
    world.review(last)
    world.run_once()
    world.is_state(landed=last)
    check(world.in_batch(NODES_JA).startswith('ja somewhere:'), f'the page follows the other script: {world.in_batch(NODES_JA)}')


def real_generators(world: World) -> None:
    """Each real script, with nothing but the files that GENERATED names, writes the pages of this checkout: a file that is missing
    in the list may only make a page poorer, not stop the script."""
    checkout = TOOLS.parent
    for entry in ci_git.GENERATED:
        for path in (entry.script, *entry.sources, *entry.paths):
            found = checkout / path
            check(found.exists(), f'{path} is there')
            for file in found.rglob('*') if found.is_dir() else [found]:
                if file.is_file():
                    text = file.read_text(encoding='utf-8')
                    world.write(world.batch, {file.relative_to(checkout).as_posix(): 'old\n' if path in entry.paths else text})
    world.move_batch({'notes.md': 'the real scripts\n'})
    world.change('one', {path: 'by hand\n' for entry in ci_git.GENERATED for path in entry.paths})
    request = world.submit('one')
    world.run_once()
    world.review(request)
    world.run_once()
    world.is_state(landed=request)
    for path in (path for entry in ci_git.GENERATED for path in entry.paths):
        check(world.in_batch(path) == (checkout / path).read_text(encoding='utf-8').strip(), f'{path} is the one of the checkout')


def stacked_work(world: World) -> None:
    world.change('zero', {'features/d.txt': BETTER})
    world.change('one', {'shared.txt': 'first\ntwo\nthree\n'})
    world.write(world.repo, {'shared.txt': 'second\ntwo\nthree\n'})
    world.git('commit', '-q', '-am', 'same line again')
    world.change('two', {'shared.txt': 'third\ntwo\nthree\n', 'features/b.txt': BETTER}, 'one')
    z, a, b = map(world.submit, ('zero', 'one', 'two'))
    world.run_once()
    world.review(z, a, b)
    world.run_once()
    world.is_state(landed=b)
    check(world.git('rev-list', '--count', f'main..{BATCH}') == '4', 'each commit landed once')
    # Work that still stands on the old commits after they landed under new hashes.
    world.change('three', {'shared.txt': 'fourth\ntwo\nthree\n', 'features/c.txt': BETTER}, 'two')
    c = world.submit('three')
    world.review(c)
    world.run_once()
    world.is_state(landed=c)
    check(world.git('rev-list', '--count', f'main..{BATCH}') == '5', 'only the new commit was added')


def end_collecting(world: World, name: str) -> None:
    """The request was handed in long ago now, so its collecting is over: the test says when, not the speed of the machine."""
    file = world.root / f'requests/{name}/request.json'
    store.write_json(file, {**world.json(f'requests/{name}/request.json'), 'submitted': '2001-01-01T00:00:00+00:00'})


def collecting_and_try_runs(world: World) -> None:
    world.config(collectMinutes=60)
    world.change('one', {'features/a.txt': 'GATE\n'})
    world.change('two', {'features/b.txt': BETTER})
    world.change('three', {'features/c.txt': BETTER})
    runner = world.start_runner()
    wait_until(lambda: (world.root / 'runner.json').exists(), 'the runner starts')
    second = world.ci('run', '--once')
    check(second.code and 'already working' in second.text, f'a second runner is refused: {second.text}')
    check(runner.poll() is None, 'the first one goes on')
    a, b, attempt = world.submit('one'), world.submit('two'), world.try_run('three', 'godot:c')
    wait_until(lambda: world.state(attempt) == 'passed', 'the try does not wait for the collecting')
    world.is_state(waiting=(a, b))
    end_collecting(world, a)
    wait_until(lambda: len(world.calls()) == 2, 'the collected run starts')
    world.is_state(testing=(a, b))
    c = world.submit('three')
    world.is_state(waiting=c, testing=(a, b))
    end_collecting(world, c)
    go(world, 1)
    wait_until(lambda: world.state(c) == 'green', 'the next run takes the request that came during the first')
    ran = [call.split()[1] for call in world.calls()]
    check(ran == ['godot:c', 'godot:a,godot:b', 'godot:c'], f'the try ran in between, not inside: {ran}')
    check(world.head() == world.git('rev-parse', 'main'), 'a try run never lands')
    world.good('stop')
    runner.wait(PATIENCE)


def a_try_on_the_batch(world: World) -> None:
    """#430: a try tests the changes of its branch on the newest batch branch, and says which commit that was."""
    def tried(name: str, *more: str) -> tuple[str, str]:
        before = len(world.calls())
        attempt = re.search(r'Try run (\d+)', world.good('try', '--commit', name, '--tests', 'godot:a', *more))[1]
        world.run_once()
        world.is_state(passed=attempt)
        commit, ran = world.result(attempt)['testedCommit'], world.calls()[before].split()[0]   # a waiting landing runs after it
        said = (world.root / f'requests/{attempt}/result.txt').read_text(encoding='utf-8')
        check(commit.startswith(ran) and f'Tested commit: {commit[:7]}' in said, f'{name}: the result names the commit that ran, {ran}: {said}')
        return commit, world.result(attempt)['tested']
    old = world.head()
    mine, clash = world.change('mine', {'features/a.txt': BETTER}), world.change('clash', {'features/b.txt': 'mine\n'})
    landing = world.submit('mine')
    world.change('above', {'features/c.txt': BETTER}, start='mine')
    commit, text = tried('above')
    check(commit == world.git('rev-parse', 'above'), f'what already sits on the batch branch is tested as it is, with the open request below it: {text}')
    head = world.move_batch({'features/b.txt': BETTER})
    commit, text = tried('mine')
    check(commit != mine and world.git('rev-parse', f'{commit}^') == head and world.git('show', f'{commit}:features/a.txt') == BETTER.strip() and head[:7] in text and mine[:7] in text,
          f'the change is tested on the new batch head: {commit} {text}')
    commit, text = tried('above')
    check(world.git('rev-list', '--count', f'{head}..{commit}') == '2', f'the open request below it comes along: {text}')
    check(tried('mine', '--as-is')[0] == mine, '--as-is tests exactly the commit')
    commit, text = tried('clash')
    check(commit == clash and 'NOT on' in text and 'features/b.txt' in text, f'one that does not fit is tested as it was handed in, and says so: {text}')
    commit, text = tried(old)
    check(commit == old and 'nothing that is not in' in text, f'an old commit of the batch is tested itself: {text}')
    world.review(landing)
    world.run_once()
    world.is_state(landed=landing)
    commit, text = tried('above')
    check(world.git('rev-list', '--count', f'{world.head()}..{commit}') == '1', f'what landed with another hash is not put there twice: {text}')


def no_runner_held_timing(world: World) -> None:
    world.config(noRunnerMinutes=0.03)
    world.change('one', {'features/a.txt': 'NORESULT\n'})
    a = world.submit('one')
    check('NO RUNNER IS ALIVE and 1 request' in world.good('status'), 'status says that nobody works')
    cut = subprocess.Popen(world.command('status'), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=engine_run.environment(world.variables))
    cut.stdout.close()   # as `status | head -1` does
    said = cut.stderr.read().decode(errors='replace')
    check(cut.wait() == 141 and not said, f'status whose reader has gone ends quietly: exit {cut.returncode}, {said}')
    alone = world.ci('wait', '--id', a)
    check(alone.code == 3 and 'NO RUNNER IS ALIVE' in alone.text, f'wait says so too and ends with 3: {alone.code}')
    world.run_once()
    world.is_state(held=a)
    check(world.ci('wait', '--id', a).code == 1, 'a held request does not look good')
    world.good('retry', '--id', a)
    world.is_state(waiting=a)
    world.good('cancel', '--id', a)
    world.is_state(cancelled=a)
    world.change('two', {'features/b.txt': 'LOCK\n'})
    b, runner = world.submit('two'), world.start_runner()
    world.good('now')
    wait_until(lambda: 'engine lock was not free' in world.detail(b), 'a busy lock sends the request back')
    check(world.state(b) == 'waiting', 'a busy lock is no failure and needs nobody')
    world.stop_runner(runner)
    world.good('cancel', '--id', b)
    look = "import os, pathlib; print('lock:', pathlib.Path('made.txt').exists() and pathlib.Path(os.environ['LIBERAFX_LOCK_DIR'], 'measure.lock').exists())"
    command = ['--prepare', sys.executable, '-c', "open('made.txt', 'w')", '--run', sys.executable, '-c', look, '--run', '--note', 'a b']
    good = re.search(r'Timing (\d+)', world.good('measure', '--commit', BATCH, *command))[1]
    bad = re.search(r'Timing (\d+)', world.good('measure', '--commit', BATCH, '--run', sys.executable, '-c', 'raise SystemExit(7)'))[1]
    loud = re.search(r'Timing (\d+)', world.good('measure', '--commit', BATCH, '--run', sys.executable, '-c', 'raise SystemExit(76)'))[1]
    world.run_once()
    world.is_state(passed=good, failed=(bad, loud))
    check(world.result(loud)['headline'].startswith('NOT QUIET'), f"a disturbed timing says so: {world.result(loud)['headline']}")
    check('lock: True' in ' '.join(world.result(good)['excerpt']), f"a timing runs after its build, under the measure lock: {world.result(good)['excerpt']}")
    check(world.result(bad)['headline'].endswith('ended with 7'), 'the exit code is told')


def withdrawn_while_it_waits_for_a_lock(world: World) -> None:
    world.config(collectMinutes=60)
    world.change('one', {'features/a.txt': BETTER})
    runner = world.start_runner()
    for engine, waits in (('unity', 'waiting for unity'), ('measure', "Waiting for engine lock 'measure'")):   # the quiet machine, and the lock itself
        # Somebody else's job, which goes on.
        other = subprocess.Popen([sys.executable, str(TOOLS / 'Invoke-WithEngineLock.py'), '--engine', engine, '--purpose', 'somebody else', '--',
                                  sys.executable, '-c', 'import time; time.sleep(900)'], env=engine_run.environment(world.variables), stdout=subprocess.PIPE)
        try:
            wait_until(lambda: (world.folder / f'locks/{engine}.lock').exists(), 'somebody holds the lock')
            time.sleep(1)
            name = re.search(r'Timing (\d+)', world.good('measure', '--commit', BATCH, '--run', sys.executable, '-c', 'print(1)'))[1]
            log = world.root / 'runs'
            wait_until(lambda: any(waits in file.read_text(encoding='utf-8', errors='replace') for file in log.glob('*/*measure/measure.log')
                                   if file.parent.parent.name == world.json(f'requests/{name}/state.json')['run']), f'the timing waits: {waits}')
            check(world.state(name) == 'running', 'and it runs')
            world.good('cancel', '--id', name)
            wait_until(lambda: world.state(name) == 'cancelled', 'the runner notices the cancel while the job waits')
            after = world.try_run('one', 'godot:a')
            wait_until(lambda: world.state(after) == 'passed', 'the runner goes on with the next request')
            check(other.poll() is None, "somebody else's job goes on")
            check(engine == 'measure' or not (world.folder / 'locks/measure.lock').exists(), 'the measuring lock is free again')
        finally:
            processes.stop_tree(other.pid)
            other.wait()
            other.stdout.close()
    world.stop_runner(runner)


def a_timing_waits_for_landings(world: World) -> None:
    world.config(collectMinutes=60)
    world.change('one', {'features/a.txt': BETTER})
    timing = re.search(r'Timing (\d+)', world.good('measure', '--commit', BATCH, '--run', sys.executable, '-c', 'print(1)'))[1]
    a, attempt = world.submit('one'), world.try_run('one', 'godot:a')
    runner = world.start_runner()
    wait_until(lambda: world.state(attempt) == 'passed', 'the try runs')
    world.is_state(waiting=(a, timing))
    end_collecting(world, a)
    wait_until(lambda: world.state(timing) == 'passed', 'the timing runs in the end')
    world.is_state(green=a)
    world.stop_runner(runner)
    order = sorted((world.json(f'requests/{name}/state.json')['run'], name) for name in (a, attempt, timing))
    check([name for _, name in order] == [attempt, a, timing], f'the try, the landing, then the timing that was handed in first: {order}')


def a_busy_queue(world: World) -> None:
    """Somebody keeps the queue for longer than a command waits: the runner loses no result and does not end."""
    world.config(lockMinutes=0.02)
    world.change('one', {'features/a.txt': 'GATE\n'})
    world.change('two', {'features/b.txt': BETTER})
    waits, runner = world.submit('two'), None

    def told() -> int:
        return world.told().count('Waiting for the queue')

    def taken(held: contextlib.ExitStack) -> bool:
        try:
            held.enter_context(store.open_alone(world.root / 'queue.lock'))
            return True
        except OSError:
            return False
    for case in ('the end of a run', 'the loop'):
        if case == 'the end of a run':
            name = world.try_run('one', 'godot:a')
            runner = world.start_runner()
            wait_until(lambda: world.calls(), 'the try to be tested')
        before = told()
        with contextlib.ExitStack() as held:
            wait_until(lambda: taken(held), 'the queue to be free for a moment')
            if case == 'the loop':
                (world.root / 'requests' / waits / 'cancel').touch()
            else:
                go(world, 1)   # the test ends only now that the queue is taken
            wait_until(lambda: told() >= before + 2, f'the runner to wait in {case}')
            check(runner.poll() is None, f'the runner is alive in {case}')
            refused = world.ci('cancel', '--id', waits)
            check(refused.code != 0 and 'The queue stayed locked' in refused.text, f'a command gives up: {refused.text}')
        wanted = (name, 'passed') if case == 'the end of a run' else (waits, 'cancelled')
        wait_until(lambda: world.state(wanted[0]) == wanted[1], f'{wanted[0]} to be {wanted[1]}')
    check(runner.poll() is None, 'the runner goes on')
    world.stop_runner(runner)


def stale_build(world: World) -> None:
    library = world.root / 'godot' / processes.library_name('liberafx_godot')
    world.change('one', {'features/a.txt': BETTER})
    a = world.submit('one')
    world.run_once()
    world.is_state(green=a)
    # The build tool misses a changed source: the tests pass, with the old binary.
    world.write(world.root, {'stub-state/stuck': ''})
    world.change('two', {GODOT_SOURCE: '// version 2\n', 'features/b.txt': BETTER})
    b, log = world.submit('two'), world.run_once()
    check('Stale build, the run does not count (godot: the sources changed' in log, f'the old binary is noticed: {log}')
    world.is_state(green=b)
    check('version 2' in library.read_text(), 'it was built from nothing')
    check(len(world.calls()) == 3, 'and tested again')
    # Somebody else writes into the CI's build folder.
    library.write_text('foreign')
    os.utime(library, (time.time() - 3600,) * 2)
    world.change('three', {'features/c.txt': BETTER})
    world.submit('three')
    check('a binary changed outside a run' in world.run_once(), 'a foreign binary is noticed')


def a_commit_from_before_an_ignore_rule(world: World) -> None:
    world.change('old', {'features/a.txt': BETTER})
    world.change('new', {'.gitignore': 'cache/\n'})
    first = world.try_run('new', 'godot:a')
    world.run_once()
    world.is_state(passed=first)
    # What a run leaves behind: ignored in the newer commit, an unknown file in the older one.
    world.write(world.root, {'wt/cache/left.pyc': 'x'})
    second = world.try_run('old', 'godot:a')
    world.run_once()
    world.is_state(passed=second)


def the_worktree_is_not_clean(world: World) -> None:
    """A file of the CI's worktree changes while the CI checks a commit out. Once: the run goes on and keeps what there was to see. Each
    time: the run is held."""
    hook = world.repo / '.git/hooks/post-checkout'

    def disturb(ending: str) -> None:
        world.write(hook.parent, {hook.name: f'#!/bin/sh\ncase "$(pwd)" in */wt) echo disturbed > features/a.txt; {ending};; esac\n'})
        hook.chmod(0o755)

    def reports() -> list[str]:
        return [file.read_text(encoding='utf-8') for file in sorted((world.root / 'runs').rglob('worktree-not-clean-*.txt'))]
    world.change('one', {'features/b.txt': BETTER})
    first = world.try_run('one', 'godot:a')
    world.run_once()   # makes the worktree
    world.is_state(passed=first)
    a = world.submit('one')
    disturb('rm -- "$0"')
    log = world.run_once()
    world.is_state(green=a)
    check('was not clean' in log and 'features/a.txt' in log, f'the log tells it: {log}')
    check(len(reports()) == 1 and all(text in reports()[0] for text in (' M features/a.txt', 'bytes, written', '+disturbed', 'ls-files --eol')), f'and the run keeps it: {reports()}')
    world.change('two', {'features/c.txt': BETTER})
    b = world.submit('two')
    disturb(':')
    log = world.run_once()
    world.is_state(held=b)
    check('twice:  M features/a.txt' in log and len(reports()) == 3, f'the second time holds the run: {log} {reports()}')


def build_nodes_of_its_own(world: World) -> None:
    """The builds of the CI share no build node with the agents: a stop must not reach theirs, and theirs must not stay in the CI's folders."""
    world.change('one', {'features/a.txt': 'NODES'})
    name = world.try_run('one', 'godot:a')
    world.run_once()
    world.is_state(passed=name)
    logs = ''.join(file.read_text(encoding='utf-8') for file in (world.root / 'runs').rglob('*.log'))
    check('MSBUILDDISABLENODEREUSE=1 DOTNET_CLI_USE_MSBUILD_SERVER=0' in logs, f'the variables reach the suites: {logs}')


def its_compiles_come_first(world: World) -> None:
    world.change('one', {'features/a.txt': 'SLOTS'})
    name = world.try_run('one', 'godot:a')
    world.run_once()
    world.is_state(passed=name)
    logs = ''.join(file.read_text(encoding='utf-8') for file in (world.root / 'runs').rglob('*.log'))
    check('LIBERAFX_COMPILES_FIRST=1 LIBERAFX_ENGINE_SLOTS=compile=3' in logs, f'the suites have one compile slot more than an agent: {logs}')


def out_of_memory(world: World) -> None:
    """An editor that was stopped for want of memory says nothing about the requests: they run again, and nobody is searched for."""
    world.config(collectMinutes=60)
    world.change('good', {'features/a.txt': 'new\n', 'features/net1.txt': BETTER})
    world.change('short', {'features/b.txt': 'MEMORY\n'})
    a, b, runner = world.submit('good'), world.submit('short'), world.start_runner()
    world.good('now')
    wait_until(lambda: 'out of memory' in world.detail(b), 'a stop for memory sends the requests back')
    check(world.state(a) == world.state(b) == 'waiting' and 'not judged' in world.detail(b), f'no request is at fault: {world.state(a)}, {world.state(b)}, {world.detail(b)}')
    world.stop_runner(runner)
    log = world.told()
    check('(300s of it waiting for memory)' in log, f'the wait for memory is told apart: {log}')
    check('rerun' not in log and 'without any of these requests' not in log, f'nobody is searched for: {log}')
    # What the other suites of that run said still counts.
    world.good('cancel', '--id', b)
    world.config(collectMinutes=0)
    before = len(world.calls())
    world.run_once()
    world.is_state(green=a)
    check([names_of(call) for call in world.calls()[before:]] == [{'godot:a'}], f'only the suite without a verdict runs again: {world.calls()[before:]}')
    # An editor that takes it all by itself would do so again in every run: somebody has to look.
    world.change('greedy', {'features/c.txt': 'OWNMEMORY\n'})
    c, runner = world.try_run('greedy', 'godot:c'), world.start_runner()
    wait_until(lambda: world.state(c) == 'held', 'an editor that takes the memory itself is not run again and again')
    world.stop_runner(runner)
    check('54.0 GB' in world.detail(c), f'the size is told: {world.detail(c)}')
    # The tests of the runners print the same line; there it is an ordinary failure.
    step = world.folder / 'step'
    step.mkdir()
    line = f'FAIL: the editor was {memory_watch.STOPPED}'
    (step / 'select.log').write_text(f'==> [docs-links] x\n{line}\n==> [unreal] x\nfine\n', encoding='utf-8')
    check(not ci_tests.memory_stop(step, 'docs-links') and not ci_tests.memory_stop(step, 'unreal'), 'the line of another suite does not count')


def a_folder_in_use(world: World) -> None:
    """Windows deletes no folder that a process works in, and no file that one has open without sharing."""
    if not processes.WINDOWS:
        return
    folder, started = world.folder / 'busy/inside', []
    folder.mkdir(parents=True)
    (folder / 'open.txt').write_text('x')

    def use(seconds: float, how: str, place: Path) -> subprocess.Popen:
        started.append(subprocess.Popen([sys.executable, '-c', f'{how}; import time; print("ready", flush=True); time.sleep({seconds})'], cwd=place, stdout=subprocess.PIPE))
        started[-1].stdout.readline()
        return started[-1]

    def refused(process: subprocess.Popen) -> str:
        try:
            files.remove_tree(folder.parent, waits=(0.1, 0.1))
        except PermissionError as error:
            check(process.poll() is None, 'whoever uses the folder is named, not stopped')
            check('3 tries in 0.2 s' in str(error) and f'process {process.pid},' in str(error), f'the error names the process {process.pid}: {error}')
            return str(error)
        raise AssertionError('a folder in use was deleted')
    try:
        reader = use(60, f'file = open({str(folder / "open.txt")!r})', world.folder)
        check('open.txt' in refused(reader), 'the open file is named')
        reader.kill()
        reader.wait()
        worker = use(60, 'pass', folder)
        check('inside' in refused(worker), 'the working folder is named')
        worker.kill()
        worker.wait()
        folder.mkdir(parents=True, exist_ok=True)
        use(1.5, 'pass', folder)
        files.remove_tree(folder.parent)
        check(not folder.parent.exists(), 'what is let go after a moment is deleted')
    finally:
        for process in started:
            process.kill()
            process.communicate()


def links_into_other_checkouts(world: World) -> None:
    # The Unreal test project sees its plugin through a link; neither copying nor deleting may go through it.
    elsewhere, project = world.folder / 'elsewhere', world.folder / 'project/My.uproject'
    world.write(elsewhere, {'source.cpp': 'somebody\'s work'})
    world.write(project.parent, {'My.uproject': '{}', 'Content/a.uasset': 'x', 'Saved/log.txt': 'x', 'Plugins/Other/b.txt': 'x'})
    link(project.parent / 'Plugins/Linked', elsewhere)
    world.config(keepRuns=3)
    world.good('prepare', '--unreal-source', str(project))
    config = world.json('config.json')
    copy = Path(config['unrealProject'])
    check(copy == world.root / 'ue/My/My.uproject' and config['keepRuns'] == 3, f'the copy is in the settings, beside the others: {config}')
    there = {file.relative_to(copy.parent).as_posix() for file in copy.parent.rglob('*') if file.is_file()}
    check(there == {'My.uproject', 'Content/a.uasset', 'Plugins/Other/b.txt'}, f'build output and links stay out: {there}')
    # The logs of the last run are deleted before the next one; here a link is inside, and then the folder is one itself.
    for place in ('logs/inner', 'logs'):
        world.write(world.root, {'work/kept.txt': ''})
        (world.root / 'work' / place).parent.mkdir(parents=True, exist_ok=True)
        link(world.root / 'work' / place, elsewhere)
        attempt = world.try_run('main', 'godot:a')
        world.run_once()
        world.is_state(passed=attempt)
        check(not (world.root / 'work/logs').exists() and (elsewhere / 'source.cpp').exists(), 'the link is gone, its target is not')


def link(place: Path, target: Path) -> None:
    """A folder link that needs no rights: a junction on Windows."""
    if processes.WINDOWS:
        import _winapi
        _winapi.CreateJunction(str(target), str(place))
    else:
        place.symlink_to(target)


def start_lets_the_caller_go(world: World) -> None:
    # As in `LocalCi.py start | tail`: whoever reads the output waits until nobody has it open any more.
    starter = subprocess.Popen(world.command('start'), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=engine_run.environment(world.variables))
    said: list[bytes] = []
    reader = threading.Thread(target=lambda: said.append(starter.stdout.read()), daemon=True)
    reader.start()
    reader.join(PATIENCE)
    ended, runner = not reader.is_alive(), world.json('runner.json')
    check(processes.is_running(runner['pid']), 'the runner is alive after start')
    world.good('stop', '--now')
    check(processes.wait_gone(runner['pid'], PATIENCE), 'it stops')
    check(ended, 'the output of start ends with start')
    check(b'Runner: alive' in said[0], f'start says that it runs: {said}')


def the_scripts_change(world: World) -> None:
    own = copy_tools(world.tools, world.folder / 'tools')
    world.config(collectMinutes=0)
    first = world.start_runner(own)
    wait_until(lambda: (world.root / 'runner.json').exists(), 'the runner starts')

    def lands(name: str, feature: str) -> None:
        world.change(name, {f'features/{feature}.txt': BETTER})
        request = world.submit(name)
        world.review(request)
        wait_until(lambda: world.state(request) == 'landed', f'{name} lands')
    with open(own / 'liberatools/test_names.py', 'a', encoding='utf-8') as file:
        file.write('# changed\n')
    first.wait(PATIENCE)
    second = world.json('runner.json')['pid']
    check(second != first.pid and processes.is_running(second), 'another runner took over')
    lands('one', 'a')
    # Scripts that do not start: the runner that works goes on.
    (own / 'LocalCi.py').write_text('raise SystemExit("it does not start")\n', encoding='utf-8')
    wait_until(lambda: 'it does not start' in world.told(), 'the log says why nobody took over')
    lands('two', 'b')
    check(world.json('runner.json')['pid'] == second, 'the old one still works')
    world.good('stop')
    check(processes.wait_gone(second, PATIENCE), 'it stops')


SCENARIOS = {function.__name__.replace('_', ' '): function for function in (
    conflict_at_submit, a_merge_commit_at_submit, conflict_of_stacked_work, green_lands_after_review, change_that_needs_no_test, one_of_three_is_bad, equally_likely_requests_are_halved, rejected_during_the_search, two_rejected_and_a_restart, a_failure_shows_while_the_run_goes_on, a_file_in_no_feature, a_gap_at_submit, the_real_check_apart, called_from_another_checkout, the_check_breaks,
    a_gap_that_shows_late, retest_affected_only, a_repair_after_a_stop, a_repair_during_the_run, a_repair_in_a_run_that_stops, a_repair_during_the_search, a_repair_that_is_none, a_repair_of_one_of_two, a_suite_beside_a_single_test, a_held_run, the_same_requests_again, a_chain_of_repairs, a_stopped_run, nothing_is_kept_in_doubt, another_batch_head, new_tests_run, names_of_new_tests, two_bad_ones_two_suites, clash_and_new_test, older_failure, broken_before_every_test,
    a_fixture_step_that_fails_once,
    an_engine_suite_without_tests, pre_release_suites_are_refused, logs_of_the_compile_suites, a_skip_fails_alone_too, unreal_run_to_its_end, intermittent_failure, intermittent_beside_a_bad_one, crash_in_the_middle, half_done_run_starts_again,
    batch_moved_meanwhile, taken_back_after_green, handed_in_again_after_green, stacked_work, collecting_and_try_runs, a_try_on_the_batch, no_runner_held_timing, withdrawn_while_it_waits_for_a_lock, a_timing_waits_for_landings,
    a_replay_is_remembered, generated_page, generated_page_beside_a_conflict, generator_that_fails,
    two_pages_of_one_script, real_generators, the_queue_is_free_during_a_replay,
    a_busy_queue, stale_build, a_commit_from_before_an_ignore_rule, the_worktree_is_not_clean, build_nodes_of_its_own, its_compiles_come_first, out_of_memory, a_folder_in_use, links_into_other_checkouts, start_lets_the_caller_go, the_scripts_change)}

# file, text, what it becomes, the scenario that must notice, what is broken
MUTATIONS = [
    ('runner', "[*names, *taken_in]", "names", a_repair_in_a_run_that_stops, 'a repair stays behind when its run stops'),
    ('runner', "    _back_to_the_queue(ci, 'testing', why='its run", "    str('its run", a_repair_in_a_run_that_stops, 'a lost request is never found'),
    ('runner', "    ci.patient = True\n", "", a_busy_queue, 'the runner gives up on a busy queue'),
    ('tests', "engine_lock.compiles_first(), ", "", its_compiles_come_first, 'the compiles of the CI wait behind those of agents'),
    ('tests', "'MSBUILDDISABLENODEREUSE': '1', ", "", build_nodes_of_its_own, 'the CI shares build nodes'),
    ('tests', "if stop := memory_stop(step, suite):", "if False:", out_of_memory, 'a request is blamed for the memory of the machine'),
    ('tests', "later=memory_watch.OWN_FAULT not in stop)", "later=True)", out_of_memory, 'an editor that eats the memory runs for ever'),
    ('build', "for last in (False, True):", "for last in (True,):", the_worktree_is_not_clean, 'no second try for the worktree'),
    ('landing', "if missing := [name for name, review in reviews.items() if not review]:", "reviews = {name: review or {'acceptedNotes': ''} for name, review in reviews.items()}\n    if missing := []:",
     green_lands_after_review, 'review is not needed'),
    ('landing', "f'{branch} moved' if head != candidate['base'] else ''", "''", batch_moved_meanwhile, 'a moved branch is not noticed'),
    ('landing', "if notes and not any(", "if False and not any(", older_failure, 'notes need no acceptance'),
    ('landing', "back = [entry['id'] for entry in entries if ci.taken_back(entry['id'])]", "back = []", taken_back_after_green, 'a rejected request lands'),
    ('git', "if merge.code == 1:", "if False:", conflict_at_submit, 'conflicts are not seen'),
    ('isolate', "if problem not in old}", "}", a_gap_at_submit, 'a hand-in is blamed for the gap of the batch'),
    ('isolate', "if problem in again}", "}", a_gap_at_submit, 'a check that broke once refuses a hand-in'),
    ('isolate', "_gaps_in(code, lines)} | found", "_gaps_in(code, lines)}", a_gap_at_submit, 'a selection that cannot be made is found by the landing only'),
    ('tests', "'GIT_INDEX_FILE': str(index), 'PYTHONIOENCODING'", "'GIT_INDEX_FILE': None, 'PYTHONIOENCODING'", a_gap_at_submit, 'the check looks at the files of another checkout'),
    ('git', "if not again and (known", "if False and (known", a_replay_is_remembered, 'every hand-in replays the whole queue'),
    ('git', "[_RULES, onto, commits]", "[_RULES, commits]", a_replay_is_remembered, 'a result counts on any commit'),
    ('git', "lost = not resolve(ci, candidate.commit)", "lost = False", a_replay_is_remembered, 'a commit that is gone is believed in'),
    ('git', "if not all(pages.get(file) for file in files):", "if True:", generated_page, 'a generated page conflicts'),
    ('git', "if not all(pages.get(file) for file in files):", "if not any(pages.get(file) for file in files):", generated_page_beside_a_conflict, 'a real conflict hides behind the page'),
    ('git', "if blobs != object_ids(ci, commit, page.paths):", "if False:", generated_page, 'the old page lands'),
    ('git', "for path in page.paths}\n            if not all", "for path in page.paths[:1]}\n            if not all", two_pages_of_one_script, 'the second page of a script conflicts'),
    ('git', "'Editor/Assets/Enums', ", "", real_generators, 'the list of sources has a gap'),
    ('runner', "for text in run.second_attempts:", "for text in ():", a_fixture_step_that_fails_once, 'a second attempt of a fixture step is hidden'),
    ('git', "if refused or text:", "if refused:", generator_that_fails, 'a generator that fails is ignored'),
    ('git', "return resolve(ci, f'refs/heads/{branch}'), tip(ci, branch), requests", "return ()", the_queue_is_free_during_a_replay, 'what comes during a replay is overlooked'),
    ('git', "if done.returncode:", "if False:", generator_that_fails, 'the text of the generator is lost'),
    ('git', "own_commits(ci, request['commit'], base, stacked)", "own_commits(ci, request['commit'], base, [])", stacked_work, 'stacked commits are replayed twice'),
    ('git', "elif ci.taken_back(other['id']):", "elif False:", handed_in_again_after_green, 'a withdrawn request keeps its commits'),
    ('git', " or any(ci.taken_back(entry['id']) for entry in store.listed(candidate['requests'])):", ":", handed_in_again_after_green, 'a candidate that falls apart is built on'),
    ('isolate', "item.verdict = 'older' if item.key in before else 'request'", "item.verdict = 'request'", older_failure, 'the batch head is not compared'),
    ('isolate', "'request' if item.key in again else 'intermittent'", "'request'", intermittent_failure, 'the unchanged rerun is ignored'),
    ('isolate', "if any(ci.taken_back(own.request['id']) for own in candidate.steps):", "if False:", rejected_during_the_search, 'the search goes on for a rejected request'),
    ('runner', "return Outcome([], notes, step)\n        if repaired", "return Outcome([], [], step)\n        if repaired", rejected_during_the_search, 'what the ended search found is lost'),
    ('isolate', "if chosen:\n", "if False:\n", a_repair_during_the_run, 'a repair waits until the search has ended'),
    ('isolate', "chosen.update({other: waiting[other] for other in [*below, name]})", "chosen[name] = request", a_repair_during_the_run, 'a repair comes without what it stands on'),
    ('isolate', "        else:\n            return\n", "", a_repair_of_one_of_two, 'a failure without a repair is passed over'),
    ('isolate', "[*candidate.steps, *candidate.conflicts]}", "[]}", a_repair_during_the_run, 'a repair that stands on a request of the candidate is not taken'),
    ('runner', "                self.earlier = notes\n                self.repaired", "                self.repaired", a_repair_during_the_search, 'what the search had found is lost'),
    ('isolate', "if other.key in fails:", "if other.key not in fails:", clash_and_new_test, 'the search goes the wrong way'),
    ('isolate', "suspects[len(suspects) // 2]", "suspects[0]", equally_likely_requests_are_halved, 'the search tries one request after the other'),
    ('isolate', "if git.test_exists(ci, commit, test) or", "if True or", clash_and_new_test, 'a test that is not there yet is run'),
    ('isolate', "if _BROKEN in last.gaps:", "if False:", the_check_breaks, 'a hiccup of the check blames a request'),
    ('isolate', "gaps or [_BROKEN] if code", "gaps if code", the_check_breaks, 'a check that breaks passes'),
    ('isolate', "    if code:\n", "    if False:\n", a_file_in_no_feature, 'the file in no feature is not named'),
    ('isolate', "mine = [gap for gap in still_open if gap not in before.gaps]", "mine = still_open", a_file_in_no_feature, 'the last request is blamed for every gap'),
    ('isolate', "gap.endswith(test_selection.GAP_NOTES)", "False", a_file_in_no_feature, 'a script is called a file in no feature'),
    ('runner', "gap.excerpt) for gap in gaps]", "gap.excerpt) for gap in []]", a_file_in_no_feature, 'a gap of the batch is kept quiet'),
    ('kept', "needed += [test for test in step.open if not known(test)]", "pass", a_repair_after_a_stop, 'a test that failed counts as passed'),
    ('kept', "if any(map(_JUDGES.fullmatch, changed)):", "if False:", nothing_is_kept_in_doubt, 'a change of the build or the test tools keeps passes'),
    ('kept', " or not _same_settings(ci, path, started)", "", nothing_is_kept_in_doubt, 'a pass of another engine counts'),
    ('kept', "time.time() - started > MAX_AGE", "False", nothing_is_kept_in_doubt, 'an old pass counts'),
    ('tests', "if _FIXTURE_CTEST not in tests or not single:", "if True:", a_suite_beside_a_single_test, 'the suite is lost beside a single test'),
    ('kept', "and tests.memory_stop(path, row['Suite'])]", "and False]", out_of_memory, 'a stop for memory throws the whole run away'),
    ('kept', "(-fixture-ctest)?", "", a_suite_beside_a_single_test, 'the call of its own leaves no evidence'),
    ('kept', "reverse=True):\n        try", "reverse=False):\n        try", a_chain_of_repairs, 'the oldest pass counts, not the last run'),
    ('kept', "needed += [hit for hit in hits if", "needed += [hit for hit in [] if", another_batch_head, 'what changed is lost behind the pass of its kind'),
    ('kept', "found += git.new_tests(ci, before, after)", "pass", new_tests_run, 'a test that is new counts as passed'),
    ('kept', "head = git.rewritten(ci, after, git.line(ci, 'rev-parse', f'{after}^{{tree}}'), before)", "head = after", a_chain_of_repairs, 'what only the older candidate has is overlooked'),
    ('tests', "store.write_json(step / 'results.json', {**progress.results(commit), 'untrusted': untrusted})", "pass", a_stopped_run, 'a stopped run leaves nothing'),
    ('runner', "'waiting', why)", "'green', why)", half_done_run_starts_again, 'a half-done run counts as passed'),
    ('runner', "self.removed, self.earlier = True, notes\n                active", "self.removed = True\n                active", intermittent_beside_a_bad_one, 'an intermittent failure is forgotten'),
    ('runner', "held.enter_context(store.open_alone(ci.root / 'runner.lock'))", "pass", collecting_and_try_runs, 'two runners work at once'),
    ('runner', "tests.stop_program(child['pid'])", "pass", crash_in_the_middle, 'the old test process goes on'),
    ('runner', "if any(item.key == note['test'] for item in run.failed):", "if False:", broken_before_every_test, 'a broken preparation is tried for ever'),
    ('runner', "if not once and own_files() != loaded:", "if False:", the_scripts_change, 'the runner goes on with old scripts'),
    ('runner', "stdout=out, stderr=errors, close_fds=True", "stdout=None, stderr=None, close_fds=False", start_lets_the_caller_go, 'the runner keeps the output of start'),
    ('runner', "ci.give_up = ci.file(name, 'cancel')", "ci.give_up = None", withdrawn_while_it_waits_for_a_lock, 'a cancel waits for the end of the job'),
    ('runner', "request['kind'] == 'measure' and not land]", "request['kind'] == 'measure']", a_timing_waits_for_landings, 'a timing goes before a landing'),
    ('runner', "early = next((item", "early = None and next((item", broken_before_every_test, 'a try does not say that nothing was tested'),
    ('runner', "git.for_trial(ci, request['commit'])", "(request['commit'], '')", a_try_on_the_batch, 'a try stays on its old base'),
    ('git', "return commit, f'{short(commit)} as handed in, NOT on", "return onto, f'{short(commit)} as handed in, NOT on", a_try_on_the_batch, 'a conflict loses the change'),
    ('store', "if gone:", "if False:", one_of_three_is_bad, 'stacked work lands without its base'),
    ('build', "or os.path.islink(os.path.join(folder, name)) or os.path.isjunction(os.path.join(folder, name))", "", links_into_other_checkouts, 'the copied project brings a link along'),
    ('tests', "if engines or _engine_suite(ci, tests):", "if engines:", an_engine_suite_without_tests, 'the suite is skipped for want of an engine'),
    ('tests', "('ue-ship', 'unreal-ship'), ", "", logs_of_the_compile_suites, 'the logs of the shipped plugin are lost'),
    ('tests', "folder.rglob('*') if source == 'unity-compile' else ", "", logs_of_the_compile_suites, 'the command lines of the Unity compile are lost'),
    ('tests', "                _copy_logs(self.ci, self.step, self.since)\n", "", a_failure_shows_while_the_run_goes_on, 'the logs of a red suite wait for the end of the run'),
    ('tests', "            if watch:\n", "            if False:\n", a_failure_shows_while_the_run_goes_on, 'a failure is told only at the end'),
    ('tests', "'LIBERAFX_REQUIRE_NO_SKIPS': '1'", "'LIBERAFX_REQUIRE_NO_SKIPS': None", a_skip_fails_alone_too, 'a rerun without engine tests accepts what the run refused'),
    ('tests', "if stale:", "if False:", stale_build, 'a stale build passes'),
    ('tests', "an engine lock was not free in time', later=True)", "an engine lock was not free in time')", no_runner_held_timing, 'a busy lock is not tried again'),
]


# --- Running them ----------------------------------------------------------------------------------------------------------
def copy_tools(source: Path, target: Path) -> Path:
    target.mkdir(parents=True)
    for name in ('LocalCi.py', 'Invoke-WithEngineLock.py'):
        shutil.copy(source / name, target)
    shutil.copytree(source / 'liberatools', target / 'liberatools', ignore=shutil.ignore_patterns('__pycache__'))
    return target


def play(scenario: Callable[[World], None], folder: Path, tools: Path) -> str:
    """'' when it passes, else what went wrong."""
    world = None
    try:
        world = World(folder, tools)
        scenario(world)
        return ''
    except Exception as error:
        place = traceback.extract_tb(error.__traceback__)
        line = next((frame.lineno for frame in place if frame.name == scenario.__name__), place[-1].lineno)
        return f'line {line}: {type(error).__name__}: {error}'
    finally:
        if world:
            world.close()


def run_scenario(name: str, folder: Path) -> bool:
    started = time.monotonic()
    problem = play(SCENARIOS[name], folder, TOOLS)
    print(f"{'FAIL:' if problem else 'PASS'} {name} ({time.monotonic() - started:.0f}s)" + (f'\n{problem}' if problem else ''))
    return not problem


def run_mutation(mutation: tuple, folder: Path) -> bool:
    module, old, new, scenario, what = mutation
    name = scenario.__name__.replace('_', ' ')
    tools = copy_tools(TOOLS, folder / 'mutated')
    file = tools / f'liberatools/local_ci/{module}.py'
    text = file.read_text(encoding='utf-8')
    if text.count(old) != 1:
        print(f'FAIL: {module}.py has this text {text.count(old)} times, not once: {old}')
        return False
    file.write_text(text.replace(old, new), encoding='utf-8')
    problem = play(scenario, folder / 'w', tools)
    print(f"noticed: {what} -> [{name}] {' '.join(problem.split())[:200]}" if problem else f'FAIL: not noticed by [{name}]: {what}')
    return bool(problem)


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scenario', nargs='+', default=list(SCENARIOS), choices=SCENARIOS, metavar='NAME')
    parser.add_argument('--list', action='store_true')
    parser.add_argument('--mutations', action='store_true')
    parser.add_argument('--jobs', type=int, default=6)
    options = parser.parse_args()
    if options.list:
        print(*SCENARIOS, sep='\n')
        return 0
    started = time.monotonic()
    function, work = (run_mutation, MUTATIONS) if options.mutations else (run_scenario, options.scenario)
    base = Path(tempfile.mkdtemp(prefix='lci-', dir=paths.scratch_root())).resolve()
    try:
        # A runner is made to outlive whoever started it, so one that is played here would run on for ever when this test is killed.
        with processes.children_end_with_me(), concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
            good = list(pool.map(function, work, [base / str(number) for number in range(len(work))]))
    finally:
        files.remove_tree(base, ignore_errors=True)
    what = 'broken places noticed' if options.mutations else 'scenarios of the local CI passed'
    print(f"{'OK' if all(good) else 'FAIL'}: {sum(good)} of {len(good)} {what} in {time.monotonic() - started:.0f}s.")
    return 0 if all(good) else 1


if __name__ == '__main__':
    sys.exit(main())

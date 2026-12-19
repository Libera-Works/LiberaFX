"""#279: the images engine tests read back, saved as PNG in a full engine run only.

Select-Tests --run --include-engines sets LIBERAFX_TEST_CAPTURES to <work>/captures (empty at the start of the run). Each engine
runner turns that into LIBERAFX_TEST_CAPTURE_DIR for the engine process it starts:
  <root>/<engine>/<test>   Unity (one process per verification), Godot (one per smoke and renderer)
  <root>/<engine>          Unreal (one editor runs every test; its helper adds the test's name)
The engine-side helpers (LiberaTestCapture in Unreal, Unity and Godot) save only while LIBERAFX_TEST_CAPTURE_DIR is set, so a
run without it, and every everyday run, behaves exactly as before. Timed tests ("timed": true in smokes.json /
verifications.json, Benchmark tests in Unreal) never get a folder.
After the run the runner renames the folder of a failed test to FAIL_<test>."""
import os
import re
from pathlib import Path

from . import files

FAIL_PREFIX = 'FAIL_'
VARIABLE = 'LIBERAFX_TEST_CAPTURE_DIR'


def capture_root(engine: str) -> Path | None:
    """The engine's capture folder for this run, None when captures are off (LIBERAFX_TEST_CAPTURES unset)."""
    root = os.environ.get('LIBERAFX_TEST_CAPTURES')
    return Path(os.path.abspath(root)) / engine if root else None


def capture_name(test: str) -> str:
    """A test's folder name: the characters Windows refuses become '_'."""
    return re.sub(r'[<>:"/\\|?*\x00-\x1f]', '_', test).strip(' .') or '_'


def open_capture(engine: str, test: str = '') -> Path | None:
    """The folder for LIBERAFX_TEST_CAPTURE_DIR of the next engine process, created; None when captures are off. Without a
    test: the engine's own folder (Unreal)."""
    root = capture_root(engine)
    if not root:
        return None
    folder = root / capture_name(test) if test else root
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def complete_capture(folder: Path | None, failed: bool) -> None:
    """After a test: an empty folder is removed; that of a failed test is renamed FAIL_<name> (a stale one is replaced)."""
    if not folder or not folder.is_dir():
        return
    if not any(item.is_file() for item in folder.rglob('*')):
        files.remove_tree(folder)
        return
    if not failed or folder.name.startswith(FAIL_PREFIX):
        return
    target = folder.with_name(FAIL_PREFIX + folder.name)
    files.remove_tree(target)
    folder.rename(target)


def complete_all(engine: str, failed_tests: list[str]) -> None:
    """After a run of many tests in one process (Unreal): every folder the engine wrote."""
    root = capture_root(engine)
    if not root or not root.is_dir():
        return
    failed = {capture_name(test).lower() for test in failed_tests}
    for folder in [item for item in root.iterdir() if item.is_dir() and not item.name.startswith(FAIL_PREFIX)]:
        complete_capture(folder, folder.name.lower() in failed)


def capture_summary(root: Path) -> list[dict]:
    """Per engine folder under the captures root: tests with images, PNG count, failed tests with images."""
    if not root.is_dir():
        return []
    rows = []
    for engine in sorted((item for item in root.iterdir() if item.is_dir()), key=lambda item: item.name.lower()):
        tests = [item for item in engine.iterdir() if item.is_dir()]
        rows.append({'Engine': engine.name, 'Tests': len(tests),
                     'Images': sum(1 for item in engine.rglob('*') if item.suffix.lower() == '.png' and item.is_file()),
                     'Failed': sum(1 for item in tests if item.name.startswith(FAIL_PREFIX)), 'Folder': str(engine)})
    return rows

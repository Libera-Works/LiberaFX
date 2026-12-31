"""Makes the editor screenshots of the documentation again, without a window: docs/site/images/editor/*.png.

  python Tools/Update-DocumentationScreenshots.py

Builds the test program (or takes --test-exe) and runs each capture suite with an empty LIBERAFX_DATA_ROOT of its own. Then it
names the screenshots that no document links to (--remove-unreferenced deletes them) and checks the links."""
import argparse
import os
import shutil
import sys
import tempfile
import uuid
from pathlib import Path

from liberatools import doc_links, engine_run, files, paths, processes

SUITES = ('editor', 'cpu-particle', 'gpu', 'ribbon', 'point-set', 'fluid-2d', 'procedural', 'noise', 'feature')   # --<name>-documentation


def run(what: str, command: list[str], data: Path | None = None) -> None:
    changes = {'LIBERAFX_DATA_ROOT': str(data), 'LIBERAFX_PREVIEW_LOOPBACK_ONLY': '1'} if data else {}
    ended = engine_run.wait(engine_run.start(command, cwd=paths.REPOSITORY, env=engine_run.environment(changes)), 0)
    if not ended.passed:
        raise engine_run.RunError(f'{what} failed ({ended.text()}).')


def build(scratch: Path, configuration: str) -> list[str]:
    folder = scratch / 'bin'
    run('Building the test program', ['dotnet', 'build', str(paths.REPOSITORY / 'Tests/CommentImageSmokeTests.csproj'), '-c', configuration,
                                      '--disable-build-servers', '-o', str(folder)])
    return [str(folder / processes.program_name('CommentImageSmokeTests'))]


def capture(program: list[str], scratch: Path) -> list[Path]:
    """The screenshots of all suites; two with one name are an error, since one would hide the other."""
    found: dict[str, Path] = {}
    for suite in SUITES:
        data, output = scratch / 'data' / suite, scratch / 'captures' / suite
        data.mkdir(parents=True)
        print(f'Capturing the {suite} screenshots...')
        run(f"The capture '{suite}'", [*program, f'--{suite}-documentation', str(output)], data)
        for image in sorted(output.glob('*.png')):
            if image.name.lower() in found:
                raise engine_run.RunError(f"The suite '{suite}' makes a second {image.name}.")
            found[image.name.lower()] = image
    return list(found.values())


def unreferenced(folder: Path, remove: bool) -> None:
    linked = {os.path.normcase(path) for path in doc_links.linked(paths.REPOSITORY)}
    unused = [image for image in sorted(folder.glob('*.png')) if os.path.normcase(image) not in linked]
    for image in unused if remove else []:
        image.unlink()
        print(f'Removed the unreferenced screenshot {image.name}')
    if unused and not remove:
        print(f"WARNING: no document links to these in {folder}: {', '.join(image.name for image in unused)}", file=sys.stderr)


def update(options: argparse.Namespace, scratch: Path) -> None:
    if options.test_exe and not options.test_exe.is_file():
        raise engine_run.RunError(f'There is no test program {options.test_exe}.')
    program = build(scratch, options.configuration) if not options.test_exe else \
        ['dotnet', str(options.test_exe)] if options.test_exe.suffix.lower() == '.dll' else [str(options.test_exe)]
    images = capture(program, scratch)
    options.output_directory.mkdir(parents=True, exist_ok=True)
    for image in images:
        shutil.copy2(image, options.output_directory)
    print(f'Updated {len(images)} documentation screenshot(s) in {options.output_directory}.')
    unreferenced(options.output_directory, options.remove_unreferenced)
    if not options.skip_link_check and (broken := doc_links.broken(paths.REPOSITORY)):
        raise engine_run.RunError('These links lead nowhere:\n' + '\n'.join(broken))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--configuration', default='Debug', help='of the build (default: %(default)s)')
    parser.add_argument('--test-exe', type=files.full_path, help='a built CommentImageSmokeTests (program or .dll)')
    parser.add_argument('--output-directory', type=files.full_path, default=paths.REPOSITORY / 'docs/site/images/editor')
    parser.add_argument('--scratch-directory', type=files.full_path, help='a new folder that stays, with every capture (default: a temporary one)')
    parser.add_argument('--remove-unreferenced', action='store_true')
    parser.add_argument('--skip-link-check', action='store_true')
    options = parser.parse_args()
    engine_run.open_output()
    scratch = options.scratch_directory or Path(tempfile.gettempdir()) / f'liberafx-doc-capture-{uuid.uuid4().hex}'
    try:
        scratch.mkdir(parents=True)
    except FileExistsError:
        print(f'{scratch} exists already; name a new scratch folder.', file=sys.stderr)
        return 1
    try:
        with processes.children_end_with_me():
            update(options, scratch)
    except engine_run.RunError as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    finally:
        if not options.scratch_directory:
            files.remove_tree(scratch, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())

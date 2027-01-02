"""Makes the editor screenshots of the documentation again, without a window: docs/site/images/editor/*.png.

  python Tools/Update-DocumentationScreenshots.py
  python Tools/Update-DocumentationScreenshots.py --compare <new folder>          which pictures of the documentation are out of date?
  python Tools/Update-DocumentationScreenshots.py --take <that folder> <name>...  puts these into the documentation

Builds the test program (or takes --test-exe) and runs each capture suite with an empty LIBERAFX_DATA_ROOT of its own. Then it
names the screenshots that no document links to (--remove-unreferenced deletes them) and checks the links.

--compare leaves the documentation as it is. It writes comparison.html into the folder, with the old picture, the new one and the
difference, the most different first. Look at each before you take it, and read whether the text beside it is still right."""
import argparse
import html
import os
import shutil
import sys
import tempfile
import uuid
from pathlib import Path

from liberatools import doc_links, engine_run, files, paths, processes

SUITES = ('editor', 'cpu-particle', 'gpu', 'ribbon', 'point-set', 'fluid-2d', 'procedural', 'noise', 'feature')   # --<name>-documentation
THRESHOLD = 16   # a pixel differs when a channel does by more than this, as for the pictures of the engines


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


PAGE = '''<!DOCTYPE html><meta charset="utf-8"><title>Screenshots that differ</title>
<style>body{{font:14px sans-serif;background:#222;color:#ddd}} section{{display:flex;gap:8px;margin:0 0 28px}} figure{{margin:0;flex:1}} img{{max-width:100%}}</style>
<h1>{title}</h1>
{parts}
'''


def compare(images: list[Path], manual: Path, scratch: Path) -> None:
    """Lists the pictures that differ from those of the documentation, and shows them side by side in comparison.html."""
    from liberatools import pictures  # needs Pillow, which a plain update does not
    differences = scratch / 'differences'
    differences.mkdir(exist_ok=True)
    rows = []
    for image in images:
        if not (manual / image.name).is_file():
            rows.append((101.0, image, 'new'))
            continue
        found = pictures.compare(manual / image.name, image, THRESHOLD, differences / image.name)
        if found['over'] or found['max'] > THRESHOLD or found['note']:
            rows.append((found['over'], image, f"{found['over']:.2f} %" + (f", {found['note']}" if found['note'] else '')))
    made = {image.name.lower() for image in images}
    gone = [image.name for image in sorted(manual.glob('*.png')) if image.name.lower() not in made]
    rows.sort(key=lambda row: (-row[0], row[1].name))
    title = f'{len(rows)} of {len(images)} screenshot(s) differ from {manual}'
    print(title + ('.' if not rows else ':'))
    parts = []
    for _, image, text in rows:
        print(f'  {image.name}: {text}')
        shown = [('now in the documentation', manual / image.name), ('new', image), ('difference', differences / image.name)]
        parts.append(f'<h2>{html.escape(image.name)}: {html.escape(text)}</h2><section>' + ''.join(
            f'<figure><figcaption>{what}</figcaption><img src="{path.as_uri()}"></figure>' for what, path in shown if path.is_file()) + '</section>')
    if gone:
        print(f"No suite makes these any more: {', '.join(gone)}")
    page = scratch / 'comparison.html'
    page.write_text(PAGE.format(title=html.escape(title), parts='\n'.join(parts)), encoding='utf-8', newline='\n')
    print(f'See {page}')


def take(folder: Path, names: list[str], output: Path) -> None:
    """Copies the named captures of an earlier --compare; one wrong name, and nothing is copied."""
    made = {image.name.lower(): image for image in folder.glob('captures/*/*.png')}
    wanted = [name.lower() if name.lower().endswith('.png') else name.lower() + '.png' for name in names]
    if missing := [name for name in wanted if name not in made]:
        raise engine_run.RunError(f"{folder} has no picture {', '.join(missing)}.")
    for name in wanted:
        shutil.copy2(made[name], output)
    print(f'Took {len(wanted)} documentation screenshot(s) into {output}.')


def update(options: argparse.Namespace, scratch: Path) -> None:
    if options.test_exe and not options.test_exe.is_file():
        raise engine_run.RunError(f'There is no test program {options.test_exe}.')
    program = build(scratch, options.configuration) if not options.test_exe else \
        ['dotnet', str(options.test_exe)] if options.test_exe.suffix.lower() == '.dll' else [str(options.test_exe)]
    images = capture(program, scratch)
    if options.compare:
        compare(images, options.output_directory, scratch)
        return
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
    way = parser.add_mutually_exclusive_group()
    way.add_argument('--compare', type=files.full_path, metavar='FOLDER', help='a new folder: take the pictures there, and show which differ from the documentation')
    way.add_argument('--take', nargs='+', metavar=('FOLDER', 'NAME'), help='the folder of an earlier --compare, and the pictures to take from it')
    parser.add_argument('--remove-unreferenced', action='store_true')
    parser.add_argument('--skip-link-check', action='store_true')
    options = parser.parse_args()
    engine_run.open_output()
    if options.take:
        folder, *names = options.take
        if not names:
            parser.error('--take needs a folder and at least one name')
        try:
            take(files.full_path(folder), names, options.output_directory)
        except engine_run.RunError as error:
            print(f'FAIL: {error}', file=sys.stderr)
            return 1
        return 0
    if options.compare and options.scratch_directory:
        parser.error('--compare names the folder already')
    kept = options.compare or options.scratch_directory
    scratch = kept or Path(tempfile.gettempdir()) / f'liberafx-doc-capture-{uuid.uuid4().hex}'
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
        if not kept:
            files.remove_tree(scratch, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())

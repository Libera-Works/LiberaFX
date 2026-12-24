"""Plays every bundled sample in Godot and saves four pictures of each, then lays the pictures out on sheets with the names of
the samples, one sheet or more for each kind (Editor/Assets/Samples/Samples.json), so that people can look through all of them. #368
Tools/Write-SampleGallery.py takes the pictures of the page Samples from here.

All samples play for the same length. The camera stands as far away as it takes to have everything in the picture that the
effect draws in that time; a sample that surrounds the camera has a fixed one. The four times are the same parts of the time in
which the effect draws something, so a hit of half a second and a fire that burns on both show four different moments. What a
game would give a sample (a Signal, a spline, moving points) comes from Tools/sample-sheets.json, as the fixed cameras do.

Godot runs in short parts, each with the engine lock of its own, and only while the computer has enough free memory. A
sample whose pictures exist is not played again: start the same command once more after a break, or with --again.

It ends with an error that names the samples when one cannot be played, or when one of its pictures shows nothing of the effect.

To compare two versions of the samples, run both and give the second run --view-of <output of the first>: it takes over the
camera and the times.

    dotnet build Converter/Cli/LiberaFx.Converter.csproj -c Release -o <converter>

CpuSharedChandelier and DirectSharedChains read a shared name of the project, which the command line does not know. Their
packages come from the test program (--shared-chandelier-fixtures, --shared-chains-fixtures): copy them to <output>/packages
under the names of the samples.

    python Tools/Write-SampleSheets.py --converter <converter> --godot-exe <exe> --build-dir <GDExtension build> --output <dir>
"""
import argparse
import json
import shutil
import subprocess
import sys
import time
from pathlib import Path

from liberatools import crash_dialogs, engine_lock, engine_run, files, memory_watch, paths, processes

LENGTH = 6.0            # seconds each sample plays
WIDTH, HEIGHT = 440, 330
COLUMNS, ROWS = 2, 9    # of samples on one sheet: below 4000 pixels both ways


def read_kinds(samples: Path) -> list[tuple[str, dict[str, dict]]]:
    """Each kind with the scenes of its samples that are there; samples that Samples.json does not know come last."""
    listed = json.loads((paths.REPOSITORY / 'Editor/Assets/Samples/Samples.json').read_text('utf-8'))['kinds']
    scenes = json.loads((paths.REPOSITORY / 'Tools/sample-sheets.json').read_text('utf-8'))['scenes']
    there = {file.stem for file in samples.glob('*.lfxproj')}
    kinds = [(kind['en'], {name: scenes.get(name, {}) for name in kind['samples'] if name in there}) for kind in listed]
    known = {name for _, scenes in kinds for name in scenes}
    if there - known:
        kinds.append(('Not in Samples.json yet', {name: scenes.get(name, {}) for name in sorted(there - known)}))
    return [(name, scenes) for name, scenes in kinds if scenes]


def read_result(options: argparse.Namespace, name: str) -> dict:
    file = options.output / 'pictures' / f'{name}.json'
    return json.loads(file.read_text('utf-8')) if file.exists() else {'name': name, 'error': 'not played'}


def fault(result: dict) -> str:
    """What is wrong with the pictures of a sample, or nothing."""
    if result.get('error'):
        return result['error']
    empty = [f'{result["times"][index]:.2g}' for index in result.get('empty') or []]
    return f'nothing to see at {", ".join(empty)} s' if empty else ''


def convert(converter: Path, samples: Path, output: Path) -> None:
    program = next((file for file in (converter / 'LiberaFxConverter.exe', converter / 'LiberaFxConverter') if file.exists()), None)
    if not program:
        raise engine_run.RunError(f'There is no LiberaFxConverter in {converter}.')
    done = subprocess.run([str(program), 'batch', str(samples), str(output), '--force'], capture_output=True, text=True, errors='replace')
    (output.parent / 'converter.log').write_text(done.stdout + done.stderr, 'utf-8')
    if done.returncode:
        print(f'The converter ended with {done.returncode}; see {output.parent / "converter.log"}')


def stage(build: Path, project: Path) -> None:
    """A Godot project with the GDExtension, laid out as an installed plugin."""
    godot = paths.REPOSITORY / 'Plugins/Godot'
    library = max((file for name in ('liberafx_godot.dll', 'libliberafx_godot.*') for file in build.rglob(name)), key=lambda file: file.stat().st_mtime, default=None)
    if not library:
        raise engine_run.RunError(f'There is no GDExtension under {build}.')
    engine_run.new_folder(project)
    (project / 'bin').mkdir()
    shutil.copy2(library, project / 'bin')
    for source in [godot / 'liberafx.gdextension', godot / 'icon.png', godot / 'plugin.cfg', *godot.glob('liberafx_*.gd'), godot / 'Tests/project.godot']:
        shutil.copy2(source, project)
    shutil.copytree(godot / 'shaders', project / 'addons/liberafx/shaders')
    shutil.copy2(paths.REPOSITORY / 'Tools/sample-sheets.gd', project / 'sample_sheets.gd')


def run_godot(options: argparse.Namespace, purpose: str, arguments: list[str], log: Path, seconds: float) -> engine_run.Exit:
    locks = engine_lock.EngineLocks()
    with locks.held('godot', purpose):
        memory_watch.wait_for_memory('godot')
        with open(log, 'wb') as out:
            process = engine_run.start([str(options.godot_exe), '--path', str(options.output / 'project'), *arguments], stdout=out,
                                       stderr=subprocess.STDOUT, env=engine_run.environment({}))
            return engine_run.wait(process, seconds)


def play(options: argparse.Namespace, scenes: dict[str, dict]) -> None:
    pictures, packages = options.output / 'pictures', options.output / 'packages'
    wanted = []
    for name, scene in scenes.items():
        result = pictures / f'{name}.json'
        if options.again or fault(read_result(options, name)):
            result.unlink(missing_ok=True)
            package = next((file for file in (packages / f'{name}.godot.lfxp', packages / f'{name}.lfxp') if file.exists()), None)
            wanted.append({**scene, 'name': name, 'package': str(package or ''), 'picture': str(pictures / name), 'result': str(result)})
    for sample in wanted[:]:
        if options.view_of and (before := options.view_of / 'pictures' / f'{sample["name"]}.json').exists():
            view = json.loads(before.read_text('utf-8'))
            if 'target' in view:
                sample['view'] = view
        if not sample['package']:
            Path(sample['result']).write_text(json.dumps({'name': sample['name'], 'error': 'the converter wrote no package'}), 'utf-8')
            wanted.remove(sample)
    for first in range(0, len(wanted), options.part):
        part = wanted[first:first + options.part]
        plan = options.output / 'plan.json'
        plan.write_text(json.dumps({'length': LENGTH, 'width': WIDTH, 'height': HEIGHT, 'samples': part}), 'utf-8')
        begin = time.monotonic()
        ended = run_godot(options, 'pictures of the bundled samples', ['--rendering-method', 'forward_plus', '--fixed-fps', '60', '--script', 'res://sample_sheets.gd', '--', str(plan)],
                          options.output / f'godot-{part[0]["name"]}.log', 90 * len(part))
        for sample in part:   # Godot ended before it came to them, or in the middle of one
            result = Path(sample['result'])
            if not result.exists():
                result.write_text(json.dumps({'name': sample['name'], 'error': f'Godot: {ended.why or ended.text()}'}), 'utf-8')
        print(f'{first + len(part)} of {len(wanted)}: {part[0]["name"]} to {part[-1]["name"]}, {time.monotonic() - begin:.0f} s, {ended.why or ended.text()}')


def note(result: dict, scene: dict) -> str:
    if result.get('error'):
        return 'no pictures: ' + result['error'].split(':')[0][:60]
    parts = [f'at {", ".join(f"{moment:.2g}" for moment in result["times"])} s']
    if 'eye' not in scene:
        distance = result['distance']
        parts.append(f'camera {distance:.0f} m away' if distance >= 10 else f'camera {distance:.1f} m away')
    elif 'note' not in scene:
        parts.append('fixed camera')
    if empty := fault(result):
        parts.append(empty.upper())
    elif not result['seconds']:
        parts.append('NOTHING SEEN')
    return ' · '.join([*parts, *([scene['note']] if 'note' in scene else [])])


def write_sheets(options: argparse.Namespace, kinds: list[tuple[str, dict[str, dict]]]) -> list[Path]:
    folder, sheets = options.output / 'sheets', []
    folder.mkdir(exist_ok=True)
    for old in folder.glob('*.jpg'):
        old.unlink()
    for number, (kind, scenes) in enumerate(kinds, 1):
        rows = []
        for name, scene in scenes.items():
            result = options.output / 'pictures' / f'{name}.json'
            if result.exists():
                rows.append({'name': name, 'note': note(json.loads(result.read_text('utf-8')), scene), 'picture': str(result.with_suffix(''))})
        size = COLUMNS * ROWS
        for page in range(0, len(rows), size):
            pages = -(-len(rows) // size)
            title = kind + (f' ({page // size + 1} of {pages})' if pages > 1 else '')
            slug = ''.join(letter if letter.isalnum() else '-' for letter in kind.lower()).replace('--', '-')
            file = folder / f'{number:02}-{slug}{f"-{page // size + 1}" if pages > 1 else ""}.jpg'
            sheets.append({'title': title, 'file': str(file), 'columns': min(COLUMNS, len(rows)), 'rows': rows[page:page + size]})
    plan = options.output / 'plan.json'
    plan.write_text(json.dumps({'width': WIDTH, 'height': HEIGHT, 'sheets': sheets}), 'utf-8')
    ended = run_godot(options, 'sheets of the sample pictures', ['--rendering-method', 'gl_compatibility', '--script', 'res://sample_sheets.gd', '--', str(plan)],
                      options.output / 'godot-sheets.log', 300)
    if not ended.passed:
        raise engine_run.RunError(f'Godot wrote no sheets: {ended.why or ended.text()}')
    return [Path(sheet['file']) for sheet in sheets]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--converter', type=files.full_path, help='the folder of LiberaFxConverter; without it the packages in <output>/packages are played')
    parser.add_argument('--samples', type=files.full_path, default=paths.REPOSITORY / 'Editor/Assets/Samples', help='the folder of the .lfxproj files')
    parser.add_argument('--godot-exe', type=files.full_path, required=True)
    parser.add_argument('--build-dir', type=files.full_path, required=True, help='the build folder of the GDExtension')
    parser.add_argument('--output', type=files.full_path, required=True)
    parser.add_argument('--names', default='', help='only these samples, with commas between them')
    parser.add_argument('--part', type=int, default=8, help='samples in one run of Godot (one turn with the engine lock)')
    parser.add_argument('--again', action='store_true', help='play samples again that have pictures')
    parser.add_argument('--view-of', type=files.full_path, help='the output of an earlier run: use its camera and times')
    options = parser.parse_args()
    engine_run.open_output()
    crash_dialogs.disable_crash_dialogs()
    try:
        kinds = read_kinds(options.samples)
        if options.names:
            names = engine_run.split_names(options.names)
            if missing := set(names) - {name for _, scenes in kinds for name in scenes}:
                raise engine_run.RunError(f'There is no sample {", ".join(sorted(missing))}.')
            kinds = [(kind, chosen) for kind, scenes in kinds if (chosen := {name: scene for name, scene in scenes.items() if name in names})]
        for folder in ('pictures', 'packages'):
            (options.output / folder).mkdir(parents=True, exist_ok=True)
        if options.converter:
            convert(options.converter, options.samples, options.output / 'packages')
        stage(options.build_dir, options.output / 'project')
        run_godot(options, 'import for the sample pictures', ['--headless', '--import'], options.output / 'godot-import.log', 300)
        play(options, {name: scene for _, scenes in kinds for name, scene in scenes.items()})
        for sheet in write_sheets(options, kinds):
            print(sheet)
        faults = [f'  {name}: {why}' for _, scenes in kinds for name in scenes if (why := fault(read_result(options, name)))]
        if faults:
            raise engine_run.RunError('\n'.join(['No complete pictures of:', *faults]))
    except (engine_run.RunError, engine_lock.LockTimeout) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())

"""What the checks of a finished game share (Test-UnityFinishedGame.py, Test-GodotFinishedGame.py): the plugin as a user gets it, the
converted effects, the shots, and what the pictures must show.

A test in the editor finds neither a class that the build strips, nor a shader variant or a file that it leaves out. So a small game is
built as one ships it, started, and its pictures are compared with those of the same scene in the editor."""
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

from . import engine_run, files, packaging, paths, plugin_parts, processes
from .engine_run import RunError

FOLDER = paths.REPOSITORY / 'Tools/FinishedGame'
PROFILE = 'LiberaFx.lfxprofile'
CHANGED = 14        # a pixel counts when a channel is this far from the empty scene, of 255
FEWEST = 400        # so many changed pixels are an effect
COARSE = (24, 14)   # the picture of the editor and that of the game are compared in fields: random values of a few particles do not count
FARTHEST = 15       # so far may a picture be from the editor's; an effect upside down was 27
CORES = 8
RUNTIME_ONLY = "take the editor, development and test parts out of the project's plugin before the game is built: what the runtime took from them is missed then"
ONLY: list[str] = []   # --only


def arguments(parser, engine: str, library: str) -> None:
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--plugin', type=files.full_path, help=f'the folder {packaging.COPY_READY[engine].folder} of a release')
    source.add_argument('--library', type=files.full_path, help=f'a release build of {library}: the plugin is put together from this checkout, as a release does it')
    parser.add_argument('--converter', type=files.full_path, help='LiberaFxConverter, of the same version')
    parser.add_argument('--output', type=files.full_path, required=True, help='a folder with a short path, for the project, the games and the pictures')
    parser.add_argument('--only', default='', help='the names of some shots, to look into a fault')
    parser.add_argument('--allow-dirty', action='store_true', help='--library with changes that are not committed')


def start(options) -> None:
    if not options.converter:
        raise SystemExit('--converter is needed: the game gets the effects of this checkout.')
    ONLY.extend(engine_run.split_names(options.only))
    use_some_cores()


def use_some_cores() -> None:
    """This process and what it starts: a game is compiled and its shaders too, on every core that they see."""
    if processes.WINDOWS and (os.cpu_count() or 1) > CORES:
        import ctypes
        kernel = ctypes.WinDLL('kernel32')
        kernel.GetCurrentProcess.restype = ctypes.c_void_p
        kernel.SetProcessAffinityMask(ctypes.c_void_p(kernel.GetCurrentProcess()), ctypes.c_size_t((1 << CORES) - 1))


def install_plugin(engine: str, options, target: Path) -> None:
    """Copies what a user copies into the project."""
    if options.plugin:
        files.copy_tree(options.plugin, target)
        return
    with packaging.scratch(options.output, 'sdk') as artifact:
        packaging.export_sdk(paths.REPOSITORY, engine, artifact / 'Source', allow_dirty=options.allow_dirty)
        for place in packaging.COPY_READY[engine].required:
            beside = options.library.with_name(Path(place).name)   # Godot's library for release exports is beside the other one
            source = beside if place.endswith('.release.dll') else options.library if place.endswith('.dll') else paths.REPOSITORY / f'Plugins/{engine}' / Path(place).name
            (artifact / 'Native' / place).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, artifact / 'Native' / place)
        packaging.stage_copy_ready(paths.REPOSITORY, engine, artifact)
        files.copy_tree(artifact / packaging.COPY_READY[engine].folder, target)


def take_out(engine: str, plugin: Path) -> int:
    """Deletes what Tools/plugin-parts/<engine>.json calls leaveOut from a project's copy of the plugin. How many files went."""
    parts, gone = plugin_parts.load(engine), 0
    for file in [file for file in plugin.rglob('*') if file.is_file()]:
        if parts.left_out(file.relative_to(plugin).as_posix()):
            files.remove_file(file)
            gone += 1
    if not gone:
        raise RunError(f'Nothing to take out of {plugin}.')
    return gone


def shots(alone: bool = False) -> list[dict]:
    """The shots, with the place of the camera in effect space. alone: those of a game that uses effects and nothing else of ours."""
    listed = json.loads((FOLDER / 'shots.json').read_text('utf-8'))['shots']
    if alone:
        listed = [shot for shot in listed if shot.get('alone')]
    if ONLY:
        listed = [shot for shot in listed if shot['name'] in ONLY]
    for shot in listed:
        yaw, pitch, far = math.radians(shot.get('yaw', 25)), math.radians(shot.get('pitch', 15)), shot['distance']
        way = (-math.sin(yaw) * math.cos(pitch), math.sin(pitch), -math.cos(yaw) * math.cos(pitch))
        shot['eye'] = [round(at + step * far, 4) for at, step in zip(shot['look'], way)]
    return listed


def convert_effects(converter: Path, engine: str, output: Path, target: Path) -> None:
    """<target>/<name>.<engine>.lfxp of every shot."""
    projects = engine_run.new_folder(output / 'effects')
    for name in {shot['name'] for shot in shots()}:
        own = FOLDER / f'{name}.lfxproj'
        shutil.copy2(own if own.is_file() else paths.REPOSITORY / f'Editor/Assets/Samples/{name}.lfxproj', projects)
    made = output / 'converted'
    files.remove_tree(made)
    done = subprocess.run([str(converter), 'batch', str(projects), str(made)], capture_output=True, text=True, encoding='utf-8', errors='replace', stdin=subprocess.DEVNULL)
    if done.returncode:
        raise RunError(f'The converter failed:\n{(done.stdout + done.stderr)[-2000:]}')
    target.mkdir(parents=True, exist_ok=True)
    for name in {shot['name'] for shot in shots()}:
        found = list(made.rglob(f'{name}.{engine.lower()}.lfxp'))
        if not found:
            raise RunError(f'The converter wrote no {name}.{engine.lower()}.lfxp.')
        shutil.copy2(found[0], target)


def run(command: list[str], log: Path, minutes: float, variables: dict | None = None, window: bool = False) -> engine_run.Exit:
    options = {}
    if window and processes.WINDOWS:   # a window that does not take the keyboard from whoever works here
        info = subprocess.STARTUPINFO()
        info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        info.wShowWindow = 4   # SW_SHOWNOACTIVATE
        options['startupinfo'] = info
    with open(log, 'ab') as out:
        process = engine_run.start(command, stdout=out, stderr=subprocess.STDOUT, env=engine_run.environment(variables or {}), **options)
        return engine_run.wait(process, minutes * 60)


# --- What the pictures show ------------------------------------------------------------------------------------------------
def _open(file: Path) -> Image.Image:
    return Image.open(file).convert('RGB')


def _largest(difference: Image.Image) -> Image.Image:
    red, green, blue = difference.split()
    return ImageChops.lighter(ImageChops.lighter(red, green), blue)


def changed_pixels(empty: Image.Image, picture: Image.Image) -> int:
    return sum(_largest(ImageChops.difference(empty, picture)).histogram()[CHANGED:])


def pink_pixels(empty: Image.Image, picture: Image.Image) -> int:
    """Unity draws with this colour what has no shader."""
    def pink(image):
        red, green, blue = image.split()
        return ImageChops.darker(ImageChops.darker(red, blue), ImageChops.invert(green)).histogram()
    return max(0, sum(pink(picture)[235:]) - sum(pink(empty)[235:]))


def distance(a: Image.Image, b: Image.Image) -> float:
    """How far the pictures are apart where they differ most: the mean of the worst twentieth of the fields, of 255."""
    values = sorted(_largest(ImageChops.difference(a.resize(COARSE, Image.BOX), b.resize(COARSE, Image.BOX))).getdata(), reverse=True)
    worst = values[:len(values) // 20]
    return sum(worst) / len(worst)


def compared(folder: Path, item: dict) -> tuple[int, int]:
    """(the pixels that are not those of the empty scene, those of them with the colour of a missing shader) of a picture of results.json."""
    empty, picture = _open(folder / item['empty']), _open(folder / item['file'])
    return changed_pixels(empty, picture), pink_pixels(empty, picture)


def could_show(folder: Path, item: dict) -> bool:
    """Whether the empty scene of a picture of results.json is mostly neither black nor white: there an effect would be seen."""
    grey = _open(folder / item['empty']).convert('L').histogram()
    return sum(grey[16:240]) > sum(grey) / 2


def look(folder: Path, reference: Path | None = None, unseen: tuple = (), known: str = '') -> tuple[list[str], list[str]]:
    """(faults, one line for each picture) of the game that wrote folder/results.json. unseen: the shots that this renderer cannot show;
    known: a pattern of what the log may say."""
    results = json.loads((folder / 'results.json').read_text('utf-8-sig'))
    faults, lines = [], []
    limits = {shot['name']: shot['apart'] for shot in shots() if 'apart' in shot}
    for item in results['pictures']:
        name = item['file'].removesuffix('.png')
        waited = f"{item['firstMilliseconds']:.0f} ms at first" + (f", {item['againMilliseconds']:.0f} ms again" if item.get('againMilliseconds') else '')
        if not (folder / item['file']).is_file():
            lines.append(f"{name}: play said {item['play']}; {waited}")
            continue
        seen, pink = compared(folder, item)
        line = f'{name}: {seen} pixels; {waited}'
        if item['shot'].endswith('-limited'):
            if seen >= FEWEST:
                faults.append(f"{name}: the project's limits do not reach the game: {seen} pixels of an effect that may have one particle")
        elif item['shot'] in unseen:
            line += ', not for this renderer'
        elif seen < FEWEST:
            faults.append(f"{name}: nothing is seen ({seen} pixels; play said {item['play']})")
        if pink > 100:
            faults.append(f'{name}: {pink} pixels have the colour of a missing shader')
        if reference and (reference / item['file']).is_file():
            apart = distance(_open(reference / item['file']), _open(folder / item['file']))
            line += f'; {apart:.0f} from the editor'
            farthest = limits.get(item['shot'], FARTHEST)
            if apart > farthest:
                faults.append(f'{name}: it looks different from the editor ({apart:.0f} of 255, at most {farthest:.0f})')
        lines.append(line)
    faults += [f'the log: {text}' for text in dict.fromkeys(results['said']) if not (known and re.search(known, text))]
    return faults, lines


def sheet(folders: dict[str, Path], target: Path) -> None:
    """One row for each picture, one column for each run."""
    names = [item['file'] for item in json.loads((next(iter(folders.values())) / 'results.json').read_text('utf-8-sig'))['pictures']]
    wide, high = 320, 180
    whole = Image.new('RGB', (wide * len(folders), (high + 14) * len(names)), (20, 20, 20))
    draw = ImageDraw.Draw(whole)
    for column, (title, folder) in enumerate(folders.items()):
        for row, name in enumerate(names):
            draw.text((column * wide + 4, row * (high + 14) + 1), f'{title}  {name}', fill=(230, 230, 230))
            if (folder / name).is_file():
                whole.paste(_open(folder / name).resize((wide, high)), (column * wide, row * (high + 14) + 14))
    whole.save(target)


def report(title: str, faults: list[str], lines: list[str]) -> bool:
    print(f"{'FAIL' if faults else 'PASS'}: {title}")
    for line in lines:
        print(f'  {line}')
    for fault in faults:
        print(f'  FAULT {fault}')
    sys.stdout.flush()
    return not faults

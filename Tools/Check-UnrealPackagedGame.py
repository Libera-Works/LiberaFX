#!/usr/bin/env python3
"""Packages a small Unreal game with the prebuilt plugin, as Development and as Shipping, starts both and looks at their pictures.

The suite unreal-ship only compiles the plugin for a game. What a finished game lacks shows here: a shader that was not cooked, a file that
stays outside the package, code that only the editor or only a build with a log has. The level holds one effect of each kind in a cell of
its own; in every game each cell has to move, and the two games have to show about the same. One more effect may not be seen: the project's
profile leaves it out (#537).

  python Tools/Check-UnrealPackagedGame.py --plugin <prebuilt plugin> --converter <LiberaFxConverter> --work <short folder> [--code]

--plugin: LiberaRuntimeForUnreal of Tools/Build-UnrealBinaryPlugin.py for that Unreal, as a release has it.
--code: a project with a C++ module, Shipping only; without it a project with Blueprints only (#522).
--keep-packages: start the games that are in --work already.
--work: the same folder each time. The Development game listens for Unreal's trace tools (TCP 1985, every address), and the engine has no switch
for that, so Windows asks once for each new path whether it may use the network. It needs none: refuse. A Shipping game opens no port.
It takes the engine locks itself. Look at <work>/<project>-<configuration>.png too: nothing here knows whether an effect looks right."""
import argparse
import contextlib
import json
import math
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

from PIL import Image, ImageChops

from liberatools import engine_lock, engine_run, files, paths, processes
from liberatools.packaging import PLUGIN, Engine, PackagingFailed



class Effect(NamedTuple):
    sample: str
    shows: str
    away: float = 0.0       # cm behind the others; a small effect stands before them
    bars: bool = False      # something for a distortion to bend
    sorted: bool = False    # its GPU sprites are sorted by View Depth, so the game needs the shaders of the sort (#574)
    limited: bool = False   # one more than the project's profile allows, and the farthest: a game that has the profile does not draw it


EFFECTS = (Effect('CpuFountain', 'CPU particles'), Effect('GpuCurlTurbulence', 'GPU particles, sorted', sorted=True), Effect('ProceduralEnergyBall', 'Procedural Material'),
           Effect('FluidFire', '2D fluid', away=-1000), Effect('FieldFluidCarry', '3D fluid', away=-600), Effect('DistortionShockwave', 'post process (distortion)', bars=True),
           Effect('CpuFountain', "the project's limits", away=600, limited=True))
COLUMNS = 4
WIDTH, HEIGHT = 1280, 720
DISTANCE, FIELD_OF_VIEW = 1500.0, 60.0          # cm and degrees
FPS, SECONDS = 30, 6
ENOUGH = 'it goes on after its last picture'       # a Shipping game does not read -seconds, so it is ended
# A cell moves when at least this part of its pixels changed by at least CHANGE of 255 at some time.
MOVING, CHANGE = 0.004, 16
ALIKE = 4.0                                      # so many times more may one game move than the other: the particles are random
LEVEL = '/Game/LiberaPackaged/L_Packaged'
# What the plugin reads from the disk while a game runs: <plugin>/... and the project's own profile (docs/site/scalability.md).
NEEDED = ('Plugins/LiberaRuntimeForUnreal/Resources/RenderTargets.json', 'Config/LiberaFx.lfxprofile')


def sort_sprites(project: Path) -> None:
    """Gives every GPU sprite renderer of the project the sort mode View Depth."""
    described = json.loads(project.read_text(encoding='utf-8-sig'))
    found = 0
    graphs = [described]
    while graphs:
        for node in graphs.pop()['Nodes']:
            if node.get('ChildGraph'):
                graphs.append(node['ChildGraph'])
            if node['Kind'] == 'GpuParticleSpriteRenderer':
                others = [parameter for parameter in node['Parameters'] or [] if parameter['Id'] != 'sortMode']
                node['Parameters'] = [*others, {'Id': 'sortMode', 'Type': 'string', 'Value': 'ViewDepth'}]
                found += 1
    if not found:
        raise PackagingFailed(f'{project.name} has no GPU sprites to sort')
    project.write_text(json.dumps(described), encoding='utf-8')


def cells() -> list[tuple[float, float, tuple[int, int, int, int]]]:
    """Of each effect: y and z of its foot in the level, and its part of the picture."""
    rows = math.ceil(len(EFFECTS) / COLUMNS)
    pixel = 2 * DISTANCE * math.tan(math.radians(FIELD_OF_VIEW / 2)) / WIDTH     # cm
    wide, high = WIDTH // COLUMNS, HEIGHT // rows
    found = []
    for index, effect in enumerate(EFFECTS):
        left, top = index % COLUMNS * wide, index // COLUMNS * high
        size = pixel * (1 + effect.away / DISTANCE)
        found.append(((left + wide / 2 - WIDTH / 2) * size, (HEIGHT / 2 - top - high * 0.75) * size, (left, top, left + wide, top + high)))
    return found


def movement(pictures: list[Path]) -> list[float]:
    """The part of each cell whose pixels changed between the pictures."""
    changed = [None] * len(EFFECTS)
    before = None
    for file in pictures:
        with Image.open(file) as opened:
            now = opened.convert('RGB').resize((WIDTH, HEIGHT))
        if before is not None:
            difference = ImageChops.difference(before, now)
            strongest = ImageChops.lighter(ImageChops.lighter(*difference.split()[:2]), difference.split()[2])
            for index, (_, _, box) in enumerate(cells()):
                part = strongest.crop(box).point(lambda value: 255 if value >= CHANGE else 0)
                changed[index] = part if changed[index] is None else ImageChops.lighter(changed[index], part)
        before = now
    return [part.histogram()[255] / (part.width * part.height) if part else 0.0 for part in changed]


def compare(moved: dict[str, list[float]]) -> list[str]:
    """What is wrong with the games, by their configuration."""
    wrong = []
    for index, (sample, kind, *_, limited) in enumerate(EFFECTS):
        of = {name: parts[index] for name, parts in moved.items()}
        if limited:
            wrong += [f"{name}: the project's limits do not reach the game: {part:.1%} of the cell move where nothing may be drawn" for name, part in of.items() if part >= MOVING]
            continue
        still = [name for name, part in of.items() if part < MOVING]
        wrong += [f'{name}: nothing moves where {sample} ({kind}) is' for name in still]
        if not still and len(of) > 1 and max(of.values()) > ALIKE * min(of.values()):
            wrong.append(f'{sample} ({kind}) does not look the same: ' + ', '.join(f'{part:.1%} of its cell move in {name}' for name, part in of.items()))
    return wrong


def missing_files(staged: str) -> list[str]:
    """staged: the lists of the files in the package, as the automation tool writes them."""
    names = staged.replace('\\', '/').lower()
    return [f'the package lacks {name}' for name in NEEDED if name.lower() not in names]


class Check:
    def __init__(self, options: argparse.Namespace):
        self.options, self.engine = options, Engine.at(options.engine_root)
        self.name = 'LiberaPackCode' if options.code else 'LiberaPack'
        self.project = options.work / self.name
        self.locks = engine_lock.EngineLocks()
        self.logs = files.full_path(options.work / 'logs')
        self.logs.mkdir(parents=True, exist_ok=True)

    def run(self, command: list, log: str, minutes: float, what: str) -> str:
        """Runs a program to its end; its output."""
        path = self.logs / f'{self.name}-{log}.log'
        with open(path, 'wb') as output:
            ended = engine_run.wait(engine_run.start([str(part) for part in command], stdout=output, stderr=subprocess.STDOUT), minutes * 60)
        text = path.read_text(encoding='utf-8', errors='replace')
        if not ended.passed:
            telling = [line.strip() for line in text.splitlines() if any(word in line for word in ('rror:', 'rror C', 'ERROR', 'FAILED', 'Traceback'))]
            raise PackagingFailed('\n'.join([f'{what}: {ended.text()}. Log: {path}', *(list(dict.fromkeys(telling))[:15] or text.splitlines()[-15:])]))
        return text

    def make_project(self) -> None:
        files.remove_tree(self.project)
        packages = self.project / 'Packages'
        (self.project / 'Config').mkdir(parents=True)
        shutil.copytree(self.options.plugin, self.project / 'Plugins' / PLUGIN)
        projects = self.project / 'Effects'
        projects.mkdir()
        for sample in {effect.sample for effect in EFFECTS}:
            shutil.copy2(paths.REPOSITORY / f'Editor/Assets/Samples/{sample}.lfxproj', projects)
        for sample in {effect.sample for effect in EFFECTS if effect.sorted}:
            sort_sprites(projects / f'{sample}.lfxproj')
        self.run([self.options.converter, 'batch', projects, packages], 'convert', 10, 'Converting the samples failed')
        described = {'FileVersion': 3, 'EngineAssociation': self.engine.version, 'Plugins': [{'Name': PLUGIN, 'Enabled': True},
                     {'Name': 'PythonScriptPlugin', 'Enabled': True, 'TargetAllowList': ['Editor']}]}
        if self.options.code:
            described['Modules'] = [{'Name': self.name, 'Type': 'Runtime', 'LoadingPhase': 'Default'}]
            self.write_code()
        engine_run.write_json(self.project / f'{self.name}.uproject', described)
        (self.project / 'Config/DefaultEngine.ini').write_text(f'''[/Script/EngineSettings.GameMapsSettings]
GameDefaultMap={LEVEL}.{LEVEL.rsplit('/', 1)[1]}
EditorStartupMap={LEVEL}.{LEVEL.rsplit('/', 1)[1]}
[/Script/Engine.RendererSettings]
r.DefaultFeature.AutoExposure=False
''', encoding='utf-8')
        allowed = sum(not effect.limited for effect in EFFECTS)
        (self.project / 'Config/LiberaFx.lfxprofile').write_text(f'[profile]\nname = Packaged\n[limits]\nbudgetEffects = {allowed}\n', encoding='utf-8')
        plan = {'folder': LEVEL.rsplit('/', 1)[0], 'level': LEVEL, 'distance': DISTANCE, 'fieldOfView': FIELD_OF_VIEW, 'effects': [
            {'name': f'FX_{effect.sample}', 'package': (packages / f'{effect.sample}.unreal.lfxp').as_posix(), 'x': effect.away, 'y': y, 'z': z, 'bars': effect.bars}
            for effect, (y, z, _) in zip(EFFECTS, cells())]}
        engine_run.write_json(self.project / 'level.json', plan)

    def write_code(self) -> None:
        source = self.project / 'Source'
        module = source / self.name
        module.mkdir(parents=True)
        for target, kind in ((self.name, 'Game'), (self.name + 'Editor', 'Editor')):
            (source / f'{target}.Target.cs').write_text(f'''using UnrealBuildTool;
public class {target}Target : TargetRules
{{
    public {target}Target(TargetInfo target) : base(target)
    {{
        Type = TargetType.{kind};
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("{self.name}");
    }}
}}
''', encoding='utf-8')
        (module / f'{self.name}.Build.cs').write_text(f'''using UnrealBuildTool;
public class {self.name} : ModuleRules
{{
    public {self.name}(ReadOnlyTargetRules target) : base(target)
    {{
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] {{ "Core", "CoreUObject", "Engine", "{PLUGIN}" }});
    }}
}}
''', encoding='utf-8')
        (module / f'{self.name}.cpp').write_text(f'''#include "LiberaEffectComponent.h"
#include "Modules/ModuleManager.h"

// A game that uses the plugin's component from its own code links the plugin's library.
class F{self.name}Module : public FDefaultGameModuleImpl
{{
    virtual void StartupModule() override {{ Component = ULiberaEffectComponent::StaticClass(); }}
    UClass* Component = nullptr;
}};
IMPLEMENT_PRIMARY_GAME_MODULE(F{self.name}Module, {self.name}, "{self.name}");
''', encoding='utf-8')

    @contextlib.contextmanager
    def packaging(self):
        """The engine, and its automation tool: of that one runs at a time, and the one of a plugin build fails while another runs."""
        self.locks.enter('unreal', f'package the game {self.name} (10 min)', also=engine_lock.UNREAL_BUILD)
        try:
            yield
        finally:
            self.locks.exit('unreal')
            self.locks.exit(engine_lock.UNREAL_BUILD)

    def package(self, configurations: list[str]) -> None:
        project = self.project / f'{self.name}.uproject'
        tool = [self.engine.automation_tool, 'BuildCookRun', f'-project={project}', '-noP4', '-platform=Win64', '-utf8output', '-unattended']
        with self.locks.compiling(f'the packaged game {self.name}', unreal=True):
            for configuration in configurations:
                self.run([*tool, f'-clientconfig={configuration}', '-build', '-skipcook', '-skipstage', '-ubtargs=-WaitMutex -MaxParallelActions=8'], f'build-{configuration}', 40, f'The game does not build as {configuration}')
        editor = self.engine.root / 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
        with self.packaging():
            script = f"{(paths.REPOSITORY / 'Tools/unreal-packaged-level.py').as_posix()} {(self.project / 'level.json').as_posix()}"
            self.run([editor, project, '-run=pythonscript', f'-script={script}', '-unattended', '-nopause', '-nosplash', '-nullrhi', '-stdout'], 'level', 20, 'The level was not made')
            if not (self.project / f"Content/{LEVEL.removeprefix('/Game/')}.umap").is_file():
                raise PackagingFailed(f'The level was not made. Log: {self.logs}/{self.name}-level.log')
            for index, configuration in enumerate(configurations):
                archive = self.options.work / f'{self.name}-{configuration}'
                files.remove_tree(archive)
                self.run([*tool, f'-clientconfig={configuration}', '-skipbuild', '-skipcook' if index else '-cook', '-stage', '-pak', '-archive', f'-archivedirectory={archive}', f'-map={LEVEL}'],
                         f'package-{configuration}', 60, f'The game cannot be packaged as {configuration}')
                lists = ''.join(file.read_text(encoding='utf-8', errors='replace') for file in (self.project / 'Saved').rglob('Manifest_*Files*.txt'))
                (archive / 'files.txt').write_text(lists, encoding='utf-8')

    def play(self, configuration: str) -> tuple[list[float], list[str]]:
        """Starts the game; how much each cell moves, and what is wrong."""
        archive = self.options.work / f'{self.name}-{configuration}'
        game = archive / 'Windows' / f'{self.name}.exe'
        if not game.is_file():
            raise PackagingFailed(f'There is no game of its own: {game}')
        # Shipping writes beside the user's settings, the others into the package.
        places = [archive / 'Windows' / self.name / 'Saved', Path(os.environ['LOCALAPPDATA']) / self.name]
        for place in places:
            files.remove_tree(place)

        def pictures() -> list[Path]:
            return sorted(file for place in places if place.is_dir() for file in place.rglob('MovieFrame*.*'))
        log = self.logs / f'{self.name}-play-{configuration}.log'
        wrong = missing_files((archive / 'files.txt').read_text(encoding='utf-8'))
        with self.locks.held('unreal', f'start the packaged game {self.name}, {configuration} (3 min)'), open(log, 'wb') as output:
            process = engine_run.start([str(game), '-RenderOffscreen', '-windowed', f'-ResX={WIDTH}', f'-ResY={HEIGHT}', '-ForceRes', '-unattended', '-nosound', '-benchmark',
                                        f'-fps={FPS}', f'-seconds={SECONDS}', '-dumpmovie', '-stdout', '-log'], stdout=output, stderr=subprocess.STDOUT)
            ended = engine_run.wait(process, 180, lambda: ENOUGH if len(pictures()) > FPS * SECONDS + FPS else '')
        if not ended.passed and (ended.why != ENOUGH or configuration != 'Shipping'):
            wrong.append(f'{configuration}: the game ended badly: {ended.text()}')
        said = log.read_text(encoding='utf-8', errors='replace').splitlines()
        wrong += [f'{configuration}: {line.strip()}' for line in dict.fromkeys(said) if 'Error: ' in line and 'libera' in line.lower()][:20]
        wrong += [f'{configuration}: a crash report: {file}' for place in places if place.is_dir() for file in place.rglob('CrashContext.runtime-xml')]
        taken = pictures()[:FPS * SECONDS]
        print(f'{configuration}: {len(taken)} pictures')
        if len(taken) < FPS:
            return [0.0] * len(EFFECTS), [*wrong, f'{configuration}: only {len(taken)} pictures. Log: {log}']
        with Image.open(taken[len(taken) // 2]) as middle:
            middle.convert('RGB').save(self.options.work / f'{self.name}-{configuration}.png')
        moved = movement(taken[::3])
        return moved, wrong

    def __call__(self) -> int:
        configurations = ['Shipping'] if self.options.code else ['Development', 'Shipping']
        if not self.options.keep_packages:
            self.make_project()
            self.package(configurations)
        moved, wrong = {}, []
        for configuration in configurations:
            moved[configuration], found = self.play(configuration)
            wrong += found
        for index, (sample, kind, *_) in enumerate(EFFECTS):
            print(f'{sample:22} {kind:28} ' + '  '.join(f'{name} {parts[index]:6.1%}' for name, parts in moved.items()))
        wrong += compare(moved)
        for line in dict.fromkeys(wrong):
            print(f'FAIL: {line}')
        if not wrong:
            print(f'PASS: the packaged game {self.name} ({", ".join(configurations)}). Look at its pictures in {self.options.work}')
        return int(bool(wrong))


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine-root', type=files.full_path, default=Path('C:/Program Files/Epic Games/UE_5.9'))
    for name in ('plugin', 'converter', 'work'):
        parser.add_argument(f'--{name}', type=files.full_path, required=True)
    parser.add_argument('--code', action='store_true')
    parser.add_argument('--keep-packages', action='store_true')
    options = parser.parse_args()
    try:
        with processes.children_end_with_me():
            return Check(options)()
    except PackagingFailed as error:
        print(f'FAIL: {error}')
        return 1


if __name__ == '__main__':
    sys.exit(main())

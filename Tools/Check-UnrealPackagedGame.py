#!/usr/bin/env python3
"""Packages a small Unreal game with the prebuilt plugin, as Development and as Shipping, starts both and looks at their pictures.

The suite unreal-ship only compiles the plugin for a game. What a finished game lacks shows here: a shader that was not cooked, a file that
stays outside the package, code that only the editor or only a build with a log has. The level holds one effect of each kind in a cell of
its own; in every game each cell has to move, and the two games have to show about the same. One more effect may not be seen: the project's
profile leaves it out (#537). Another one is drawn with a material of the project that nothing but the effect names.

  python Tools/Check-UnrealPackagedGame.py --plugin <prebuilt plugin> --converter <LiberaFxConverter> --work <short folder> [--code]

--plugin: LiberaRuntimeForUnreal of Tools/Build-UnrealBinaryPlugin.py for that Unreal, as a release has it.
--code: a project with a C++ module, Shipping only; without it a project with Blueprints only (#522).
--development: with --code, a Development game too.
--keep-packages: start the games that are in --work already.
--work: the same folder each time. The Development game listens for Unreal's trace tools (TCP 1985, every address), and the engine has no switch
for that, so Windows asks once for each new path whether it may use the network. It needs none: refuse. A Shipping game opens no port.
It takes the engine locks itself. Look at <work>/<project>-<configuration>.png too: nothing here knows whether an effect looks right."""
import argparse
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

from PIL import Image, ImageChops

from liberatools import engine_run, files, paths, processes
from liberatools.packaging import PLUGIN, PackagingFailed
from liberatools.unreal_game import PackagedGame


CODE = '''#include "LiberaEditorConnectionComponent.h"
#include "LiberaEffectComponent.h"
#include "LiberaLiveGameEndpointComponent.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"

// A game that uses the plugin's component from its own code links the plugin's library. It writes down what the components for the
// development of effects say (one in the level, one in a Blueprint), and what a function of the debugger answers when it is called by its
// name, as a Blueprint does: a Shipping game has no log.
class FNAMEModule : public FDefaultGameModuleImpl
{
    virtual void StartupModule() override
    {
        Component = ULiberaEffectComponent::StaticClass();
        FWorldDelegates::OnWorldTickStart.AddLambda([this](UWorld* World, ELevelTick, float)
        {
            if (bTold || !World || !World->IsGameWorld() || !World->HasBegunPlay()) return;
            bTold = true;
            FString Preview = TEXT("no component"), LiveGame = TEXT("no component"), Debugger = TEXT("no effect");
            for (TObjectIterator<ULiberaEditorConnectionComponent> Each; Each; ++Each)
                if (Each->GetWorld() == World) Preview = Each->Status;
            for (TObjectIterator<ULiberaLiveGameEndpointComponent> Each; Each; ++Each)
                if (Each->GetWorld() == World) LiveGame = Each->LastError;
            for (TObjectIterator<ULiberaEffectComponent> Each; Each; ++Each)
            {
                auto* Function = Each->FindFunction(TEXT("AttachPackageDebugger"));
                if (Each->GetWorld() != World || !Each->Package || !Function) continue;
                TArray<uint8> Values;
                Values.SetNumZeroed(Function->ParmsSize);
                Each->ProcessEvent(Function, Values.GetData());
                Debugger = StaticEnum<ELiberaRuntimeResult>()->GetNameStringByValue(Values[Function->ReturnValueOffset]);
                break;
            }
            FFileHelper::SaveStringToFile(FString::Join(TArray<FString>{Preview, LiveGame, Debugger}, LINE_TERMINATOR),
                *(FPaths::ProjectSavedDir() / TEXT("preview.txt")));
        });
    }
    UClass* Component = nullptr;
    bool bTold = false;
};
IMPLEMENT_PRIMARY_GAME_MODULE(FNAMEModule, NAME, "NAME");
'''


class Effect(NamedTuple):
    sample: str
    shows: str
    away: float = 0.0       # cm behind the others; a small effect stands before them
    bars: bool = False      # something for a distortion to bend
    sorted: bool = False    # its GPU sprites are sorted by View Depth, so the game needs the shaders of the sort (#574)
    named: bool = False     # its material is the project's own (NAMED): only the package has the name, so the import must keep the asset
    limited: bool = False   # one more than the project's profile allows, and the farthest: a game that has the profile does not draw it

    @property
    def file(self) -> str:
        return self.sample + ('Named' if self.named else '')


# Above a limited one stands an effect that stays in its cell, and beside it a small one: what comes over counts as the limited one's.
EFFECTS = (Effect('CpuFountain', 'CPU particles'), Effect('GpuCurlTurbulence', 'GPU particles, sorted', sorted=True), Effect('ProceduralEnergyBall', 'Procedural Material'),
           Effect('DistortionShockwave', 'post process (distortion)', bars=True),
           Effect('FluidFire', '2D fluid', away=-1000), Effect('FieldFluidCarry', '3D fluid', away=-600), Effect('CpuFountain', "the project's limits", away=600, limited=True),
           Effect('CpuFountain', "the project's own material", away=400, named=True))
PREVIEW = b'unrealPackagePreview'               # what the live preview says to the editor
# What the components for the live preview and the live game say when the level starts, and what a function of the debugger answers without
# a debugger. In a development game the first one waits for the editor, in words that change.
SAID = {'Shipping': ('This build has no live preview.', 'This build has no live game.', 'UnsupportedBinary'),
        'Development': (None, 'Supply an existing absolute private isolated session root, never a project directory.', 'InvalidHandle')}
NAMED = '/Game/LiberaNamed/M_Named'
COLUMNS = 4
WIDTH, HEIGHT = 1280, 720
DISTANCE, FIELD_OF_VIEW = 1500.0, 60.0          # cm and degrees
FPS, SECONDS = 30, 6
ENOUGH = 'it goes on after its last picture'       # a Shipping game does not read -seconds, so it is ended
# A cell moves when at least this part of its pixels changed by at least CHANGE of 255 at some time.
MOVING, CHANGE = 0.004, 16
ALIKE = 4.0                                      # so many times more may one game move than the other: the particles are random
LEVEL = '/Game/LiberaPackaged/L_Packaged'
# What the package must have: the project's own profile, which the plugin reads from the disk (docs/site/scalability.md), and the asset that an effect names.
NEEDED = ('Config/LiberaFx.lfxprofile', f"Content/{NAMED.removeprefix('/Game/')}.uasset")


def sort_sprites(project: Path) -> None:
    """Gives every GPU sprite renderer of the project the sort mode View Depth."""
    described = json.loads(project.read_text(encoding='utf-8-sig'))
    found = 0
    for graph in described['graphs'].values():
        for index, line in enumerate(graph['code']):
            if match := re.search(r'\bparticle\.spriteRenderer\((.*)\)$', line):
                others = re.sub(r"(, )?\bsortMode: '[^']*'", '', match[1]).removeprefix(', ')
                graph['code'][index] = f"{line[:match.start(1)]}{others}{', ' if others else ''}sortMode: 'ViewDepth')"
                found += 1
    if not found:
        raise PackagingFailed(f'{project.name} has no GPU sprites to sort')
    project.write_text(json.dumps(described, ensure_ascii=False), encoding='utf-8')


def name_material(project: Path) -> None:
    """Gives the sprites of CpuFountain the Engine Material NAMED in place of their Procedural Material."""
    described = json.loads(project.read_text(encoding='utf-8-sig'))
    graphs = described['graphs']
    main = graphs['main']
    name = NAMED.rsplit('/', 1)[1]
    schema = json.dumps({'version': 1, 'materials': [{'slot': 0, 'path': f'{NAMED}.{name}', 'name': name}], 'parameters': []})
    del graphs['Glow material'], graphs['Glow texture']
    main['code'] = ['`Glow material` = engineMaterial(materialSchema: @)' if line.startswith('`Glow material` =') else line
                    for line in main['code'] if not line.startswith('`Glow texture` =')]
    main.setdefault('data', {})['Glow material'] = {'values': {'materialSchema': {'type': 'string', 'value': schema}}}
    project.write_text(json.dumps(described, ensure_ascii=False), encoding='utf-8')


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


def live_preview_in(configuration: str, program: bytes) -> list[str]:
    """Only a development game can talk with the LIBERA FX editor (#574). The level has the component for it in both."""
    there = PREVIEW in program
    if configuration == 'Shipping':
        return ['Shipping: the game contains the live preview'] if there else []
    return [] if there else [f'{configuration}: the game has no live preview, or this check does not find it']


def wrong_answers(configuration: str, said: list[list[str]]) -> list[str]:
    """said: the lines of each preview.txt that the game wrote."""
    if len(said) != 1 or len(said[0]) != 3:
        return [f'{configuration}: the game must write three answers once, but there is: {said}']
    of = ('live preview', 'live game', 'debugger')
    wrong = [f"{configuration}: the {name} must say '{right}', and not '{answer}'" for name, right, answer in zip(of, SAID[configuration], said[0]) if right and answer != right]
    if configuration != 'Shipping' and said[0][0] in ('no component', SAID['Shipping'][0]):
        wrong.append(f"{configuration}: the live preview says '{said[0][0]}'")
    return wrong


class Check(PackagedGame):
    def __init__(self, options: argparse.Namespace):
        super().__init__(options, 'LiberaPackCode' if options.code else 'LiberaPack')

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
        for effect in EFFECTS:
            if effect.named:
                shutil.copy2(paths.REPOSITORY / f'Editor/Assets/Samples/{effect.sample}.lfxproj', projects / f'{effect.file}.lfxproj')
                name_material(projects / f'{effect.file}.lfxproj')
        self.run([self.options.converter, 'batch', projects, packages], 'convert', 10, 'Converting the samples failed')
        self.write_project(CODE.replace('NAME', self.name) if self.options.code else '')
        (self.project / 'Config/DefaultEngine.ini').write_text(f'''[/Script/EngineSettings.GameMapsSettings]
GameDefaultMap={LEVEL}.{LEVEL.rsplit('/', 1)[1]}
EditorStartupMap={LEVEL}.{LEVEL.rsplit('/', 1)[1]}
[/Script/Engine.RendererSettings]
r.DefaultFeature.AutoExposure=False
''', encoding='utf-8')
        allowed = sum(not effect.limited for effect in EFFECTS)
        (self.project / 'Config/LiberaFx.lfxprofile').write_text(f'[profile]\nname = Packaged\n[limits]\nbudgetEffects = {allowed}\n', encoding='utf-8')
        plan = {'folder': LEVEL.rsplit('/', 1)[0], 'level': LEVEL, 'distance': DISTANCE, 'fieldOfView': FIELD_OF_VIEW, 'material': NAMED, 'effects': [
            {'name': f'FX_{effect.file}', 'package': (packages / f'{effect.file}.unreal.lfxp').as_posix(), 'x': effect.away, 'y': y, 'z': z, 'bars': effect.bars}
            for effect, (y, z, _) in zip(EFFECTS, cells())]}
        engine_run.write_json(self.project / 'level.json', plan)

    def package(self, configurations: list[str]) -> None:
        self.build(configurations)
        with self.packaging():
            self.in_editor(paths.REPOSITORY / 'Tools/unreal-packaged-level.py', self.project / 'level.json', f"{LEVEL.removeprefix('/Game/')}.umap", 'The level was not made')
            for index, configuration in enumerate(configurations):
                self.cook_and_stage(configuration, LEVEL, cook=index == 0)
                lists = ''.join(file.read_text(encoding='utf-8', errors='replace') for file in (self.project / 'Saved').rglob('Manifest_*Files*.txt'))
                (self.archive(configuration) / 'files.txt').write_text(lists, encoding='utf-8')

    def play(self, configuration: str) -> tuple[list[float], list[str]]:
        """Starts the game; how much each cell moves, and what is wrong."""
        archive = self.archive(configuration)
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
        programs = sorted((archive / 'Windows' / self.name / 'Binaries/Win64').glob('*.exe'))
        wrong = live_preview_in(configuration, b''.join(program.read_bytes() for program in programs))
        wrong += missing_files((archive / 'files.txt').read_text(encoding='utf-8'))
        with self.locks.held('unreal', f'start the packaged game {self.name}, {configuration} (3 min)'), open(log, 'wb') as output:
            process = engine_run.start([str(game), '-RenderOffscreen', '-windowed', f'-ResX={WIDTH}', f'-ResY={HEIGHT}', '-ForceRes', '-unattended', '-nosound', '-benchmark',
                                        f'-fps={FPS}', f'-seconds={SECONDS}', '-dumpmovie', '-stdout', '-log'], stdout=output, stderr=subprocess.STDOUT)
            ended = engine_run.wait(process, 180, lambda: ENOUGH if len(pictures()) > FPS * SECONDS + FPS else '')
        if not ended.passed and (ended.why != ENOUGH or configuration != 'Shipping'):
            wrong.append(f'{configuration}: the game ended badly: {ended.text()}')
        said = log.read_text(encoding='utf-8', errors='replace').splitlines()
        wrong += [f'{configuration}: {line.strip()}' for line in dict.fromkeys(said) if 'Error: ' in line and 'libera' in line.lower()][:20]
        wrong += [f'{configuration}: a crash report: {file}' for place in places if place.is_dir() for file in place.rglob('CrashContext.runtime-xml')]
        if self.options.code:
            said = [file.read_text(encoding='utf-8-sig').splitlines() for place in places if place.is_dir() for file in place.rglob('preview.txt')]
            print(f'{configuration}: the live preview, the live game and the debugger say: {said}')
            wrong += wrong_answers(configuration, said)
        taken = pictures()[:FPS * SECONDS]
        print(f'{configuration}: {len(taken)} pictures')
        if len(taken) < FPS:
            return [0.0] * len(EFFECTS), [*wrong, f'{configuration}: only {len(taken)} pictures. Log: {log}']
        with Image.open(taken[len(taken) // 2]) as middle:
            middle.convert('RGB').save(self.options.work / f'{self.name}-{configuration}.png')
        moved = movement(taken[::3])
        return moved, wrong

    def __call__(self) -> int:
        configurations = ['Shipping'] if self.options.code and not self.options.development else ['Development', 'Shipping']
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
    parser.add_argument('--development', action='store_true')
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

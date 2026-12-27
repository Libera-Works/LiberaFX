#!/usr/bin/env python3
"""Packages a very small Unreal game and asks it for its render target slots (#589, docs/design/slot-list-binary.md).

The game names an imported project.lfxsettings in its settings and nowhere else. The asset has to be in the package, and in memory before the
first level is loaded, so that no effect waits for it.

  python Tools/Check-UnrealPackagedSlots.py --work <short folder> [--without-asset] [--keep-packages]

--work: the same folder each time; the plugin of this checkout is built there, incrementally (4 GB).
--without-asset: keeps the asset out of the package. The check has to fail then.
--keep-packages: start the game that is in --work already.
The game is a Shipping one: only that opens no port, so Windows asks nothing about the network. It writes no log, so its module writes the answer
into a file. It has no window and does not use the GPU, and it is ended after a time limit. The script takes the engine locks itself."""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

from liberatools import engine_run, files, paths, processes, unreal_ship_build
from liberatools.packaging import PLUGIN, PackagingFailed
from liberatools.unreal_game import PackagedGame, write_changed

NAME, SLOT = 'LiberaSlots', 'PackagedSlot'
FOLDER, ASSET, LEVEL = '/Game/LiberaSlots', 'ProjectSettings', '/Engine/Maps/Entry'
SETTINGS = f'{{"version":1,"renderTargetSlots":[{{"name":"{SLOT}","channels":[{{"label":"x"}},{{}},{{}},{{}}],"blend":"Add","clear":[0,0,0,0]}}]}}'
SECONDS = 120
CODE = '''#include "LiberaRenderTargets.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

// Says once, in the first frame, which slots the game has and when their asset was loaded.
class FNAMEModule : public FDefaultGameModuleImpl
{
    virtual void StartupModule() override
    {
        if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSlotsAnswer="), Answer)) return; // the editor, which cooks
        FCoreUObjectDelegates::PreLoadMap.AddLambda([this](const FString&) { bLevel = true; });
        FCoreDelegates::OnSyncLoadPackage.AddLambda([this](const FString& name)
        {
            if (name.StartsWith(TEXT("FOLDER/"))) Text += bLevel ? TEXT("loaded late\\n") : TEXT("loaded before the first level\\n");
        });
        FCoreDelegates::OnEndFrame.AddLambda([this]
        {
            if (bSaid || !bLevel) return;
            bSaid = true;
            for (const auto& slot : GetLiberaRenderTargetSlots()) Text += TEXT("slot ") + slot.Name.ToString() + TEXT("\\n");
            FFileHelper::SaveStringToFile(Text + TEXT("end\\n"), *Answer);
            FPlatformMisc::RequestExit(false);
        });
    }
    FString Answer, Text;
    bool bLevel = false, bSaid = false;
};
IMPLEMENT_PRIMARY_GAME_MODULE(FNAMEModule, NAME, "NAME");
'''.replace('NAME', NAME).replace('FOLDER', FOLDER)


def wrong_with(answer: str) -> list[str]:
    """What is wrong with what the game wrote; nothing: the slots are found."""
    lines = answer.splitlines()
    if not lines or lines[-1] != 'end':
        return ['the game gave no answer']
    slots = [line.removeprefix('slot ') for line in lines if line.startswith('slot ')]
    wrong = [] if slots == [SLOT] else [f'slots not found: the game has {slots or "none"}, not {SLOT}']
    if lines.count('loaded before the first level') != 1 or 'loaded late' in lines:
        wrong.append('the asset was not loaded once before the first level: ' + (', '.join(line for line in lines if line.startswith('loaded')) or 'never'))
    return wrong


class SlotCheck(PackagedGame):
    def __init__(self, options: argparse.Namespace):
        super().__init__(options, NAME)

    def make(self) -> None:
        staging = self.options.work / 's'
        files.remove_tree(staging)
        try:
            unreal_ship_build.stage(self.engine, staging, self.logs / 'stage.log')
            plugin = self.project / 'Plugins' / PLUGIN
            plugin.mkdir(parents=True, exist_ok=True)
            print(f"{unreal_ship_build.bring_up_to_date(staging / f'UE{self.engine.version}' / PLUGIN, plugin)} file(s) of the plugin changed")
        finally:
            files.remove_tree(staging, ignore_errors=True)
        self.write_project(CODE)
        config = self.project / 'Config'
        write_changed(config / 'DefaultEngine.ini', f'''[/Script/EngineSettings.GameMapsSettings]
GameDefaultMap={LEVEL}.Entry
EditorStartupMap={LEVEL}.Entry
''')
        named = config / 'DefaultGame.ini'
        named.unlink(missing_ok=True)   # a setting that names an asset before it is imported is an error in the editor
        settings = self.project / 'project.lfxsettings'
        write_changed(settings, SETTINGS)
        engine_run.write_json(self.project / 'import.json', {'file': settings.as_posix(), 'folder': FOLDER, 'name': ASSET})
        self.build(['Shipping'])
        content = self.project / 'Content'
        if content.is_dir():
            shutil.rmtree(content)
        with self.packaging():
            self.in_editor(paths.REPOSITORY / 'Tools/unreal-packaged-slots.py', self.project / 'import.json', f"{FOLDER.removeprefix('/Game/')}/{ASSET}.uasset", 'project.lfxsettings was not imported')
            never = f'[/Script/UnrealEd.ProjectPackagingSettings]\n+DirectoriesToNeverCook=(Path="{FOLDER}")\n' if self.options.without_asset else ''
            write_changed(named, f'[/Script/LiberaRuntimeForUnreal.LiberaRenderTargetSettings]\nProjectAsset={FOLDER}/{ASSET}.{ASSET}\n{never}')
            self.cook_and_stage('Shipping', LEVEL)

    def play(self) -> list[str]:
        game = self.archive('Shipping') / 'Windows' / NAME / f'Binaries/Win64/{NAME}-Win64-Shipping.exe'
        if not game.is_file():
            raise PackagingFailed(f'There is no game: {game}')
        answer = self.logs / 'answer.txt'
        answer.unlink(missing_ok=True)
        with self.locks.held('unreal', f'start the packaged game {NAME} without a window (2 min)'), open(self.logs / 'play.log', 'wb') as output:
            process = engine_run.start([str(game), f'-LiberaSlotsAnswer={answer.as_posix()}', '-nullrhi', '-RenderOffscreen', '-unattended', '-nosound', '-nosplash'],
                                       stdout=output, stderr=subprocess.STDOUT, env=engine_run.environment({'LIBERAFX_PREVIEW_LOOPBACK_ONLY': '1'}))
            ended = engine_run.wait(process, SECONDS)
        text = answer.read_text(encoding='utf-8-sig') if answer.is_file() else ''
        print(text or '(no answer)')
        return ([] if ended.passed else [f'the game ended badly: {ended.text()}']) + wrong_with(text)

    def __call__(self) -> int:
        if not self.options.keep_packages:
            self.make()
        wrong = self.play()
        print('\n'.join(f'FAIL: {line}' for line in wrong) or 'PASS: the packaged game has the slots of its project before the first level')
        return int(bool(wrong))


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine-root', type=files.full_path, default=Path('C:/Program Files/Epic Games/UE_5.9'))
    parser.add_argument('--work', type=files.full_path, required=True)
    parser.add_argument('--without-asset', action='store_true')
    parser.add_argument('--keep-packages', action='store_true')
    try:
        with processes.children_end_with_me():
            return SlotCheck(parser.parse_args())()
    except PackagingFailed as error:
        print(f'FAIL: {error}')
        return 1


if __name__ == '__main__':
    sys.exit(main())

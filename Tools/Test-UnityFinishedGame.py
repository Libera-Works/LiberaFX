"""Builds a small Unity game as one ships it, starts it, and checks that every effect in it is seen.

  python Tools/Test-UnityFinishedGame.py --unity-exe <Unity.exe> --converter <LiberaFxConverter.exe> --output G:/ug
      (--plugin <works.libera.liberafx of a release> | --library <liberafx_native.dll>) [--games shaders,shaders-hdrp,builtin-mono,builtin-il2cpp,urp-il2cpp,urpalone-il2cpp]

A new project gets the plugin as a user installs it, a scene with one effect for each kind of renderer (Tools/FinishedGame/shots.json)
and a player without Development Build: Mono, or IL2CPP with Managed Stripping Level High. Each game runs with every graphics API that
the build has and must end with 0. Its pictures are compared with the scene in the editor's Play mode. Pictures and logs: <output>/pictures, <output>/logs;
<output>/pictures/<pipeline>.png shows all of them. For the release checklist, not for every landing: about 20 minutes for each
pipeline. shaders is no game: a project with URP and HDRP, in which every part of every shader of the plugin must compile.
shaders-hdrp plays the effects in that project with an HDRP asset. HDRP is not supported: nothing may be seen, not the colour of a missing shader
either, the effects must play on, and one sentence must say it, once at the import and once in Play mode.
Run it below Invoke-WithEngineLock.py --engine unity."""
import argparse
import json
import re
import sys
import time
from pathlib import Path

from liberatools import crash_dialogs, engine_run, files, finished_game, processes, unity_project
from liberatools.engine_run import RunError
from liberatools.packaging import PackagingFailed

# urpalone (#606): the game uses effects and nothing else of ours, no Renderer Feature and no Controller. Nothing in it names our URP assembly,
# so what registers itself there is in the game only when the linker is told to keep it.
HDRP = 'com.unity.render-pipelines.high-definition'
GAMES = ('shaders', 'shaders-hdrp', 'builtin-mono', 'builtin-il2cpp', 'urp-mono', 'urp-il2cpp', 'urpalone-mono', 'urpalone-il2cpp')
NOT_SUPPORTED = 'LiberaFx: the High Definition Render Pipeline (HDRP) is not supported, so effects are not drawn.'
NOTHING = 50   # so few pixels may differ from the empty scene where nothing is drawn
MISSING = re.compile(r'.*(DllNotFound|EntryPointNotFound|MissingMethod|TypeLoadException|not supported on this GPU|Shader .*(not found|missing)|script.*is missing).*', re.IGNORECASE)

SHADERS = '^Warning: Shader warning in'   # the editor says these when it compiles a shader
KNOWN = SHADERS
# Unity of its own graphs, and of the jobs with which it reads its packages for the search, in a project that has URP and HDRP.
PIPELINES = (r'^Warning: (?:(?:Shader Graph|Warning in Graph) at Packages/com\.unity\.(?:render-pipelines\.|shadergraph/)'
             r'|\[Worker\d+\] (?:Internal: There are remaining Allocations on the JobTempAlloc|To Debug, run app with -diag-job-temp-memory-leak-validation))')
SCENE = 'Editor/FinishedGameScene.cs'   # it needs the editor part of the plugin
BUILTIN = 'Decal Renderers need the Universal Render Pipeline'


class Project:
    def __init__(self, options, pipeline: str):
        self.options, self.pipeline, self.alone = options, pipeline, pipeline == 'urpalone'
        self.folder, self.logs = options.output / pipeline, options.output / 'logs'
        self.pictures = options.output / 'pictures'

    def make(self) -> None:
        engine_run.new_folder(self.folder)
        editor = unity_project.editor_version(self.options.unity_exe)
        there = unity_project.editor_data(editor) / 'Resources/PackageManager/BuiltInPackages'
        packages = {folder.name: '1.0.0' for folder in there.glob('com.unity.modules.*') if folder.is_dir() and folder.name not in ('com.unity.modules.nvidia', 'com.unity.modules.amd')}
        if self.pipeline != 'builtin':
            for name in (unity_project.URP, *((HDRP,) if self.pipeline == 'shaders' else ())):
                packages[name] = unity_project.read_json(there / name / 'package.json')['version']
        for name in ('Assets/Effects', 'Assets/Editor', 'Packages', 'ProjectSettings'):
            (self.folder / name).mkdir(parents=True)
        unity_project.write_json(self.folder / 'Packages/manifest.json', {'dependencies': packages})
        (self.folder / 'ProjectSettings/ProjectVersion.txt').write_text(f'm_EditorVersion: {editor}\n', encoding='utf-8')
        finished_game.install_plugin('Unity', self.options, self.folder / 'Packages/works.libera.liberafx')
        self.sources()

    def sources(self) -> None:
        """The game and the effects of this checkout, also into a project that stays."""
        finished_game.convert_effects(self.options.converter, 'Unity', self.options.output, self.folder / 'Assets/Effects')
        assets, own = self.folder / 'Assets', finished_game.FOLDER
        for source, target in ((own / 'Unity/FinishedGame.cs', 'FinishedGame.cs'), (own / 'Unity/Editor/FinishedGameBuild.cs', 'Editor/FinishedGameBuild.cs'),
                               (own / 'Unity/Editor/FinishedGameScene.cs', SCENE),
                               (own / finished_game.PROFILE, finished_game.PROFILE)):
            (assets / target).write_bytes(source.read_bytes())
        if self.pipeline != 'builtin':
            (assets / 'csc.rsp').write_text('-define:LIBERA_GAME_URP\n', encoding='utf-8')
        unity_project.write_json(assets / 'Shots.json', {'shots': self.shots()})

    def shots(self) -> list[dict]:
        if self.pipeline != 'shaders':
            return finished_game.shots(self.alone)
        return [{**shot, 'screen': False, 'modules': []} for shot in finished_game.shots() if not shot.get('profile')]

    def editor(self, method: str, log: str, minutes: float, more: tuple = (), **settings: str) -> None:
        file = self.logs / f'{log}.log'
        files.remove_file(file) if file.exists() else None
        command = [str(self.options.unity_exe), '-batchmode', '-projectPath', str(self.folder), '-executeMethod', f'FinishedGameBuild.{method}', '-logFile', str(file), *more]
        started = time.monotonic()
        ended = finished_game.run(command, self.logs / f'{log}.console.log', minutes, {**unity_project.shader_compiler_time(), 'LIBERAFX_GAME_PIPELINE': self.pipeline,
                                                                                         **{f'LIBERAFX_GAME_{name}': value for name, value in settings.items()}})
        text = files.read_text(file) if file.exists() else ''
        for line in dict.fromkeys(line for line in text.splitlines() if line.startswith('FINISHED-GAME')):
            print(f'  {line}')
        print(f'  {log}: {ended.text()}, {time.monotonic() - started:.0f} s')
        if not ended.passed:
            telling = [line for line in text.splitlines() if re.search(r'error CS|\berror\b.*:|Exception|Error building|failed', line, re.IGNORECASE)][:12]
            raise RunError(f'Unity: {log}: {ended.why or ended.text()}; {file}\n' + '\n'.join(telling))

    def reference(self) -> bool:
        self.editor('MakeScene', f'{self.pipeline}-scene', 60, ('-quit',))
        folder = engine_run.new_folder(self.pictures / f'{self.pipeline}-editor')
        self.editor('PlayInEditor', f'{self.pipeline}-editor', 60, ('-pictures', str(folder)))
        return finished_game.report(folder.name, *self.look(folder))

    def draws_nothing(self) -> bool:
        """With HDRP."""
        self.editor('MakeScene', 'shaders-scene', 60, ('-quit',))
        folder = engine_run.new_folder(self.pictures / 'shaders-hdrp')
        self.editor('PlayInEditor', 'shaders-hdrp', 60, ('-pictures', str(folder)))
        results = json.loads((folder / 'results.json').read_text('utf-8'))
        faults, lines = [], []
        if results['pipeline'] != 'HDRP':
            faults.append(f"it played with {results['pipeline']}, not with HDRP")
        for item in results['pictures']:
            seen, pink = finished_game.compared(folder, item)
            lines.append(f"{item['file']}: {seen} pixels; the effect has played {item['played']:.2f} s")
            if not finished_game.could_show(folder, item):
                faults.append(f"{item['empty']}: the scene is black or white, so an effect would not be seen either")
            if seen > NOTHING or pink:
                faults.append(f"{item['file']}: {seen} pixels are seen, {pink} of them have the colour of a missing shader")
            if item['play'] != 'Ok' or item['played'] <= 0:
                faults.append(f"{item['file']}: the effect does not play: {item['play']}, {item['played']} s")
        log = files.read_text(self.logs / 'shaders-scene.log')
        for where, said in (('the import', [line for line in log.splitlines() if NOT_SUPPORTED in line]), ('Play mode', [text for text in results['said'] if NOT_SUPPORTED in text])):
            if len(said) != 1:
                faults.append(f'{where} says {len(said)} times that HDRP is not supported, not once')
        faults += [f'the log: {text}' for text in dict.fromkeys(results['said']) if NOT_SUPPORTED not in text and not re.search(f'{KNOWN}|{PIPELINES}', text)]
        return finished_game.report(folder.name, faults, lines)

    def runtime_alone(self) -> None:
        """Takes the editor, development and test parts out of the project's copy of the plugin (docs/design/foundation-2.md 2.6). The effects stay as Unity assets."""
        self.editor('StoreEffects', f'{self.pipeline}-store', 60, ('-quit',))
        gone = finished_game.take_out('Unity', self.folder / 'Packages/works.libera.liberafx')
        for file in [self.folder / 'Assets' / SCENE, *(self.folder / 'Assets/Effects').glob('*.lfxp')]:
            for one in (file, file.with_name(file.name + '.meta')):
                if one.exists():
                    files.remove_file(one)
        print(f'  the plugin without {gone} files of its editor, development and test parts')

    def look(self, folder: Path, reference: Path | None = None) -> tuple[list[str], list[str]]:
        if self.pipeline != 'builtin':
            return finished_game.look(folder, reference, known=KNOWN)
        return finished_game.look(folder, reference, unseen=tuple(shot['name'] for shot in finished_game.shots() if shot.get('urp')), known=f'{KNOWN}|{BUILTIN}')

    def game(self, backend: str) -> bool:
        name = f'{self.pipeline}-{backend}'
        program = engine_run.new_folder(self.options.output / 'games' / name) / 'Game.exe'
        self.editor('Build', f'{name}-build', 180, BACKEND=backend, OUTPUT=str(program))
        return all([self.start(name, program, api) for api in ('', 'd3d11', 'd3d12')])

    def start(self, name: str, program: Path, api: str) -> bool:
        """api: '' is what the game takes by itself."""
        title = f'{name}-{api}' if api else name
        folder, log = engine_run.new_folder(self.pictures / title), self.logs / f'{title}.log'
        # Unity 6.3 keeps its Direct3D 12 pipelines in the folder for temporary files, one file for all games of one name, and can crash at quit
        # when an earlier game left it (docs/site/troubleshooting.md, unity-d3d12-quit). With a folder of its own each game starts the same way.
        temporary = str(engine_run.new_folder(self.options.output / 'temporary' / title))
        ended = finished_game.run([str(program), '-pictures', str(folder), '-logFile', str(log), '-screen-fullscreen', '0', *([f'-force-{api}'] if api else [])],
                                  self.logs / f'{title}.console.log', 10, {'TMP': temporary, 'TEMP': temporary}, window=True)
        text = files.read_text(log) if log.exists() else ''
        faults = [f'the log: {line.strip()}' for line in dict.fromkeys(match[0] for match in MISSING.finditer(text))]
        if not ended.passed or not (folder / 'results.json').is_file():
            return finished_game.report(title, [f'the game ended with {ended.why or ended.text()}; {log}', *faults], [])
        results = json.loads((folder / 'results.json').read_text('utf-8'))
        more, lines = self.look(folder, self.pictures / f'{self.pipeline}-editor')
        if results['development'] or results['backend'].lower() != name.split('-')[1]:
            more.insert(0, f"it is not the game that was asked for: {results['backend']}, development {results['development']}")
        return finished_game.report(f"{title}: {results['backend']}, {results['pipeline']}, {results['graphics']}", faults + more, lines)


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--unity-exe', type=files.full_path, required=True)
    finished_game.arguments(parser, 'Unity', processes.library_name('liberafx_native'))
    parser.add_argument('--games', default='shaders,shaders-hdrp,builtin-mono,builtin-il2cpp,urp-il2cpp,urpalone-il2cpp', help=f"of {', '.join(GAMES)}")
    parser.add_argument('--keep-project', action='store_true', help='go on with the project of an earlier run (the plugin in it stays as it is)')
    parser.add_argument('--runtime-only', action='store_true', help=finished_game.RUNTIME_ONLY)
    options = parser.parse_args()
    games = engine_run.split_names(options.games)
    if unknown := [name for name in games if name not in GAMES]:
        parser.error(f"unknown: {', '.join(unknown)}")
    crash_dialogs.disable_crash_dialogs()
    finished_game.start(options)
    (options.output / 'logs').mkdir(parents=True, exist_ok=True)
    good = True
    with processes.children_end_with_me():
        for pipeline in dict.fromkeys(name.split('-')[0] for name in games):
            project = Project(options, pipeline)
            try:
                project.sources() if options.keep_project and project.folder.is_dir() else project.make()
                if pipeline == 'shaders':
                    if 'shaders' in games:
                        project.editor('CompileShaders', pipeline, 60, ('-nographics',))
                    if 'shaders-hdrp' in games:
                        good &= project.draws_nothing()
                    continue
                good &= project.reference()
                if options.runtime_only:
                    project.runtime_alone()
                for name in games:
                    if name.split('-')[0] == pipeline:
                        good &= project.game(name.split('-')[1])
            except (RunError, PackagingFailed) as error:
                print(f'FAIL: {pipeline}: {error}')
                good = False
            shown = {folder.name: folder for folder in sorted(project.pictures.glob(f'{pipeline}-*')) if (folder / 'results.json').is_file()}
            if shown:
                finished_game.sheet(shown, project.pictures / f'{pipeline}.png')
    return 0 if good else 1


if __name__ == '__main__':
    sys.exit(main())

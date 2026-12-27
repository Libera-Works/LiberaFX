"""A small Unreal game of its own that is built, cooked, packaged and started: what Check-UnrealPackagedGame.py and Check-UnrealPackagedSlots.py share.

Build, editor and automation tool run under the engine locks. Whatever is started here is ended by its process id."""
import argparse
import contextlib
import subprocess
from pathlib import Path

from . import engine_lock, engine_run, files
from .packaging import PLUGIN, Engine, PackagingFailed


class PackagedGame:
    """In work: <name> (the project, with a C++ module when write_code() was called), <name>-<configuration> (the game), logs."""

    def __init__(self, options: argparse.Namespace, name: str):
        self.options, self.engine, self.name = options, Engine.at(options.engine_root), name
        self.project = options.work / name
        self.locks = engine_lock.EngineLocks()
        self.logs = files.full_path(options.work / 'logs')
        self.logs.mkdir(parents=True, exist_ok=True)

    @property
    def project_file(self) -> Path:
        return self.project / f'{self.name}.uproject'

    def archive(self, configuration: str) -> Path:
        return self.options.work / f'{self.name}-{configuration}'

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

    def write_project(self, code: str = '') -> None:
        """The project file. code: the source of its C++ module, which may use the plugin; without it a project with Blueprints only."""
        described = {'FileVersion': 3, 'EngineAssociation': self.engine.version, 'Plugins': [{'Name': PLUGIN, 'Enabled': True},
                     {'Name': 'PythonScriptPlugin', 'Enabled': True, 'TargetAllowList': ['Editor']}]}
        if code:
            described['Modules'] = [{'Name': self.name, 'Type': 'Runtime', 'LoadingPhase': 'Default'}]
            self._write_code(code)
        engine_run.write_json(self.project_file, described)

    def _write_code(self, code: str) -> None:
        source = self.project / 'Source'
        module = source / self.name
        module.mkdir(parents=True, exist_ok=True)
        for target, kind in ((self.name, 'Game'), (self.name + 'Editor', 'Editor')):
            write_changed(source / f'{target}.Target.cs', f'''using UnrealBuildTool;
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
''')
        write_changed(module / f'{self.name}.Build.cs', f'''using UnrealBuildTool;
public class {self.name} : ModuleRules
{{
    public {self.name}(ReadOnlyTargetRules target) : base(target)
    {{
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] {{ "Core", "CoreUObject", "Engine", "{PLUGIN}" }});
    }}
}}
''')
        write_changed(module / f'{self.name}.cpp', code)

    @contextlib.contextmanager
    def packaging(self):
        """The engine, and its automation tool: of that one runs at a time, and the one of a plugin build fails while another runs."""
        self.locks.enter('unreal', f'package the game {self.name} (10 min)', also=engine_lock.UNREAL_BUILD)
        try:
            yield
        finally:
            self.locks.exit('unreal')
            self.locks.exit(engine_lock.UNREAL_BUILD)

    def _tool(self, configuration: str) -> list:
        return [self.engine.automation_tool, 'BuildCookRun', f'-project={self.project_file}', '-noP4', '-platform=Win64', '-utf8output', '-unattended', f'-clientconfig={configuration}']

    def build(self, configurations: list[str]) -> None:
        with self.locks.compiling(f'the packaged game {self.name}', unreal=True):
            for configuration in configurations:
                self.run([*self._tool(configuration), '-build', '-skipcook', '-skipstage', '-ubtargs=-WaitMutex -MaxParallelActions=8'], f'build-{configuration}', 60, f'The game does not build as {configuration}')

    def in_editor(self, script: Path, plan: Path, makes: str, what: str) -> None:
        """Runs a Python script in the editor without a window. makes: a file of the content that is there afterwards."""
        editor = self.engine.root / 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
        self.run([editor, self.project_file, '-run=pythonscript', f'-script={script.as_posix()} {plan.as_posix()}', '-unattended', '-nopause', '-nosplash', '-nullrhi', '-stdout'], script.stem, 20, what)
        if not (self.project / 'Content' / makes).is_file():
            raise PackagingFailed(f'{what}. Log: {self.logs}/{self.name}-{script.stem}.log')

    def cook_and_stage(self, configuration: str, level: str, cook: bool = True) -> None:
        archive = self.archive(configuration)
        files.remove_tree(archive)
        self.run([*self._tool(configuration), '-skipbuild', '-cook' if cook else '-skipcook', '-stage', '-pak', '-archive', f'-archivedirectory={archive}', f'-map={level}'],
                 f'package-{configuration}', 60, f'The game cannot be packaged as {configuration}')


def write_changed(file: Path, text: str) -> None:
    """A file with the same content keeps its time, so the build tool does not compile it again."""
    file.parent.mkdir(parents=True, exist_ok=True)
    if not file.is_file() or file.read_text(encoding='utf-8') != text:
        file.write_text(text, encoding='utf-8')

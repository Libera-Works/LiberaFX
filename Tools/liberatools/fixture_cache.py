"""Keeps the compiler fixtures of the last few inputs, so a run whose inputs are the same as before copies them instead of making
them again (docs/design/local-ci.md, "Fixtures are kept").

A stale fixture must be impossible, so the key works by exclusion. Everything is an input: every tracked file, every local change,
every ignored file that is not a known build output, the tools, the variables, the command and the folders. Only what is listed
in NOT_READ is left out, and of that whatever a project file or READ_ANYWAY names is an input again. When something cannot be
found out there is no key, and the fixtures are made."""
import dataclasses
import hashlib
import json
import os
import platform
import posixpath
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from . import files, processes

KEPT = 12                      # 13 MB each
MANIFEST = 'manifest.json'
# How regen-fixtures.py starts the line about a step that failed and then passed. Such fixtures are not kept, and the local CI makes a note of it.
SECOND_ATTEMPT = 'PASSED ONLY AT THE SECOND ATTEMPT: '

# What no fixture is made from. Test-FixtureCache.py --prove makes the fixtures without these files and compares.
NOT_READ = ('Plugins/', 'Tools/', '.agents/', '.github/', 'docs/design/', 'Core/tests/', 'Core/benchmarks/')
# What is read there without being named in a project file. * stays inside one folder.
READ_ANYWAY = (
    'Plugins/Godot/liberafx.gdextension',                      # how the tests find the repository
    'Plugins/Godot/Tests/clock.lfxproj',
    'Plugins/Godot/shaders/params/*', 'Plugins/Unity/Runtime/LiberaParams/*',   # --material-parameter-fixtures compares them
    'Plugins/Unreal/LiberaRuntimeForUnreal/Shaders/Public/LiberaParams/*',
    'Tools/Packaging/Native/*', 'Tools/liberatools/*.py', '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py')
# The C# files with a string that starts with a folder of NOT_READ, and how many such lines each has. All were read: what a fixture
# writer opens is in READ_ANYWAY, the rest belongs to other tests or is only text. A new line means no key until somebody looked.
_NAMES_FOLDER = re.compile(r'^[^/]*(?:/(?!/)[^/]*)*?"(Plugins|Tools|docs|\.agents|\.github|Core/tests|Core/benchmarks)["/\\]')
PRODUCER = '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py'
_NAMES_CHECKOUT = re.compile(r'^[^#]*\b(repo|tests|REPOSITORY)\b')   # the same for what the producer hands to a program
REVIEWED = {
    PRODUCER: 11,
    'SDK/LiberaFx.Shaders.Backends/BuiltInBackends.cs': 3, 'Tests/ConstraintTests.cs': 1, 'Tests/EngineCoordinateTests.cs': 5, 'Tests/EngineRendererTests.cs': 8,
    'Tests/GodotEditorPreviewTests.cs': 1, 'Tests/NodePackHandlerSampleTests.cs': 1, 'Tests/NoiseDocumentationCapture.cs': 1, 'Tests/GodotPackagePreviewTests.cs': 2, 'Tests/GpuProgramExportTests.cs': 1,
    # Three tests of #562 play the projects of these folders. The producer runs none of them. --runs-on-fixtures reads only the samples;
    # --stage-trial-fixtures reads all, so when the producer runs it, its projects go into READ_ANYWAY.
    'Tests/KernelConversionTests.cs': 1, 'Tests/RunsOnTests.cs': 1, 'Tests/StageTrialTests.cs': 1,
    'Tests/MaterialParameterFixtures.cs': 1, 'Tests/NodeAvailabilityTests.cs': 1, 'Tests/NodeContentTests.cs': 1, 'Tests/RenderParticleCustomTests.cs': 2,
    'Tests/NodePackSampleTests.cs': 1, 'Tests/PackNodeFileTests.cs': 1, 'Tests/ProjectShaderTests.cs': 3, 'Tests/ShaderSdkTests.cs': 5, 'Tests/ThirdPartyNoticesTests.cs': 3,
    'Tests/EditorDocumentationCapture.cs': 1, 'Tests/ParticleParityTests.cs': 2,
    'Tests/CheckedInGpuProgramTests.cs': 1, 'Tests/ShippedSampleTests.cs': 4,
    # #365: where a plugin goes in an engine's project, and comes from in a checkout; only the window for it asks. Two tests read pages of the manual.
    'Editor/Services/EnginePlugins/EngineProject.cs': 1, 'Editor/Services/EnginePlugins/PluginFiles.cs': 4, 'Editor/Services/EnginePlugins/PluginInstall.cs': 2,
    'Tests/EnginePluginTests.cs': 7, 'Tests/CodePictureTests.cs': 1, 'Tests/GuideRecipeTests.cs': 1,
    'Converter/Gpu.Tests/MathNoiseTests.cs': 1}   # compared without arguments only; the producer runs --export

# Ignored files are inputs too (a .csproj.user changes a build), except what the builds and tools write themselves.
_OUTPUT_FOLDERS = {'bin', 'obj', '__pycache__', 'binaries', 'intermediate', '.vs', '.idea', '.claude', 'testresults'}
_OUTPUT_PATHS = re.compile(r'Core/build-[^/]*/|build/|LiberaFx/|archive-|conversion-registry-tests/|poly-group-tests/|dependency-graph-|.*\.(log|dmp|etl|meta|pyc)$')
# MSBuild and NuGet also look for these in every folder above the project.
_ABOVE = ('Directory.Build.props', 'Directory.Build.targets', 'Directory.Packages.props', 'global.json', 'nuget.config', '.editorconfig')
# Variables that say how a run goes, not what a program writes.
_RUN_ONLY = re.compile(r'LIBERAFX_(LOCK_|MEMORY_WAIT|ENGINE_|MEASURE_|CI_|TEST_CAPTURE|TEST_TIMINGS|REQUIRE_NO_SKIPS|LOCAL_TEST_PATHS|DOTNET_JOBS|DATA_ROOT|FIXTURE_|UNITY_WORKERS)')
_VARIABLES = re.compile(r'(LIBERAFX_|LFX_|DOTNET_|COMPLUS_|MSBUILD|NUGET_|CMAKE_|LC_).*|_?CL_?|LINK|CC|CXX|(C|CXX|LD)FLAGS|LANG|CONFIGURATION|PLATFORM')


class Unknown(Exception):
    """An input that cannot be found out; the message says which."""


@dataclasses.dataclass
class Inputs:
    parts: dict[str, str]      # what -> its hash or text

    @property
    def key(self) -> str:
        return hashlib.sha256(json.dumps(self.parts, sort_keys=True).encode()).hexdigest()[:32]


def _output_of(*command: str) -> str:
    try:
        done = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, timeout=60, **processes.hidden_window())
    except (OSError, subprocess.TimeoutExpired) as error:
        raise Unknown(f'{command[0]}: {error}') from error
    if done.returncode:
        raise Unknown(f'{" ".join(command[:4])} ended with {done.returncode}')
    return done.stdout.decode('utf-8', errors='replace')


def _hash(file: Path) -> str:
    try:
        with open(file, 'rb') as opened:
            return hashlib.file_digest(opened, 'sha256').hexdigest()
    except OSError as error:
        raise Unknown(f'{file}: {error}') from error


def _compiler() -> str:
    if not processes.WINDOWS:
        return _output_of('c++', '--version')
    where = Path(os.environ.get('ProgramFiles(x86)', 'C:/Program Files (x86)'))
    # The build takes the newest Visual Studio with its default tools and the newest Windows SDK.
    studio = _output_of(str(where / 'Microsoft Visual Studio/Installer/vswhere.exe'), '-latest', '-products', '*', '-property', 'installationPath').strip()
    tools = Path(studio, 'VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt')
    if not studio or not tools.is_file():
        raise Unknown('the C++ compiler version')
    kits = where / 'Windows Kits/10/Include'
    return ' '.join([studio, tools.read_text().strip(), *sorted(path.name for path in kits.iterdir())]) if kits.is_dir() else f'{studio} {tools.read_text().strip()}'


def toolchain() -> dict[str, str]:
    return {'tool:dotnet': _output_of('dotnet', '--version').strip(), 'tool:cmake': _output_of('cmake', '--version').strip(),
            'tool:compiler': _compiler(), 'tool:python': sys.version, 'tool:system': platform.platform()}


# --- The files of the checkout -----------------------------------------------------------------------------------------
def _git(repository: Path, *arguments: str) -> list[str]:
    return [line for line in _output_of('git', '-C', str(repository), '-c', 'core.quotepath=off', *arguments).split('\0') if line]


def _named_by_projects(repository: Path, tracked: list[str]) -> list[str]:
    """The paths in NOT_READ that a project outside of it compiles, embeds or imports, as patterns."""
    found = []
    for project in tracked:
        if not project.endswith(('.csproj', '.props', '.targets')) or project.startswith(NOT_READ):
            continue
        try:
            text = (repository / project).read_text(encoding='utf-8-sig')
        except FileNotFoundError:   # deleted: a local change, which is in the key
            continue
        for value in re.findall(r'(?:Include|Project|Update|HintPath)\s*=\s*"([^"]+)"', text):
            for path in value.replace('\\', '/').split(';'):
                path = path.replace('$(MSBuildThisFileDirectory)', '').replace('$(MSBuildProjectDirectory)/', '')
                full = posixpath.normpath(posixpath.join(posixpath.dirname(project), path))
                if full.startswith(NOT_READ):
                    if '$(' in full:
                        raise Unknown(f'{project} names {path}')
                    found.append(full.replace('**/', '**'))
                    if full.endswith(('.csproj', '.props', '.targets')):   # and what that project reads beside itself
                        found.append(posixpath.dirname(full) + '/**')
    return found


def _is_input(path: str, patterns: list[re.Pattern]) -> bool:
    return not path.startswith(NOT_READ) or any(pattern.fullmatch(path) for pattern in patterns)


def _pattern(glob: str) -> re.Pattern:
    """** crosses folders, * does not."""
    return re.compile('.*'.join('[^/]*'.join(re.escape(part) for part in piece.split('*')) for piece in glob.split('**')), re.IGNORECASE)


def _check_reviewed(repository: Path, sources: list[str]) -> None:
    for path in sources:
        names = _NAMES_CHECKOUT if path == PRODUCER else _NAMES_FOLDER
        if (path == PRODUCER or path.endswith('.cs') and path.startswith(('Tests/', 'Editor/', 'Converter/', 'SDK/'))) and (repository / path).is_file():
            count = sum(1 for line in (repository / path).read_text(encoding='utf-8-sig', errors='replace').splitlines() if names.search(line))
            if count > REVIEWED.get(path, 0):
                raise Unknown(f'{path} names a folder of NOT_READ in a new line: look whether a fixture writer reads it, then update READ_ANYWAY '
                              'or REVIEWED in Tools/liberatools/fixture_cache.py')


def every_file(repository: Path) -> tuple[dict[str, str], list[str]]:
    """Every file of the checkout that no build or tool wrote, with its hash (a tracked one that has no local change with git's), and the tracked ones."""
    found, tracked = {}, []
    for line in _git(repository, 'ls-tree', '-r', '-z', 'HEAD'):
        mode, path = line.split('\t', 1)
        tracked.append(path)
        found[path] = mode
    if not found:
        raise Unknown('the commit has no files')
    # Files that git was told not to look at could change unseen.
    if unseen := [line[2:] for line in _git(repository, 'ls-files', '-v', '-z') if line[0].islower() or line[0] == 'S']:
        raise Unknown(f'git does not watch {unseen[0]}')
    for line in _git(repository, 'status', '--porcelain=v1', '-z', '--untracked-files=all', '--ignored=matching', '--no-renames'):
        state, path = line[:2], line[3:]
        if state == '!!':
            if _OUTPUT_PATHS.match(path) or _OUTPUT_FOLDERS & {part.lower() for part in path.split('/')}:
                continue
            inside = [file for file in (repository / path).rglob('*') if file.is_file()] if path.endswith('/') else [repository / path]
            for file in inside:
                name = file.relative_to(repository).as_posix()
                if not _OUTPUT_FOLDERS & {part.lower() for part in name.split('/')}:
                    found[name] = _hash(file)
        else:
            file = repository / path
            found[path] = _hash(file) if file.is_file() else 'deleted'
    return found, tracked


def repository_files(repository: Path) -> dict[str, str]:
    """Every input file of the checkout with its hash."""
    found, tracked = every_file(repository)
    patterns = [_pattern(glob) for glob in (*READ_ANYWAY, *_named_by_projects(repository, tracked))]
    _check_reviewed(repository, list(found))
    return {path: value for path, value in found.items() if _is_input(path, patterns)}


def find_inputs(repository: Path, commands: list[str], tools: dict[str, str] | None = None) -> Inputs:
    """commands: everything the run would execute, with its variables and folders filled in."""
    parts = {**repository_files(repository), **(tools or toolchain()), 'commands': '\n'.join(commands), 'checkout': str(repository)}
    return Inputs(parts | variables() | files_above(repository))


def variables() -> dict[str, str]:
    return {f'variable:{name}': value for name, value in os.environ.items() if _VARIABLES.fullmatch(name.upper()) and not _RUN_ONLY.match(name.upper())}


def files_above(repository: Path) -> dict[str, str]:
    return {f'above:{folder / name}': _hash(folder / name) for folder in Path(repository).resolve().parents for name in _ABOVE if (folder / name).is_file()}


def differences(one: Path, other: Path, folders: list[str]) -> list[str]:
    """The files of these folders that are not the same, byte for byte, in both."""
    first, second = ({f'{name}/{path}': value for name in folders for path, value in Cache._content(root / name).items()} for root in (one, other))
    return sorted(path for path in first.keys() | second.keys() if first.get(path) != second.get(path)) if first else ['(nothing was written)']


# --- The kept fixtures --------------------------------------------------------------------------------------------------
class Cache:
    def __init__(self, folder: Path):
        self.folder = folder

    def _entries(self) -> list[Path]:
        """The one used last comes first."""
        found = [path for path in self.folder.iterdir() if (path / MANIFEST).is_file()] if self.folder.is_dir() else []
        return sorted(found, key=lambda path: (path / MANIFEST).stat().st_mtime, reverse=True)

    @staticmethod
    def _content(folder: Path) -> dict[str, str]:
        return {file.relative_to(folder).as_posix(): _hash(file) for file in sorted(folder.rglob('*')) if file.is_file()}

    def restore(self, inputs: Inputs, output: Path) -> bool:
        """Puts the kept fixtures of these inputs into output (deleted first). What is copied is hashed there: a kept file that was
        changed or lost makes the entry worthless."""
        entry = self.folder / inputs.key
        try:
            manifest = json.loads((entry / MANIFEST).read_text(encoding='utf-8'))
            files.remove_tree(output)
            shutil.copytree(entry / 'files', output)
            if manifest['inputs'] == inputs.parts and manifest['files'] and self._content(output) == manifest['files']:
                os.utime(entry / MANIFEST)
                return True
        except (OSError, ValueError, KeyError, Unknown):
            pass
        if entry.exists():
            files.remove_tree(entry, ignore_errors=True)
            files.remove_tree(output)
        return False

    def store(self, inputs: Inputs, output: Path) -> None:
        new = self.folder / f'new-{os.getpid()}'
        files.remove_tree(new)
        shutil.copytree(output, new / 'files')
        text = json.dumps({'inputs': inputs.parts, 'files': self._content(new / 'files'), 'made': time.strftime('%Y-%m-%d %H:%M:%S')}, indent=1)
        (new / MANIFEST).write_text(text, encoding='utf-8')
        entry = self.folder / inputs.key
        files.remove_tree(entry)
        new.rename(entry)
        for old in self._entries()[KEPT:]:
            files.remove_tree(old, ignore_errors=True)

    def what_changed(self, inputs: Inputs) -> str:
        """Why nothing kept fits: the difference to the closest of the kept ones."""
        differences = []
        for entry in self._entries():
            try:
                old = json.loads((entry / MANIFEST).read_text(encoding='utf-8'))['inputs']
            except (OSError, ValueError, KeyError):
                continue
            differences.append(sorted(name for name in old.keys() | inputs.parts.keys() if old.get(name) != inputs.parts.get(name)))
        if not differences:
            return 'none are kept yet'
        closest = min(differences, key=len)
        return f"changed: {', '.join(closest[:3])}" + (f' and {len(closest) - 3} more' if len(closest) > 3 else '')

"""Compiles the Unity package of a checkout with the C# compiler of an installed Unity, without starting the editor.

Everyday engine runs use one Unity version. What another supported version refuses (an API that became an error there) was
only seen in the full run before a release. This takes seconds per version and no engine lock, as no editor starts.

The package is compiled three times: as the editor does, and what goes into a game also as a release and as a development player.
No other test builds a player, so a UnityEditor call outside #if UNITY_EDITOR, or a test helper used outside its guard, would
show first in somebody's game.

Where the compiler's input comes from:
- The engine's assemblies, the .NET reference assemblies and the compiler: from the installed editor.
- A player's engine modules: from the installed player support, which lacks UnityEditor. Without it, the editor's UnityEngine
  modules, and the output says so.
- Assemblies and their options: from the package's .asmdef files, read the way Unity reads them. A new .asmdef is found by itself.
- Symbols: only those that follow from the version and the platform, plus the versionDefines of the .asmdef. Unity defines about
  a hundred more (ENABLE_...); a source that asks for a symbol this module does not know is an error here, not a guess.
- Packages (URP, Splines, Mathematics): an editor ships them as sources at most, so their compiled assemblies come from the
  newest warmed project of this version (unity_template.py), which is only read. Any age or state will do, as only the
  packages are used: a template cannot be rebuilt while the package does not compile, and that is when this is needed most.
  When none has every package (a change added one), one start of Unity makes a project with the packages alone (make_packages).
  Unity's response files in that project would give the exact command line, but know nothing of a new assembly or package
  symbol. They were compiled for the editor, so a player that uses something a package has in the editor only is not noticed.
  Without a project the package compiles as in a project without these packages, and what needs them is skipped by name."""
import dataclasses
import graphlib
import re
import subprocess
from pathlib import Path, PurePosixPath

from . import processes, unity_template
from .test_skips import Skip
from .unity_project import editor_data, hub_folder, read_json

PACKAGE = 'Plugins/Unity'
SUITE = 'unity-compile'
# Every release before 6000 that has a ..._OR_NEWER symbol, then the minor versions of the finished major ones.
_OLD_RELEASES = {5: range(3, 7), 2017: range(1, 5), 2018: range(1, 5), 2019: range(1, 5), 2020: range(1, 4), 2021: range(1, 4),
                 2022: range(1, 4), 2023: range(1, 4)}
_FINISHED = {6000: range(8)}
_PLATFORM = ['UNITY_EDITOR_WIN', 'UNITY_STANDALONE_WIN'] if processes.WINDOWS else \
    ['UNITY_EDITOR_OSX', 'UNITY_STANDALONE_OSX'] if processes.MAC else ['UNITY_EDITOR_LINUX', 'UNITY_STANDALONE_LINUX']
# Symbols that are known, so a build that does not define them lacks them on purpose.
_ABSENT = re.compile(r'UNITY_(EDITOR(_64)?|INCLUDE_TESTS|ASSERTIONS|IOS|ANDROID|WEBGL|TVOS|VISIONOS|SERVER|(EDITOR|STANDALONE)_(WIN|OSX|LINUX))|DEVELOPMENT_BUILD|ENABLE_UNITY_COLLECTIONS_CHECKS|DEBUG|TRACE|NET\d+_\d+(_OR_GREATER)?'
                     r'|UNITY_\d+(_\d+)*(_OR_NEWER)?')
EDITOR, PLAYER, DEVELOPMENT_PLAYER = BUILDS = ('editor', 'player', 'development player')


class CannotCheck(Exception):
    """The package or the installation has a form this module does not know; never a pass."""


# --- The package ---------------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Assembly:
    file: str       # the .asmdef, relative to the checkout
    data: dict
    sources: list[str] = dataclasses.field(default_factory=list)

    @property
    def name(self) -> str:
        return self.data['name']

    @property
    def editor_only(self) -> bool:
        return self.data.get('includePlatforms') == ['Editor']

    @property
    def in_editor(self) -> bool:
        include = self.data.get('includePlatforms')
        return 'Editor' in include if include else 'Editor' not in self.data.get('excludePlatforms', [])

    @property
    def in_player(self) -> bool:
        """For this system's desktop, as the platform symbols say."""
        platform = 'WindowsStandalone64' if processes.WINDOWS else 'macOSStandalone' if processes.MAC else 'LinuxStandalone64'
        include = self.data.get('includePlatforms')
        return platform in include if include else platform not in self.data.get('excludePlatforms', [])


def package_files(repository: Path) -> list[str]:
    """What git tracks plus what it does not ignore, so build outputs never count and a new file always does."""
    output = subprocess.run(['git', '-C', str(repository), '-c', 'core.quotePath=false', 'ls-files', '-z', '-co', '--exclude-standard', '--', PACKAGE],
                            capture_output=True, check=True).stdout.decode('utf-8')
    return sorted(file for file in set(output.split('\0')) if file and (repository / file).is_file())


def read_assemblies(repository: Path, files: list[str]) -> list[Assembly]:
    """The package's assemblies with their sources: a source belongs to the nearest .asmdef above it. Unity does not see bin and
    obj (staging leaves them out), nor folders whose name ends in ~ or starts with a dot."""
    seen = [PurePosixPath(file) for file in files
            if not any(part in ('bin', 'obj') or part.endswith('~') or part.startswith('.') for part in PurePosixPath(file).parts)]
    found = {path.parent: Assembly(str(path), read_json(repository / path)) for path in seen if path.suffix == '.asmdef'}
    for assembly in found.values():
        for key in ('overrideReferences', 'precompiledReferences'):
            if assembly.data.get(key):
                raise CannotCheck(f'{assembly.file}: {key} is not handled by Tools/liberatools/unity_compile.py yet')
    for path in seen:
        if path.suffix == '.cs':
            owner = next((found[folder] for folder in path.parents if folder in found), None)
            if not owner:
                raise CannotCheck(f'{path}: no .asmdef above this source')
            owner.sources.append(str(path))
    return list(found.values())


# --- The editor ----------------------------------------------------------------------------------------------------------
def version_key(editor: str) -> tuple:
    """6000.3.30f1 -> (6000, 3, 30, 'f', 1): alphas, betas, release candidates and finals sort in this order."""
    match = re.fullmatch(r'(\d+)\.(\d+)\.(\d+)([a-z])(\d+)', editor)
    return (int(match[1]), int(match[2]), int(match[3]), match[4], int(match[5])) if match else ()


def find_editor(line: str) -> str:
    """The newest installed editor of a version line such as 6000.3, '' when there is none."""
    folder, wanted = hub_folder(), tuple(int(part) for part in line.split('.'))
    return max((path.name for path in folder.glob('*') if version_key(path.name)[:2] == wanted), key=version_key, default='')


def engine_symbols(editor: str, build: str = EDITOR) -> set[str]:
    major, minor, patch = version_key(editor)[:3]
    newer = {(old, part) for old, parts in {**_OLD_RELEASES, **_FINISHED}.items() for part in parts if (old, part) < (major, minor)}
    newer |= {(major, part) for part in range(minor + 1)} if major >= 6000 else set()
    checked = {'UNITY_ASSERTIONS', 'DEBUG', 'TRACE'}
    own = {EDITOR: {'UNITY_EDITOR', 'UNITY_EDITOR_64', 'UNITY_INCLUDE_TESTS', 'ENABLE_UNITY_COLLECTIONS_CHECKS', *checked, *_PLATFORM}, PLAYER: {_PLATFORM[1]},
           DEVELOPMENT_PLAYER: {'DEVELOPMENT_BUILD', *checked, _PLATFORM[1]}}[build]
    return {'UNITY_STANDALONE', 'ENABLE_VR', *own, # a desktop has XR
            f'UNITY_{major}', f'UNITY_{major}_{minor}', f'UNITY_{major}_{minor}_{patch}', *(f'UNITY_{old}_{part}_OR_NEWER' for old, part in newer)}


def player_modules(data: Path) -> Path | None:
    """The engine modules that Unity compiles the scripts of a desktop player with: Mono's in 6.x, CoreCLR's in 7.0. (The folders
    named after a whole player, such as win64_player_..., have the same list of modules.)"""
    system = 'windows' if processes.WINDOWS else 'mac' if processes.MAC else 'linux'
    found = [folder for support in sorted((data / 'PlaybackEngines').glob('*')) if support.name.lower() == f'{system}standalonesupport'
             for runtime in ('mono', 'coreclr') if (folder := support / 'Variations' / runtime / 'Managed').joinpath('UnityEngine.CoreModule.dll').is_file()]
    return found[0] if found else None


@dataclasses.dataclass
class Editor:
    """What compiling for one installed editor takes."""
    version: str
    data: Path
    compiler: list[str]
    symbols: set[str]
    assemblies: Path | None      # compiled packages
    packages: dict[str, str]     # their versions
    build: str = EDITOR
    player: Path | None = None   # the engine modules of the installed player support

    @classmethod
    def open(cls, version: str, build: str = EDITOR) -> 'Editor':
        data = editor_data(version)
        program = '.exe' if processes.WINDOWS else ''
        for runtime, compiler in (('NetCoreRuntime', 'DotNetSdkRoslyn/csc.dll'), ('DotNetSdk', 'DotNetSdk/sdk/*/Roslyn/bincore/csc.dll')):   # 6.x, 7.0
            found = sorted(data.glob(compiler))
            if found and (data / runtime / f'dotnet{program}').is_file():
                packages = unity_template.compiled_packages(version) or (None, {})
                return cls(version, data, [str(data / runtime / f'dotnet{program}'), str(found[-1])], engine_symbols(version, build), *packages,
                           build, player_modules(data))
        raise CannotCheck(f'Unity {version}: no C# compiler where Tools/liberatools/unity_compile.py looks for it in {data}')

    def references(self, editor_only: bool) -> list[Path]:
        """Unity gives every assembly all engine modules. An assembly for the editor alone sees .NET Framework, others .NET
        Standard 2.1."""
        engine = ['Managed/UnityEngine/UnityE*.dll' if self.build == EDITOR else 'Managed/UnityEngine/UnityEngine*.dll', 'Managed/Bootstrap/*.dll']
        if self.build != EDITOR and self.player:
            engine = [f'{self.player.relative_to(self.data).as_posix()}/Unity*.dll']   # 7.0: with what Bootstrap has in the editor
        folders = [*engine, 'BCLExtensions/TargetingPacks/netstandard2.1/ref/*.dll']
        folders += ['UnityReferenceAssemblies/unity-4.8-api/*.dll', 'UnityReferenceAssemblies/unity-4.8-api/Facades/*.dll'] if editor_only else \
            ['NetStandard/ref/2.1.0/*.dll', 'NetStandard/compat/2.1.0/shims/*/*.dll', 'NetStandard/Extensions/2.0.0/*.dll']
        return [file for folder in folders for file in sorted(self.data.glob(folder))]


# --- One assembly for one editor -----------------------------------------------------------------------------------------
def version_symbols(assembly: Assembly, packages: dict[str, str]) -> set[str]:
    """The versionDefines whose package is there in that version or a newer one."""
    symbols = set()
    for entry in assembly.data.get('versionDefines', []):
        wanted = entry['expression']
        if not re.fullmatch(r'\d+(\.\d+)*', wanted):
            raise CannotCheck(f"{assembly.file}: the version expression '{wanted}' is not handled by Tools/liberatools/unity_compile.py yet")
        have = re.match(r'\d+(\.\d+)*', packages.get(entry['name'], ''))
        if have and [int(part) for part in have[0].split('.')] >= [int(part) for part in wanted.split('.')]:
            symbols.add(entry['define'])
    return symbols


def constraint_met(wanted: str, symbols: set[str]) -> bool:
    """One entry of defineConstraints: symbols with || between them, each perhaps with ! before it."""
    return any((name.strip().lstrip('!') in symbols) != name.strip().startswith('!') for name in wanted.split('||'))


def unknown_symbols(repository: Path, assembly: Assembly, defined: set[str]) -> list[str]:
    """The #if symbols this check cannot tell the value of. Guessing would leave the code behind them out without a word."""
    known = defined | {entry['define'] for entry in assembly.data.get('versionDefines', [])} | {'true', 'false'}
    errors = []
    for source in assembly.sources:
        text, own = (repository / source).read_text(encoding='utf-8-sig'), set()
        for number, line in enumerate(text.split('\n'), 1):
            if match := re.match(r'\s*#\s*(define|undef|if|elif)\b([^/\r]*)', line):
                names = set(re.findall(r'[A-Za-z_]\w*', match[2]))
                if match[1] in ('define', 'undef'):
                    own |= names
                    continue
                errors += [f'{source}:{number}: error: {name}: Tools/liberatools/unity_compile.py does not know whether Unity defines it; '
                           'add it there' for name in sorted(names - known - own) if not _ABSENT.fullmatch(name)]
    return errors


@dataclasses.dataclass
class Result:
    files: int = 0
    warnings: int = 0
    errors: list[str] = dataclasses.field(default_factory=list)


def compile_assembly(repository: Path, editor: Editor, assembly: Assembly, symbols: set[str], out: Path, built: dict[str, Path]) -> Result:
    result = Result(len(assembly.sources), errors=unknown_symbols(repository, assembly, editor.symbols | symbols))
    references = editor.references(assembly.editor_only)
    for name in assembly.data.get('references', []):
        # Unity ignores a name it does not find; what is missing then shows as errors in the sources.
        package = editor.assemblies / f'{name}.dll' if editor.assemblies else None
        references += [built[name]] if name in built else [package] if package and package.is_file() else []
    framework = ['NET_4_6', 'NET_UNITY_4_8'] if assembly.editor_only else ['NETSTANDARD', 'NETSTANDARD2_1', 'NET_STANDARD', 'NET_STANDARD_2_0', 'NET_STANDARD_2_1']
    major = version_key(editor.version)[0]
    target = out / f'{assembly.name}.dll'
    options = ['-target:library', f'-out:"{target}"', '-langversion:9.0', '-deterministic', '-optimize+', '-nologo', '-nostdlib+', '-utf8output', '-preferreduilang:en-US',
               '-nowarn:0169,0649,0282,1701,1702', *(['-unsafe+'] if assembly.data.get('allowUnsafeCode') or major >= 7000 else []),
               *(f'-define:{name}' for name in sorted({*editor.symbols, *framework, *symbols})), *(f'-r:"{file}"' for file in references),
               *(f'"{repository / source}"' for source in assembly.sources)]
    response = out / f'{assembly.name}.rsp'
    response.write_text('\n'.join(options), encoding='utf-8')
    done = subprocess.run([*editor.compiler, '-noconfig', f'@{response}'], cwd=out, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          **processes.hidden_window())
    output = done.stdout.decode('utf-8', errors='replace')
    messages = re.findall(r'^(.*?)(?:\((\d+),(\d+)\))?: (error|warning) (CS\d+: .*?)\r?$', output, re.MULTILINE)
    result.warnings = len({message for message in messages if message[3] == 'warning'})
    for file, line, column, kind, text in dict.fromkeys(messages):
        if kind == 'error':
            path = Path(file)
            place = path.relative_to(repository).as_posix() if path.is_relative_to(repository) else file
            result.errors.append(f'{place}:{line}:{column}: error {text}' if line else f'{place}: error {text}')
    if done.returncode and not result.errors or not done.returncode and not target.is_file():
        result.errors.append(f'{assembly.file}: the compiler ended with {done.returncode} and named no error: {output[-600:].strip()}')
    return result


# --- The package for one editor ------------------------------------------------------------------------------------------
def compile_package(repository: Path, version: str, assemblies: list[Assembly], out: Path, build: str = EDITOR) -> tuple[list[str], list[Skip]]:
    """Compiles every assembly the editor or the player would. Prints one line for each; gives the errors and what was skipped."""
    editor = Editor.open(version, build)
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob('*.dll'):
        old.unlink()
    modules = '' if build == EDITOR else f', engine modules from {editor.player}' if editor.player else \
        ", engine modules of the EDITOR, as this Unity's player support is not installed"
    print(f'Unity {version}, {build}, packages from {editor.assemblies or "nowhere"}{modules}')
    by_name = {assembly.name: assembly for assembly in assemblies}
    order = graphlib.TopologicalSorter({name: [other for other in assembly.data.get('references', []) if other in by_name] for name, assembly in by_name.items()})
    errors, skips, built = [], [], {}
    for name in order.static_order():
        assembly = by_name[name]
        symbols = version_symbols(assembly, editor.packages)
        unmet = [wanted for wanted in assembly.data.get('defineConstraints', []) if not constraint_met(wanted, editor.symbols | symbols)]
        blocked = [other for other in assembly.data.get('references', []) if other in by_name and other not in built]
        # Sources behind the symbol of a missing package are left out, or the whole assembly when that is its condition.
        missing = {entry['define']: entry['name'] for entry in assembly.data.get('versionDefines', []) if entry['name'] not in editor.packages}
        skips += [Skip(f'{SUITE}.{name}', f'package:{package}', f'no Unity {version} project on this machine has compiled it yet') for package in missing.values()]
        if unmet or not (assembly.in_editor if build == EDITOR else assembly.in_player):
            packages = [missing[symbol] for symbol in unmet if symbol in missing]
            print(f"  {name}: {'not compiled, without ' + ', '.join(packages) if packages else f'Unity does not compile it for the {build}'}"
                  f"{' (' + ', '.join(unmet) + ')' if unmet else ''}")
        elif blocked:
            print(f"  {name}: not compiled, it needs {', '.join(blocked)}")
        elif not assembly.sources:
            print(f'  {name}: no sources')
        else:
            result = compile_assembly(repository, editor, assembly, symbols, out, built)
            print(f'  {name}: {result.files} files, {len(result.errors)} error(s), {result.warnings} warning(s)', flush=True)
            errors += result.errors
            if not result.errors:
                built[name] = out / f'{name}.dll'
    return errors, skips

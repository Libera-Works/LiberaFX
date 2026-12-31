"""Core and its native tests with the compilers that GitHub uses beside Visual Studio (#462), on this machine: GCC, Clang, and
Clang once more with all of Core in one file, as Unreal may compile it. And Emscripten, which makes WebAssembly for the web builds of
engines (#407): a processor with pointers of 32 bits, and no threads. Tools/Compile-Core.py is the command.

Only what can differ from the everyday build is done: everything is compiled and linked, and the tests without fixtures run once,
with GCC. On Windows GCC is MinGW and Clang uses the library of Visual Studio, so a fault of the Linux or macOS library alone still
shows on GitHub only."""
import dataclasses
import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from . import paths, processes
from .test_skips import Skip

SUITE = 'core-compile'
STEP = re.compile(r'\[\d+/\d+\] ')
FAULT = re.compile(r'\b(error|fatal|undefined reference|undefined symbol|multiple definition|duplicate symbol|warning treated as)\b', re.IGNORECASE)


@dataclasses.dataclass(frozen=True)
class Build:
    """One build of Core: its name, the compiler (g++, clang++ or em++), what is built (nothing = everything), the options of cmake."""
    name: str
    compiler: str
    targets: tuple[str, ...] = ()
    options: tuple[str, ...] = ()
    tests: bool = False


# Without optimising Clang needs half the time, and it says the same.
QUICK = ('-DCMAKE_BUILD_TYPE=Debug', '-DCMAKE_CXX_FLAGS_DEBUG=-O0')
BUILDS = (
    Build('gcc', 'g++', options=('-DCMAKE_BUILD_TYPE=Release', '-DLIBERAFX_BUILD_TESTS=ON'), tests=True),
    # The benchmarks too: no other suite compiles them, and one stopped compiling unseen. They never run here.
    Build('clang', 'clang++', options=(*QUICK, '-DLIBERAFX_BUILD_TESTS=ON', '-DLIBERAFX_BUILD_BENCHMARKS=ON')),
    Build('one-file', 'clang++', ('liberafx_unity_check', 'liberafx_unity_check_reverse'), (*QUICK, '-DLIBERAFX_UNITY_CHECK=ON')),
    # A growing memory and files of this machine are for the tests.
    Build('web', 'em++', options=('-DCMAKE_BUILD_TYPE=Debug', '-DCMAKE_CXX_FLAGS_DEBUG=-O1', '-DLIBERAFX_BUILD_TESTS=ON', '-DCMAKE_CXX_FLAGS=-fwasm-exceptions',
        '-DCMAKE_EXE_LINKER_FLAGS=-fwasm-exceptions -O0 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sEXIT_RUNTIME=1 -sNODERAWFS=1'), tests=True))

# Tests that do not run here, each with its reason. They run with Visual Studio (native-ctest) and with every compiler on GitHub.
LEFT_OUT = {'liberafx_fluid3d_events_tests': 'it takes over 30 s alone, longer than all the others side by side',
            'liberafx_fluid3d_water_tests': 'it takes 95 to over 120 s on a busy machine, all the others together 20 s'}
THREADS = 'it starts threads, and a web page has none'
LEFT_OUT_OF_THE_WEB = {
    **{f'liberafx_{name}_tests': THREADS for name in ('execution_debugger', 'scope_record', 'stop', 'state_signal',
        'prepared_execution', 'metaball_surface', 'render_queue', 'spawnable_host_pool', 'profile_recorder', 'thread_provider', 'runtime',
        'deliveries', 'view_boxes')},
    **{f'liberafx_{name}_generated': 'it runs a Python program and no Core' for name in ('gpu_layout', 'package_blocks', 'vm_operations', 'vm_formulas')},
    'liberafx_live_game_tests': 'the Live Preview talks to a game through files, which a web page does not have'}


def left_out(build: Build) -> dict[str, str]:
    return {**LEFT_OUT, **(LEFT_OUT_OF_THE_WEB if build.compiler == 'em++' else {})}


def web_folder(compiler: str) -> Path:
    """The folder of Emscripten that has its cmake files."""
    return Path(compiler).resolve().parent


def windows_flags(compiler: str) -> list[str]:
    """What a compiler needs on Windows only."""
    if compiler == 'g++':
        # The library as a DLL has an operator new of its own: a test that counts allocations with its own operator delete then
        # frees what the DLL allocated, and the heap is broken (liberafx_line_velocity_tests). Linked in, there is one of each.
        # The two warnings are on by default in the GCC of Ubuntu.
        return ['-DCMAKE_EXE_LINKER_FLAGS=-static', '-DCMAKE_SHARED_LINKER_FLAGS=-static', '-DCMAKE_CXX_FLAGS=-Wformat -Wformat-security']
    # The library of Visual Studio asks for a newer Clang than the one Visual Studio ships, and calls fopen and getenv unsafe.
    return ['-DCMAKE_CXX_FLAGS=-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH -D_CRT_SECURE_NO_WARNINGS', '-DCMAKE_C_FLAGS=-D_CRT_SECURE_NO_WARNINGS']


def visual_studio_clang() -> str:
    """The Clang of the newest Visual Studio that has one, or ''."""
    finder = Path(os.environ.get('ProgramFiles(x86)', 'C:/Program Files (x86)')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    if not finder.is_file():
        return ''
    found = subprocess.run([str(finder), '-sort', '-products', '*', '-find', r'VC\Tools\Llvm\x64\bin\clang++.exe'], capture_output=True, text=True, errors='replace')
    return next((line.strip() for line in found.stdout.splitlines() if Path(line.strip()).is_file()), '')


def find_compiler(name: str) -> str:
    """The compiler's path, or '': what LIBERAFX_GCC or LIBERAFX_CLANG or LIBERAFX_EMSCRIPTEN names, on Windows the Clang of Visual
    Studio, for the web the SDK in EMSDK or C:/emsdk, else the PATH."""
    if named := os.environ.get({'g++': 'LIBERAFX_GCC', 'clang++': 'LIBERAFX_CLANG', 'em++': 'LIBERAFX_EMSCRIPTEN'}[name], ''):
        return named if Path(named).is_file() else ''
    if name == 'em++' and (sdk := os.environ.get('EMSDK', '') or ('C:/emsdk' if processes.WINDOWS else '')):   # its usual folder
        for file in ('em++.exe', 'em++.bat', 'em++'):
            if (path := Path(sdk) / 'upstream/emscripten' / file).is_file():
                return str(path)
    return (visual_studio_clang() if processes.WINDOWS and name == 'clang++' else '') or shutil.which(name) or ''


def environment(compiler: str) -> dict[str, str]:
    """The environment for a build and its tests: the compiler's own folder comes first in the PATH. GCC on Windows starts programs of its
    own that look for their DLLs there. With another MinGW program earlier in the PATH they take its older DLLs and end with 1, silently."""
    given = {**os.environ, 'PATH': str(Path(compiler).parent) + os.pathsep + os.environ.get('PATH', '')}
    return {**web_environment(compiler), **given} if Path(compiler).stem == 'em++' else given


def web_environment(compiler: str) -> dict[str, str]:
    """Emscripten keeps the headers and libraries it made in one cache, and clears it when the version or the folder of its LLVM is not
    what the cache was made with. It compares the folder as text, and the text depends on the Python that runs it: the one of MSYS2
    writes c:/emsdk, every other one c:\\emsdk. So two builds started with another PATH cleared the cache of each other, also while one
    was reading it. Hence always the Python of the SDK, and a cache that only these builds use, one for each version of each SDK: a
    program that calls the SDK by itself cannot clear it. All worktrees share it; Emscripten locks it while it adds to it. What the
    caller has set (EMSDK_PYTHON, EM_CACHE) stays."""
    folder = web_folder(compiler)
    version = folder / 'emscripten-version.txt'
    text = f"{version.read_text(encoding='utf-8').strip() if version.is_file() else ''}|{os.path.normcase(folder)}"
    key = hashlib.sha256(text.encode('utf-8')).hexdigest()[:12]
    pythons = sorted(folder.parents[1].glob('python/*/python.exe')) if len(folder.parents) > 1 else []
    return {'EMSDK_PYTHON': str(pythons[-1] if pythons else sys.executable),
            'EM_CACHE': str(paths.workspace_or_temp('.emscripten-cache', 'liberafx-emscripten-cache') / key)}


def missing(name: str) -> Skip:
    how = {'g++': ('gcc', 'LIBERAFX_GCC', 'MinGW-w64'), 'clang++': ('clang', 'LIBERAFX_CLANG', 'the Clang tools of Visual Studio'),
           'em++': ('emscripten', 'LIBERAFX_EMSCRIPTEN', 'the Emscripten SDK, with EMSDK set to its folder')}[name]
    if name == 'em++':
        return Skip(SUITE, f'compiler:{how[0]}', f'no Emscripten was found: Core is NOT checked for the web here, and nowhere else. Install {how[2]}, or set {how[1]} to its em++.')
    hint = f' On Windows: {how[2]}.' if processes.WINDOWS else ''
    return Skip(SUITE, f'compiler:{how[0]}', f'no {name} was found: Core is NOT checked with it here, only on GitHub. Install it, or set {how[1]} to its path.{hint}')


def failures(log: str) -> list[tuple[str, list[str]]]:
    """Every output that ninja could not make, in the order of the log, with the lines that say why (at most 6 each). ninja goes on
    after a fault (-k 0), so these are all of them."""
    found, block = [], None
    for line in log.splitlines():
        if line.startswith('FAILED: '):
            block = (re.sub(r'^\[code=-?\d+\] ', '', line.removeprefix('FAILED: ')).strip(), [])
            found.append(block)
            command = True   # the next line is the compiler's command
        elif STEP.match(line) or line.startswith('ninja: '):
            block = None
        elif block and command:
            command = False
        elif block and FAULT.search(line) and len(block[1]) < 6 and line.strip() not in block[1]:
            block[1].append(line.strip())
    return found


def configure(repository: Path, build: Build, compiler: str, folder: Path) -> list[str]:
    if build.compiler == 'em++':
        return ['cmake', '-S', str(repository / 'Core'), '-B', str(folder), '-G', 'Ninja',
                f"-DCMAKE_TOOLCHAIN_FILE={(web_folder(compiler) / 'cmake/Modules/Platform/Emscripten.cmake').as_posix()}", *build.options]
    return ['cmake', '-S', str(repository / 'Core'), '-B', str(folder), '-G', 'Ninja', f'-DCMAKE_CXX_COMPILER={Path(compiler).as_posix()}',
            *build.options, *(windows_flags(build.compiler) if processes.WINDOWS else [])]


def build_command(build: Build, folder: Path, jobs: int) -> list[str]:
    return ['cmake', '--build', str(folder), '--parallel', str(jobs), *(['--target', *build.targets] if build.targets else []), '--', '-k', '0']


def test_command(build: Build, folder: Path, jobs: int) -> list[str]:
    return ['ctest', '--test-dir', str(folder), '--output-on-failure', '--no-tests=error', '--timeout', '120', '-LE', 'fixture',
            '-E', '^(' + '|'.join(left_out(build)) + ')$', '--parallel', str(jobs)]

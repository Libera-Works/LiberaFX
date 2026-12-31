"""Checks Tools/liberatools/core_compile.py and Tools/Compile-Core.py without a compiler: every fault of a build is listed, a
compiler that is not there is said and never passed over, and what is left out exists."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from liberatools import core_compile, paths

LOG = r'''-- Configuring done (1.0s)
[1/9] Building CXX object a.obj
[2/9] Building CXX object b.obj
FAILED: [code=1] CMakeFiles/one.dir/b.obj
C:\bin\g++.exe -Werror=format -o b.obj -c b.cpp
b.cpp: In function 'int main()':
b.cpp:3:5: error: 'uint' was not declared
b.cpp:9:5: error: 'uint' was not declared
[3/9] Building CXX object c.obj
c.cpp:1:1: note: no error at all
FAILED: d.exe
ld.exe d.obj
ld.exe: d.obj: undefined reference to `f'
collect2.exe: error: ld returned 1 exit status
[4/9] Linking CXX executable e.exe
FAILED: [code=1] e.exe
link e
lld-link: error: duplicate symbol: g
ninja: build stopped: cannot make progress due to previous errors.
error: said after the end
'''
failures = []


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)


def compile_core(folder: Path, *options: str, **variables: str) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, str(paths.REPOSITORY / 'Tools/Compile-Core.py'), '--output', str(folder), *options],
                          env={**os.environ, **variables}, capture_output=True, text=True, encoding='utf-8', errors='replace')


found = core_compile.failures(LOG)
check([name for name, _ in found] == ['CMakeFiles/one.dir/b.obj', 'd.exe', 'e.exe'], f'The outputs that failed are {found}.')
check([len(reasons) for _, reasons in found] == [2, 2, 1] and 'Werror' not in str(found) and 'after the end' not in str(found), f'The reasons are {found}.')
check(core_compile.failures('[1/1] Linking error.exe\n') == [], 'A build without a fault has one.')

searched = core_compile.environment(str(Path('some') / 'bin' / 'g++'))['PATH'].split(os.pathsep)
check(searched == [str(Path('some') / 'bin'), *os.environ['PATH'].split(os.pathsep)], f'The folder of the compiler is not the first in the PATH: {searched[:3]}')

# Two web builds must never clear the cache of each other: the same Python and the same folder, whatever the PATH is.
with tempfile.TemporaryDirectory() as temporary:
    sdk = Path(temporary).resolve()
    web = sdk / 'upstream/emscripten/em++.exe'
    for file, text in ((web, ''), (web.parent / 'emscripten-version.txt', '"1.2.3"\n'), (sdk / 'python/3.13_64bit/python.exe', '')):
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(text, encoding='utf-8')
    before = {name: os.environ.pop(name, None) for name in ('EM_CACHE', 'EMSDK_PYTHON', 'PATH')}
    try:
        def seen(path: str) -> tuple[str, str]:
            os.environ['PATH'] = path
            return tuple(core_compile.environment(str(web))[name] for name in ('EM_CACHE', 'EMSDK_PYTHON'))
        first = seen('one')
        check(first == seen('two') and Path(first[1]) == sdk / 'python/3.13_64bit/python.exe', f'The PATH decides which Python runs Emscripten: {first}')
        check(sdk not in Path(first[0]).parents, f'The web build uses the cache inside the SDK, which others clear: {first[0]}')
        (web.parent / 'emscripten-version.txt').write_text('"1.2.4"\n', encoding='utf-8')
        check(seen('one')[0] != first[0], 'Two versions of Emscripten share a cache and clear it in turn.')
        os.environ['EM_CACHE'] = 'mine'
        check(seen('one')[0] == 'mine', 'A cache that the caller names is not used.')
        check('EM_CACHE' in core_compile.environment('g++') and 'EMSDK_PYTHON' not in core_compile.environment('g++'), 'GCC gets the variables of Emscripten.')
    finally:
        for name, value in before.items():
            os.environ.pop(name, None)
            if value is not None:
                os.environ[name] = value

# A name in LEFT_OUT that no test has any more would hide nothing and tell a lie.
registered = ''.join(file.read_text(encoding='utf-8') for file in (paths.REPOSITORY / 'Core/tests/cmake').glob('*.cmake'))
words = f" {' '.join(registered.split())} "
for name, reason in {**core_compile.LEFT_OUT, **core_compile.LEFT_OUT_OF_THE_WEB}.items():
    check(f' {name} ' in words and bool(reason), f'{name} is left out, but it is no native test or has no reason.')

with tempfile.TemporaryDirectory() as temporary:
    folder = Path(temporary)
    none = {'LIBERAFX_GCC': str(folder / 'none'), 'LIBERAFX_CLANG': str(folder / 'none'), 'LIBERAFX_EMSCRIPTEN': str(folder / 'none')}
    for strict, code in (('', 77), ('1', 1)):
        done = compile_core(folder / 'out', LIBERAFX_REQUIRE_NO_SKIPS=strict, **none)
        for compiler, elsewhere in (('gcc', 'only on GitHub'), ('clang', 'only on GitHub'), ('emscripten', 'nowhere else')):
            check(f'LIBERA-SKIP [core-compile] {{compiler:{compiler}}}' in done.stdout and elsewhere in done.stdout, f'No word that {compiler} is missing: {done.stdout}{done.stderr}')
        check(done.returncode == code and ('FAIL: core-compile' in done.stdout) == bool(strict), f'Without a compiler the exit code is {done.returncode}, not {code}: {done.stdout}')
    done = compile_core(folder / 'out', '--only', 'gcc,msvc')
    check(done.returncode == 2 and 'no build is named msvc' in done.stderr, f'An unknown build is accepted: {done.stderr}')

for failure in failures:
    print(f'FAIL: {failure}')
print('OK: the faults of a Core build are all listed, and a missing compiler is said.' if not failures else f'{len(failures)} failure(s).')
sys.exit(1 if failures else 0)

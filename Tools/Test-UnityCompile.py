"""Checks Tools/liberatools/unity_compile.py and Tools/Compile-UnityPackage.py on a made-up package, with a stand-in for the
compiler and made-up editor folders, so it runs on a machine without Unity: which sources belong to which assembly, the
symbols, the references, what is skipped and what is an error."""
import contextlib
import dataclasses
import io
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from liberatools import paths, processes, unity_compile, unity_project, unity_template
from liberatools.unity_compile import CannotCheck, Editor, package_files, read_assemblies

# Reports BROKEN and WARN in a source as the C# compiler does, writes the assembly when nothing is broken. SILENT fails
# without naming an error.
COMPILER = r'''
import pathlib, re, sys
lines = pathlib.Path(sys.argv[2].removeprefix('@')).read_text(encoding='utf-8').split('\n')
bad = False
for source in (line.strip('"') for line in lines if line.endswith('.cs"')):
    for number, text in enumerate(pathlib.Path(source).read_text(encoding='utf-8').split('\n'), 1):
        if 'WARN' in text: print(f'{source}({number},1): warning CS0001: careful')
        if 'BROKEN' in text: bad = True; print(f'{source}({number},{text.index("BROKEN") + 1}): error CS0002: broken (here): really')
        if 'SILENT' in text: sys.exit(5)
if bad: sys.exit(1)
pathlib.Path(next(line for line in lines if line.startswith('-out:'))[5:].strip('"')).write_text('made')
'''
URP = 'com.unity.render-pipelines.universal'
failures = []


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)


def write(path: Path, text: str = '') -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    return path


def refuses(what: str, call, text: str) -> None:
    try:
        call()
    except CannotCheck as error:
        check(text in str(error), f'{what}: the reason is "{error}".')
    else:
        failures.append(f'{what} is accepted.')


def made_up_package(folder: Path) -> tuple[Path, Path]:
    repository = folder / 'repo'
    package = repository / unity_compile.PACKAGE
    write(repository / '.gitignore', 'ignored/\n')
    splines = {'name': 'com.unity.splines', 'expression': '2.0.0', 'define': 'WITH_SPLINES'}
    for place, data in (('', {'name': 'Tools', 'defineConstraints': ['NEVER']}),
                        ('Runtime', {'name': 'Main', 'references': ['Unity.Splines', 'Not.There'], 'versionDefines': [splines], 'allowUnsafeCode': True}),
                        ('Runtime/Urp', {'name': 'Main.Urp', 'references': ['Main'], 'defineConstraints': ['WITH_URP'],
                                         'versionDefines': [{'name': URP, 'expression': '17.0.0', 'define': 'WITH_URP'}]}),
                        ('Editor', {'name': 'A.Editor', 'references': ['Main'], 'includePlatforms': ['Editor']}),
                        ('Phone', {'name': 'Phone', 'includePlatforms': ['iOS']})):
        write(package / place / 'x.asmdef', json.dumps(data))
    for source in ('root.cs', 'Runtime/a.cs', 'Runtime/Deep/b.cs', 'Runtime/gone.cs', 'Runtime/Urp/u.cs', 'Editor/e.cs', 'Phone/p.cs'):
        write(package / source)
    write(package / 'Runtime/bin/tracked.cs')
    subprocess.run(['git', 'init', '-q', str(repository)], check=True)
    subprocess.run(['git', '-C', str(repository), 'add', '-f', '.'], check=True, capture_output=True)
    (package / 'Runtime/gone.cs').unlink()
    for source in ('Editor/new ä.cs', 'Editor/obj/o.cs', 'ignored/i.cs', 'Runtime/Samples~/s.cs', 'Runtime/.hidden/h.cs'):
        write(package / source)
    return repository, package


def compiled(repository: Path, editor: Editor, out: Path, build: str = unity_compile.EDITOR) -> tuple[list[str], list[str], str]:
    """The errors, the skips and the output of compiling the package as it is now."""
    unity_compile.Editor.open, kept = lambda version, build: editor, unity_compile.Editor.open
    try:
        with contextlib.redirect_stdout(io.StringIO()) as output:
            errors, skips = unity_compile.compile_package(repository, editor.version, read_assemblies(repository, package_files(repository)), out, build)
    finally:
        unity_compile.Editor.open = kept
    return errors, [f'{skip.test} {skip.condition}' for skip in skips], output.getvalue()


def the_package(folder: Path) -> None:
    repository, package = made_up_package(folder)
    found = {assembly.name: sorted(Path(source).relative_to(unity_compile.PACKAGE).as_posix() for source in assembly.sources)
             for assembly in read_assemblies(repository, package_files(repository))}
    check(found == {'Tools': ['root.cs'], 'Main': ['Runtime/Deep/b.cs', 'Runtime/a.cs'], 'Main.Urp': ['Runtime/Urp/u.cs'],
                    'A.Editor': ['Editor/e.cs', 'Editor/new ä.cs'], 'Phone': ['Phone/p.cs']}, f'The sources of each assembly: {found}')

    data = folder / 'editor'
    for file in ('Managed/UnityEngine/UnityEngine.X.dll', 'Managed/UnityEngine/UnityEditor.X.dll', 'Managed/UnityEngine/Bee.dll',
                 'NetStandard/ref/2.1.0/netstandard.dll', 'UnityReferenceAssemblies/unity-4.8-api/mscorlib.dll'):
        write(data / file)
    packages = folder / 'packages'
    write(packages / 'Unity.Splines.dll')
    editor = Editor('6000.3.1f1', data, [sys.executable, str(write(folder / 'compiler.py', COMPILER))], unity_compile.engine_symbols('6000.3.1f1'),
                    packages, {'com.unity.splines': '2.9.2', URP: '17.3.0'})
    # The stand-in is started as "<python> compiler.py -noconfig @file".
    out = folder / 'out'
    errors, skips, text = compiled(repository, editor, out)
    made = sorted(file.stem for file in out.glob('*.dll'))
    check(not errors and not skips and made == ['A.Editor', 'Main', 'Main.Urp'], f'A good package: {errors} {skips} {made}\n{text}')
    main, tool = ((out / f'{name}.rsp').read_text(encoding='utf-8').split('\n') for name in ('Main', 'A.Editor'))

    def references(lines: list[str]) -> list[str]:
        return [Path(line[4:-1]).name for line in lines if line.startswith('-r:')]
    check(references(main) == ['UnityEditor.X.dll', 'UnityEngine.X.dll', 'netstandard.dll', 'Unity.Splines.dll'], f'Main references {references(main)}')
    check(references(tool) == ['UnityEditor.X.dll', 'UnityEngine.X.dll', 'mscorlib.dll', 'Main.dll'], f'A.Editor references {references(tool)}')
    check('-define:WITH_SPLINES' in main and '-unsafe+' in main and '-define:NETSTANDARD2_1' in main, 'Main lacks a symbol of a package, .NET Standard or unsafe code.')
    check('-define:WITH_SPLINES' not in tool and '-unsafe+' not in tool and '-define:NET_4_6' in tool, 'A.Editor has the options of another assembly.')

    # Every error with its place, warnings only counted, and nothing built on a broken assembly.
    write(package / 'Runtime/a.cs', 'fine\n  BROKEN BROKEN\nWARN')
    errors, _, text = compiled(repository, editor, out)
    check(errors == [f'{unity_compile.PACKAGE}/Runtime/a.cs:2:3: error CS0002: broken (here): really'], f'The errors of a.cs: {errors}')
    check('Main: 2 files, 1 error(s), 1 warning(s)' in text and 'A.Editor: not compiled, it needs Main' in text and not (out / 'A.Editor.dll').exists() | (out / 'Main.dll').exists(),
          f'After an error in Main:\n{text}')
    write(package / 'Runtime/a.cs', 'SILENT')
    errors, _, _ = compiled(repository, editor, out)
    check(len(errors) == 1 and 'ended with 5 and named no error' in errors[0], f'A compiler that fails without an error: {errors}')
    # A symbol nobody knows the value of is an error; a symbol of the version, a package, the platform or the file itself is not.
    write(package / 'Runtime/a.cs', '#define OWN\n#if OWN && WITH_SPLINES || UNITY_IOS // ENABLE_TEXT\n#elif UNITY_6000_5_OR_NEWER\n#endif\n# if !ENABLE_THING\n#endif')
    errors, _, _ = compiled(repository, editor, out)
    check(len(errors) == 1 and 'a.cs:5: error: ENABLE_THING:' in errors[0], f'Unknown symbols: {errors}')
    write(package / 'Runtime/a.cs')

    # As a player: no assembly for the editor alone, none of the editor's modules and symbols, and the player's own engine modules.
    write(package / 'Runtime/a.cs', '#if UNITY_EDITOR || UNITY_INCLUDE_TESTS || DEBUG\n#endif')
    (out / 'A.Editor.dll').unlink(missing_ok=True)
    for build, modules, name in ((unity_compile.PLAYER, None, 'UnityEngine.X.dll'), (unity_compile.DEVELOPMENT_PLAYER, data / 'PlaybackEngines/p/Managed', 'UnityEngine.P.dll')):
        write(data / 'PlaybackEngines/p/Managed/UnityEngine.P.dll')
        player = dataclasses.replace(editor, build=build, player=modules, symbols=unity_compile.engine_symbols('6000.3.1f1', build))
        errors, skips, text = compiled(repository, player, out, build)
        made, main = sorted(file.stem for file in out.glob('*.dll')), (out / 'Main.rsp').read_text(encoding='utf-8').split('\n')
        check(not errors and not skips and made == ['Main', 'Main.Urp'], f'As {build}: {errors} {skips} {made}\n{text}')
        check(references(main) == [name, 'netstandard.dll', 'Unity.Splines.dll'], f'As {build}, Main references {references(main)}')
        check(('engine modules of the EDITOR' in text) == (modules is None), f'As {build}, the output does not say whose modules it used:\n{text}')
        symbols = {line.removeprefix('-define:') for line in main if line.startswith('-define:')}
        check(not {symbol for symbol in symbols if symbol.startswith('UNITY_EDITOR')} and 'UNITY_INCLUDE_TESTS' not in symbols and 'UNITY_STANDALONE' in symbols and
              ({'DEVELOPMENT_BUILD', 'DEBUG', 'TRACE', 'UNITY_ASSERTIONS'} & symbols) == ({'DEVELOPMENT_BUILD', 'DEBUG', 'TRACE', 'UNITY_ASSERTIONS'} if modules else set()),
              f'The symbols of a {build}: {sorted(symbols)}')
    write(package / 'Runtime/a.cs')

    # Without a project that compiled the packages, and with an older package.
    editor.assemblies, editor.packages = None, {}
    errors, skips, text = compiled(repository, editor, out)
    check(not errors and sorted(skips) == ['unity-compile.Main package:com.unity.splines', f'unity-compile.Main.Urp package:{URP}'] and
          f'Main.Urp: not compiled, without {URP} (WITH_URP)' in text, f'Without packages: {errors} {skips}\n{text}')
    editor.assemblies, editor.packages = packages, {'com.unity.splines': '1.9', URP: '17.0.0-pre.1'}
    errors, skips, _ = compiled(repository, editor, out)
    check(not errors and not skips and '-define:WITH_SPLINES' not in (out / 'Main.rsp').read_text(encoding='utf-8') and (out / 'Main.Urp.dll').is_file(), f'An older package: {errors} {skips}')

    # A new assembly is found by itself; what this check cannot read is refused.
    write(package / 'Extra/new.asmdef', '{"name": "Extra", "references": ["A.Editor"], "includePlatforms": ["Editor"]}')
    write(package / 'Extra/x.cs', 'BROKEN')
    check([error[-40:] for error in compiled(repository, editor, out)[0]] == ['x.cs:1:1: error CS0002: broken (here): really'[-40:]], 'A new .asmdef is not compiled.')
    write(package / 'Extra/new.asmdef', '{"name": "Extra", "versionDefines": [{"name": "com.unity.splines", "expression": "[1.0,2.0)", "define": "X"}]}')
    refuses('A version range', lambda: compiled(repository, editor, out), "'[1.0,2.0)' is not handled")
    write(package / 'Extra/new.asmdef', '{"name": "Extra", "overrideReferences": true}')
    refuses('overrideReferences', lambda: compiled(repository, editor, out), 'overrideReferences is not handled')
    (package / 'x.asmdef').unlink()
    (package / 'Extra/new.asmdef').unlink()
    refuses('A source without an .asmdef', lambda: compiled(repository, editor, out), 'no .asmdef above this source')


def the_editor(folder: Path) -> None:
    new, old = unity_compile.engine_symbols('7000.0.0a16'), unity_compile.engine_symbols('6000.3.30f1')
    check({'UNITY_7000', 'UNITY_7000_0', 'UNITY_7000_0_0', 'UNITY_7000_0_OR_NEWER', 'UNITY_6000_7_OR_NEWER', 'UNITY_5_3_OR_NEWER', 'UNITY_EDITOR'} <= new
          and not {'UNITY_6000', 'UNITY_7000_1_OR_NEWER'} & new, f'The symbols of 7.0: {sorted(new)}')
    check({'UNITY_6000_3_30', 'UNITY_6000_0_OR_NEWER', 'UNITY_6000_3_OR_NEWER', 'UNITY_2023_3_OR_NEWER'} <= old and 'UNITY_6000_4_OR_NEWER' not in old, f'The symbols of 6.3: {sorted(old)}')
    unity_compile.hub_folder, hub = lambda: folder / 'hub', unity_compile.hub_folder
    unity_project.hub_folder = unity_compile.hub_folder
    templates, os.environ['LIBERAFX_UNITY_TEMPLATES'] = folder / 'templates', str(folder / 'templates')
    try:
        check(unity_compile.find_editor('6000.3') == '', 'An editor is found without any.')
        for name in ('6000.3.9f1', '6000.3.30f1', '6000.30.1f1', '7000.0.0b2', '7000.0.0a16', 'notes'):
            (folder / 'hub' / name).mkdir(parents=True)
        check([unity_compile.find_editor(line) for line in ('6000.3', '7000.0', '7000.1')] == ['6000.3.30f1', '7000.0.0b2', ''], 'The newest editor of a line is not the one chosen.')
        refuses('An editor without a compiler', lambda: Editor.open('6000.3.30f1'), 'no C# compiler')
        program = 'dotnet.exe' if processes.WINDOWS else 'dotnet'
        data = unity_project.editor_data('7000.0.0b2')
        write(data / 'DotNetSdk' / program), write(data / 'DotNetSdk/sdk/10.0.1/Roslyn/bincore/csc.dll')
        support = data / 'PlaybackEngines' / f"{'Windows' if processes.WINDOWS else 'Mac' if processes.MAC else 'Linux'}StandaloneSupport" / 'Variations'
        check(Editor.open('7000.0.0b2', unity_compile.PLAYER).player is None, 'Player support is found without any.')
        write(support / 'il2cpp/Managed/UnityEngine.CoreModule.dll'), write(support / 'coreclr/Managed/UnityEngine.CoreModule.dll')
        check(Editor.open('7000.0.0b2', unity_compile.PLAYER).player == support / 'coreclr/Managed', 'The engine modules of the player are not found.')
        check(Editor.open('7000.0.0b2').compiler[1].endswith('csc.dll') and Editor.open('7000.0.0b2').assemblies is None, 'The compiler of 7.0 is not found.')
        # The current template first, else the newest that is whole; one that is being built never counts.
        for stamp in ('20260101-000000', '20260102-000000', '20260103-000000.building'):
            write(templates / '7000.0.0b2' / stamp / 'Packages/packages-lock.json', '{"dependencies": {"p": {"version": "1.2.3"}}}')
            (templates / '7000.0.0b2' / stamp / 'Library/ScriptAssemblies').mkdir(parents=True)
        (templates / '7000.0.0b2/20260104-000000').mkdir()
        check(unity_template.compiled_packages('7000.0.0b2') == (templates / '7000.0.0b2/20260102-000000/Library/ScriptAssemblies', {'p': '1.2.3'}), 'The newest whole template is not used.')
        write(templates / '7000.0.0b2/current.txt', '20260101-000000\n')
        check(Editor.open('7000.0.0b2').assemblies == templates / '7000.0.0b2/20260101-000000/Library/ScriptAssemblies', 'The current template is not used first.')
    finally:
        unity_compile.hub_folder = unity_project.hub_folder = hub
        del os.environ['LIBERAFX_UNITY_TEMPLATES']


def the_command(folder: Path) -> None:
    """An editor that is not installed: named, and refused where no skip is allowed."""
    for strict, code, text in (('', 77, 'SKIP: no supported Unity is installed.'), ('1', 1, 'does not allow that')):
        done = subprocess.run([sys.executable, str(paths.REPOSITORY / 'Tools/Compile-UnityPackage.py'), '--output', str(folder / 'none'), '--editors', '1.2'],
                              capture_output=True, text=True, encoding='utf-8', env={**os.environ, 'LIBERAFX_REQUIRE_NO_SKIPS': strict})
        check(done.returncode == code and 'LIBERA-SKIP [unity-compile] {editor:1.2} no Unity 1.2 is installed' in done.stdout and text in done.stdout,
              f'No editor, strict "{strict}": exit {done.returncode}\n{done.stdout}{done.stderr}')


def main() -> int:
    with tempfile.TemporaryDirectory(dir=paths.scratch_root(), ignore_cleanup_errors=True) as folder:
        for part in (the_package, the_editor, the_command):
            (Path(folder).resolve() / part.__name__).mkdir()
            part(Path(folder).resolve() / part.__name__)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: what is compiled of the Unity package, with which symbols and references, and what is skipped.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())

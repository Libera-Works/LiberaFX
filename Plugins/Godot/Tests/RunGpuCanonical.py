"""Compares Godot's own shader run of the canonical GPU programs with the reference values of Core.

  python RunGpuCanonical.py --artifact-directory C:/LiberaBuild/GodotCanonical --godot-executable C:/Godot/godot_console.exe
  python RunGpuCanonical.py --artifact-directory C:/LiberaBuild/GodotExport --export-only   # no Godot and no engine lock: the suite gpu-core

The artifact directory is made new; one that this script made before is replaced. Everything that .NET and Godot write goes
there, nothing into the checkout but the native library of its build rule. Takes the Godot engine lock."""
import argparse
import shutil
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

TESTS = Path(__file__).resolve().parent
REPOSITORY = TESTS.parents[2]
sys.path.insert(0, str(REPOSITORY / 'Tools'))
from liberatools import engine_lock, engine_run, files, memory_watch, processes

TEST_PROJECT = 'Converter/Gpu.Tests/LiberaFx.Converter.Gpu.Tests.csproj'
SOURCES = ('.cs', '.csproj', '.hlsl')
IMPORT = r'..\..\Tools\Packaging\Native\LiberaFxNative.targets'
PROJECT = '''config_version=5
[application]
config/name="LiberaFX GPU canonical verification"
[libera_fx]
runtime/keep_compute_shaders=false
[rendering]
renderer/rendering_method="mobile"
'''


def projects(repository: Path) -> list[Path]:
    """The test project and every project it references, directly or through another one."""
    found = [(repository / TEST_PROJECT).resolve()]
    for project in found:   # grows while it is read
        for reference in ElementTree.parse(project).iter('ProjectReference'):
            other = (project.parent / reference.get('Include').replace('\\', '/')).resolve()
            if other not in found:
                found.append(other)
    return found


def copy_sources(repository: Path, managed: Path) -> Path:
    """Copies the test project and the projects it references without bin and obj, each at its place in the repository, so that
    restore and build stay in the artifact directory. Returns the project."""
    for project in projects(repository):
        source = project.parent
        files = [file for file in source.rglob('*')
                 if file.suffix in SOURCES and file.is_file() and not {'bin', 'obj'} & set(file.relative_to(source).parts)]
        # A project may also take in a file from elsewhere: a shader that it reads, the recorded results of the formulas (#395).
        elsewhere = [name for element in ElementTree.parse(project).iter() if element.tag in ('EmbeddedResource', 'None')
                     for name in (element.get('Include') or '').split(';') if name]
        files += [file.resolve() for name in elsewhere for file in source.glob(name.replace('\\', '/'))]
        for file in files:
            copy = managed / file.relative_to(repository.resolve())
            copy.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(file, copy)
    # #291: the tests read their expected values from Core (liberafx_native). The copied project imports the checkout's native
    # build rule, so the library is built (incrementally, under its lock) in the checkout and copied beside the tests.
    project = managed / TEST_PROJECT
    text = project.read_bytes()
    if IMPORT.encode() not in text:
        raise engine_run.RunError(f'{project.name} no longer imports {IMPORT}.')
    project.write_bytes(text.replace(IMPORT.encode(), str(repository / 'Tools/Packaging/Native/LiberaFxNative.targets').encode()))
    return project


def private_variables(data: Path) -> dict[str, str]:
    folders = {'LIBERAFX_DATA_ROOT': data / 'liberafx', 'DOTNET_CLI_HOME': data / 'dotnet', 'APPDATA': data / 'appdata', 'LOCALAPPDATA': data / 'localappdata'}
    for folder in folders.values():
        folder.mkdir(parents=True)
    # Build servers of its own that end with the build: one that other builds share is not stopped with this run, and keeps working in the
    # project's folder, so that the next run cannot delete it.
    return {name: str(folder) for name, folder in folders.items()} | {
        'MSBUILDDISABLENODEREUSE': '1', 'DOTNET_CLI_USE_MSBUILD_SERVER': '0',
        'DOTNET_CLI_TELEMETRY_OPTOUT': '1', 'DOTNET_SKIP_FIRST_TIME_EXPERIENCE': '1', 'DOTNET_GENERATE_ASPNET_CERTIFICATE': 'false', 'DOTNET_NOLOGO': '1',
        'DOTNET_ADD_GLOBAL_TOOLS_TO_PATH': 'false'}   # else the first use of this DOTNET_CLI_HOME adds it to the user's PATH for good


def run(what: str, command: list[str], variables: dict[str, str]) -> None:
    ended = engine_run.wait(engine_run.start(command, env=engine_run.environment(variables)), 0)
    if not ended.passed:
        raise engine_run.RunError(f'{what} failed ({ended.text()}).')


def compare(artifact: Path, godot: Path | None, native: Path | None = None) -> None:
    """native: a finished liberafx_native; without it the checkout's own is built.
    godot None: only the copy, its build and the export, which fail minutes before an engine would start."""
    if godot and not godot.is_file():
        raise engine_run.RunError(f'There is no Godot executable {godot}.')
    project = artifact / 'godot-project'
    if artifact.exists() and not project.is_dir() and (not artifact.is_dir() or any(artifact.iterdir())):
        raise engine_run.RunError(f'{artifact} is not from this script; name a new folder.')
    engine_run.new_folder(artifact)
    project.mkdir()
    tests = copy_sources(REPOSITORY, artifact / 'managed')
    variables = private_variables(artifact / 'user-data')
    for file in (TESTS / 'gpu_canonical.gd', TESTS / 'gpu_particles.generated.gd', TESTS.parent / 'src/Gpu/Shaders/LiberaGpuParticle.cpp'):
        shutil.copy2(file, project)
    (project / 'project.godot').write_text(PROJECT, encoding='utf-8', newline='\n')
    if native:
        variables |= {'LiberaFxNative': str(native), 'LIBERAFX_NATIVE_TEST_LIBRARY': str(native)}
    # Release: the checkout has that liberafx_native already; Debug would compile Core once more (#430).
    run("The export of Core's reference values", ['dotnet', 'run', '-c', 'Release', '--project', str(tests), '--', '--export', str(project)], variables)
    if not godot:
        return
    with engine_lock.EngineLocks().held('godot', 'Godot GPU canonical comparison'):
        memory_watch.wait_for_memory('godot')
        run('The Godot GPU canonical comparison', [str(godot), *(['--console'] if processes.WINDOWS else []), '--path', str(project), '--rendering-method', 'mobile',
            '--rendering-driver', 'vulkan', '--audio-driver', 'Dummy', '--script', 'res://gpu_canonical.gd'], variables)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--artifact-directory', type=files.full_path, required=True)
    engine = parser.add_mutually_exclusive_group(required=True)
    engine.add_argument('--godot-executable', type=files.full_path)
    engine.add_argument('--export-only', action='store_true', help='without the comparison in Godot')
    parser.add_argument('--native', type=files.full_path, help='a finished liberafx_native, so that none is built')
    options = parser.parse_args()
    engine_run.open_output()
    try:
        compare(options.artifact_directory, options.godot_executable, options.native)
    except (engine_run.RunError, engine_lock.LockTimeout) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())

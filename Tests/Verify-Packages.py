"""Exports, stages and verifies the packages of this checkout with the commands a release uses. No engine starts.

  python Tests/Verify-Packages.py [--scratch-root <folder>] [--keep-scratch]

Core and Godot: the exported sources. Unity: the copy-ready package with a native library built from the export (Windows, because
every Unity package needs the Windows library). Unreal: the installer's checks and the plugin without binaries. Uncommitted
changes are allowed. All steps run, also after a failure; exits 1 when one failed."""
import argparse
import shutil
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Tools'))
from liberatools import engine_run, files, package_checks, packaging, paths, processes

VERSION = '2026.11.999'


def call(*command) -> None:
    words = [str(word) for word in command]
    if code := engine_run.wait(engine_run.start(words), 0).code:
        raise packaging.PackagingFailed(f"{' '.join(Path(word).name for word in words[:2])} failed (exit {code}); its message is above.")


def tool(script: str, *arguments) -> None:
    call(sys.executable, paths.REPOSITORY / script, *arguments)


def export(engine: str, output: Path) -> None:
    tool('Tools/Export-EngineSdk.py', '--engine', engine, '--output-directory', output, '--build-version', VERSION, '--allow-dirty')


def core(work: Path) -> str:
    export('Core', work / 'core')
    tool('Tests/Verify-EngineSdkPackaging.py', '--engine', 'Core', '--artifact-root', work / 'core')
    return 'the manifest and every file'


def unity(work: Path) -> str:
    artifact, build = work / 'unity', work / 'unity-build'
    artifact.mkdir()
    export('Unity', artifact / 'Source')
    shutil.copy2(artifact / 'Source/VERSION.json', artifact)
    call('cmake', '-S', artifact / 'Source/Core', '-B', build)
    call('cmake', '--build', build, '--config', 'Release', '--target', 'liberafx_native', 'liberafx_live_preview_shared', '--parallel', '4')
    native = artifact / 'Native/win-x64'
    native.mkdir(parents=True)
    for name in ('liberafx_native.dll', 'liberafx_live_preview.dll'):
        shutil.copy2(build / 'Release' / name, native)
    tool('Tools/Stage-CopyReadyEngineFolder.py', '--engine', 'Unity', '--artifact-root', artifact)
    tool('Tests/Verify-EngineSdkPackaging.py', '--engine', 'Unity', '--artifact-root', artifact)
    return 'exports and imports of the native libraries, .meta files, layout, the live preview for the editor only'


def godot(work: Path) -> str:
    export('Godot', work / 'godot')
    manifest = package_checks.check_manifest(work / 'godot', 'Godot')
    extension = (work / 'godot/Plugins/Godot/liberafx.gdextension').read_text(encoding='utf-8')
    if missing := [word for word in ('liberafx_godot_init', 'windows.debug.x86_64', 'windows.release.x86_64', 'linux.release.x86_64', 'macos.release.arm64') if word not in extension]:
        raise packaging.PackagingFailed(f"liberafx.gdextension lacks {', '.join(missing)}.")
    return f"{len(manifest['files'])} files"


def unreal(work: Path) -> str:
    tool('Tests/Verify-UnrealPluginPackaging.py', '--scratch-root', work.parent)
    tool('Tools/Build-UnrealBinaryPlugin.py', '--output-directory', work / 'unreal', '--dry-run', '--build-version', VERSION, '--allow-dirty')
    for descriptor in (work / 'unreal').glob(f'UE*/{packaging.PLUGIN}/{packaging.PLUGIN}.uplugin'):
        package_checks.check_unreal_descriptor(descriptor.read_bytes())
        return 'the installer and the plugin without binaries, which is off until a project turns it on'
    raise packaging.PackagingFailed('The dry run left no .uplugin.')


STEPS = {'Core SDK': core, 'Unity package': unity, 'Godot SDK': godot, 'Unreal plugin': unreal}


def run_step(name: str, step: Callable[[Path], str], work: Path) -> engine_run.Result:
    print(f'==> {name}')
    begin, result, detail = time.monotonic(), 'PASS', ''
    if step is unity and not processes.WINDOWS:
        result, detail = 'SKIP', 'needs the native library of Windows'
    else:
        try:
            detail = step(work)
        except (packaging.PackagingFailed, OSError, ValueError, KeyError) as error:
            result, detail = 'FAIL', str(error)
    print(f'    {result} {detail}')
    return engine_run.Result(name, result, round(time.monotonic() - begin), detail)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scratch-root', type=files.full_path, default=Path(tempfile.gettempdir()), help='where the packages are made (default: the temp folder)')
    parser.add_argument('--keep-scratch', action='store_true')
    options = parser.parse_args()
    engine_run.open_output()
    options.scratch_root.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='lfx-verify-', dir=options.scratch_root))
    try:
        with processes.children_end_with_me():
            results = [run_step(name, step, work) for name, step in STEPS.items()]
    finally:
        if options.keep_scratch:
            print(f'The packages are in {work}')
        else:
            files.remove_tree(work, ignore_errors=True)
    engine_run.print_table([{'Package': entry.test, 'Result': entry.result, 'Seconds': entry.seconds, 'Detail': entry.detail} for entry in results])
    return int(any(entry.result == 'FAIL' for entry in results))


if __name__ == '__main__':
    sys.exit(main())

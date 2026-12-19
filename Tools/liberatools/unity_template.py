"""Warmed Unity project templates (#238).

A fresh Unity copy spends about 45 minutes importing and compiling the package's shader variants (LiberaShaderWarmup) before
its first verification. A template is one complete, warmed project per Unity editor version, kept read-only under
LIBERAFX_UNITY_TEMPLATES (default .unity-templates in the test workspace)/<editor>/<stamp>. Staging seeds a new project (one
with no Library) from it; the package is then staged over the copy as usual, so the Editor reimports and recompiles only what
changed since the template was built.

Why seeding from a template does not break imports the way copying another agent's Library did ("Failed to add object of type
LiberaFxSpawnableAsset", URP "Incorrect path"): that copied a Library into a different project. Its artifact database pointed
at GUIDs from .meta files Unity had generated in the other project (the package's untracked .meta files get new GUIDs per
project) and at a package cache resolved for another manifest. A template is copied whole, Library together with the Assets,
.meta files, Packages and ProjectSettings it was imported from, so the copy is the same project at another path, which is how
Unity expects a project to move; and it is used only when the editor version (with revision) and the Packages/manifest.json
hash match. Then the staged package is an ordinary edit.
A template is rebuilt when it is missing, built by another recipe (the packages staging adds), too old, or marked broken: the
warm-up of a seeded copy that logs an import error marks it (import_errors), and its build is rejected when its own logs show
one."""
import ctypes
import datetime
import hashlib
import json
import os
import re
import subprocess
import time
from pathlib import Path

from . import engine_lock, files, paths, processes
from .test_skips import read_log

RECIPE = 2   # bump when the build steps below change (2: Linear colour space, #282)
MARKER = '.libera-template.json'
URP = 'com.unity.render-pipelines.universal'
_VERSION = r'\d{4}\.\d+\.\d+[abfpx]\d+'
_IMPORT_ERRORS = re.compile('|'.join((
    'Failed to add object of type', 'Incorrect path', 'asset database (is )?corrupt', 'ArtifactDB.*(corrupt|failed to open)',
    'Failed to load the artifact')), re.IGNORECASE)
# The shader warm-up decides what a template has compiled (#253: the cloned kernels, synchronous passes), so a change to it
# makes the old templates stale too (#260): its text is part of the recipe.
_WARMUP = paths.REPOSITORY / 'Runtime/Integrations/Unity/Editor/Tests/LiberaShaderWarmup.cs'


def template_root() -> Path:
    given = os.environ.get('LIBERAFX_UNITY_TEMPLATES')
    return Path(given) if given else paths.workspace_or_temp('.unity-templates', 'liberafx-unity-templates')


def _read_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding='utf-8-sig'))


def _write_json(path: Path, value: dict) -> None:
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def _now_text() -> str:
    return datetime.datetime.now().astimezone().isoformat()


def _age(text: str) -> datetime.timedelta:
    return datetime.datetime.now().astimezone() - datetime.datetime.fromisoformat(text).astimezone()


# --- The editor and its packages ---------------------------------------------------------------------------------
def _product_version(program: Path) -> str:
    """The product version in a Windows program's file properties."""
    if not processes.WINDOWS:
        return ''
    version = ctypes.WinDLL('version')
    size = version.GetFileVersionInfoSizeW(str(program), None)
    data = ctypes.create_string_buffer(size or 1)
    value, length = ctypes.c_void_p(), ctypes.c_uint()
    if not size or not version.GetFileVersionInfoW(str(program), 0, size, data):
        return ''
    if not version.VerQueryValueW(data, r'\VarFileInfo\Translation', ctypes.byref(value), ctypes.byref(length)) or length.value < 4:
        return ''
    language, page = ctypes.cast(value, ctypes.POINTER(ctypes.c_ushort))[:2]
    name = rf'\StringFileInfo\{language:04x}{page:04x}\ProductVersion'
    if not version.VerQueryValueW(data, name, ctypes.byref(value), ctypes.byref(length)) or not length.value:
        return ''
    return ctypes.wstring_at(value)


def editor_version(unity_exe: Path) -> str:
    """From the Hub path (.../Editor/6000.3.30f1/Editor/Unity.exe), else the program's product version, else ''."""
    if match := re.search(rf'[\\/]({_VERSION})[\\/]', str(unity_exe)):
        return match[1]
    match = re.match(_VERSION, _product_version(unity_exe))
    return match[0] if match else ''


def _built_in_packages(editor: str) -> Path:
    """Where a Unity installed by the Hub keeps the packages it brings along."""
    inside = 'Resources/PackageManager/BuiltInPackages'
    if processes.WINDOWS:
        return Path(os.environ.get('ProgramFiles', 'C:/Program Files')) / 'Unity/Hub/Editor' / editor / 'Editor/Data' / inside
    if processes.MAC:
        return Path('/Applications/Unity/Hub/Editor') / editor / 'Unity.app/Contents' / inside
    return Path.home() / 'Unity/Hub/Editor' / editor / 'Editor/Data' / inside


def added_packages(editor: str) -> dict[str, str]:
    """The packages the verifications need beyond a new project's defaults (stage-unity says why)."""
    packages = {'com.unity.splines': '2.9.2'}
    urp = _built_in_packages(editor) / URP / 'package.json'
    if editor and urp.is_file():
        packages[URP] = _read_json(urp)['version']
    return packages


def _hash_manifest(manifest: dict) -> str:
    """Hash of the manifest's dependencies (sorted), so formatting does not matter."""
    lines = [f'{name}={version}' for name, version in sorted(manifest.get('dependencies', {}).items(), key=lambda item: item[0].lower())]
    if manifest.get('scopedRegistries'):
        lines.append(json.dumps(manifest['scopedRegistries'], ensure_ascii=False, separators=(',', ':')))
    return hashlib.sha256('\n'.join(lines).encode()).hexdigest()


def manifest_hash(path: Path) -> str:
    return _hash_manifest(_read_json(path)) if path.is_file() else ''


def manifest_hash_after_staging(path: Path, editor: str) -> str:
    """The hash once staging has added its packages (entries already there are kept)."""
    manifest = _read_json(path)
    manifest['dependencies'] = {**added_packages(editor), **manifest.get('dependencies', {})}
    return _hash_manifest(manifest)


def recipe_hash(editor: str) -> str:
    warmup = hashlib.sha256(_WARMUP.read_bytes()).hexdigest()[:16].upper() if _WARMUP.is_file() else 'none'
    text = f'recipe={RECIPE};warmup={warmup};' + ';'.join(f'{name}={version}' for name, version in added_packages(editor).items())
    return hashlib.sha256(text.encode()).hexdigest()[:16]


def import_errors(log: Path) -> list[str]:
    """Lines of a Unity log that show a broken Library (a template that must not be used); the first five."""
    return [line.strip() for line in read_log(log) if _IMPORT_ERRORS.search(line)][:5] if log.is_file() else []


# --- Finding and building one ------------------------------------------------------------------------------------
def find_template(editor: str, max_age_days: float = 7) -> tuple[dict | None, str]:
    """The usable template for this editor (template.json with its path), or None and the reason."""
    folder = template_root() / editor
    current = folder / 'current.txt'
    if not current.is_file():
        return None, 'no template yet'
    stamp = current.read_text(encoding='utf-8-sig').strip()
    path = folder / stamp
    if not (path / 'template.json').is_file():
        return None, f'template {stamp} is incomplete'
    info = _read_json(path / 'template.json')
    broken = folder / f'broken-{stamp}.txt'
    if broken.is_file():
        why = f'is marked broken: {broken.read_text(encoding="utf-8-sig").strip()}'
    elif info.get('editorVersion') != editor:
        why = f'is for editor {info.get("editorVersion")}'
    elif info.get('recipe') != recipe_hash(editor):
        why = 'was built by another recipe (packages or the shader warm-up changed)'
    elif info.get('manifestHash') != manifest_hash(path / 'Packages/manifest.json'):
        why = 'has a changed Packages/manifest.json'
    elif not (path / 'Library/ArtifactDB').exists():
        why = 'has no Library'
    elif max_age_days > 0 and _age(info['built']) > datetime.timedelta(days=max_age_days):
        why = f'is older than {max_age_days:g} days'
    else:
        return {**info, 'path': str(path)}, ''
    return None, f'template {stamp} {why}'


def _run_unity(unity_exe: Path, arguments: list[str], log: Path, timeout_seconds: float) -> None:
    process = subprocess.Popen([str(unity_exe), *arguments, '-logFile', str(log)], **processes.hidden_window())
    try:
        code = process.wait(timeout_seconds)
    except subprocess.TimeoutExpired:
        processes.stop_tree(process.pid)
        process.wait()
        raise RuntimeError(f'Unity timed out after {timeout_seconds:g}s; see {log}') from None
    if code:
        raise RuntimeError(f'Unity exited with {code}; see {log}')


def _stage(repo: Path, project: Path, native_dll: str) -> None:
    """Stages the package without a template. PowerShell until stage 2 of #315 ports the script."""
    script = paths.REPOSITORY / '.agents/skills/liberafx-local-test-suites/scripts/stage-unity.ps1'
    command = ['pwsh', '-NoProfile', '-File', str(script), '-Repo', str(repo), '-UnityProject', str(project), '-Template', 'none']
    if native_dll:
        command += ['-NativeDll', native_dll]
    code = subprocess.run(command).returncode
    if code:
        raise RuntimeError(f'stage-unity.ps1 failed with {code}')


def build_template(unity_exe: Path, repo: Path, native_dll: str = '', warmup_timeout_seconds: float = 7200) -> dict:
    """A new project, the package staged into it, the shader warm-up run to the end, then made read-only. Holds every Unity
    slot (#269): a template is what other Unity runs copy, so nothing else runs Unity while it is built."""
    editor = editor_version(unity_exe)
    if not editor:
        raise RuntimeError(f'Cannot tell the editor version of {unity_exe}')
    asked = datetime.datetime.now().astimezone()
    with engine_lock.EngineLocks().held('unity', f'Unity template build ({editor})', exclusive=True):
        ready, _ = find_template(editor, 0)
        if ready and datetime.datetime.fromisoformat(ready['built']).astimezone() > asked:
            return ready   # another run built a good template while this one waited for the slots
        return _build(unity_exe, editor, repo, native_dll, warmup_timeout_seconds)


def _build(unity_exe: Path, editor: str, repo: Path, native_dll: str, warmup_timeout_seconds: float) -> dict:
    folder = template_root() / editor
    stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
    build, logs = folder / f'{stamp}.building', folder / f'{stamp}-logs'
    logs.mkdir(parents=True, exist_ok=True)
    begin = time.monotonic()
    print(f'Building the Unity {editor} template in {build} (logs {logs})', flush=True)
    try:
        _run_unity(unity_exe, ['-batchmode', '-quit', '-createProject', str(build)], logs / 'create.log', 1800)
        created = time.monotonic() - begin
        _stage(repo, build, native_dll)
        warmup = ['-batchmode', '-projectPath', str(build), '-force-d3d11', '-executeMethod', 'LiberaFx.Unity.Editor.LiberaShaderWarmup.Run']
        if int(editor.split('.')[0]) >= 7000:
            warmup.append('-enable-builtin-rp-fallback')
        _run_unity(unity_exe, warmup, logs / 'warmup.log', warmup_timeout_seconds)
        errors = import_errors(logs / 'create.log') + import_errors(logs / 'warmup.log')
        if errors:
            raise RuntimeError(f"the template's own import logged errors: {' | '.join(errors)}")
        for transient in ('Logs', 'Temp', 'UserSettings/Layouts'):
            files.remove_tree(build / transient, ignore_errors=True)
        done = re.findall('LIBERA-WARMUP done: (.*)', '\n'.join(read_log(logs / 'warmup.log')))
        commit = subprocess.run(['git', '-C', str(repo), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        seconds = round(time.monotonic() - begin)
        _write_json(build / 'template.json', {
            'editorVersion': editor, 'recipe': recipe_hash(editor), 'manifestHash': manifest_hash(build / 'Packages/manifest.json'),
            'built': _now_text(), 'repoCommit': commit, 'createSeconds': round(created), 'totalSeconds': seconds,
            'warmup': done[-1] if done else ''})
        files.set_read_only(build)
        build.rename(folder / stamp)
        (folder / 'current.txt').write_text(stamp + '\n', encoding='utf-8')
        print(f'Unity {editor} template {stamp} built in {seconds}s', flush=True)
    except (OSError, RuntimeError) as error:
        files.remove_tree(build, ignore_errors=True)
        raise RuntimeError(f'Unity {editor} template build failed: {error}') from error
    # Older templates go once nothing can still be copying them (a day old).
    for old in folder.iterdir():
        if old.is_dir() and old.name != stamp and not old.name.endswith('-logs') and time.time() - old.stat().st_mtime > 86400:
            files.remove_tree(old, ignore_errors=True)
    template, reason = find_template(editor, 0)
    if not template:
        raise RuntimeError(f'The Unity {editor} template that was just built cannot be used: {reason}')
    return template


# --- Using one ---------------------------------------------------------------------------------------------------
def copy_template(template: dict, project: Path) -> None:
    """Copies the whole template project into project (which has no Library), writable, and records where it came from in
    <project>/.libera-template.json for the warm-up's broken-template check. Library/Bee is left out: its build graph (*.dag)
    holds absolute paths into the folder the template was built in (<stamp>.building), so a copy whose package scripts changed
    failed with "Scripts have compiler errors" (DirectoryNotFoundException under .building, no CS errors). Unity rebuilds Bee
    from the copied script assemblies; the imported assets and the shader cache are kept."""
    files.copy_tree(Path(template['path']), project, skip=('template.json', 'Library/Bee'))
    _write_json(project / MARKER, {'template': template['path'], 'editorVersion': template['editorVersion'], 'seeded': _now_text()})


def mark_broken(project: Path, errors: list[str]) -> str:
    """When a seeded project's warm-up logged import errors: marks its template broken (the next staging rebuilds it) and
    returns the template's path, or '' when the project was not seeded."""
    marker = project / MARKER
    if not marker.is_file():
        return ''
    template = Path(_read_json(marker)['template'])
    (template.parent / f'broken-{template.name}.txt').write_text('\n'.join([f'{_now_text()} {project}', *errors]) + '\n', encoding='utf-8')
    marker.unlink()
    return str(template)


def seed_project(unity_exe: Path, repo: Path, project: Path, native_dll: str, rebuild: bool, max_age_days: float) -> None:
    """Seeds a project that has no Library yet from the template of its editor version, building the template first when there
    is no usable one (about 45 minutes, once per editor version). A project whose Packages/manifest.json would differ from
    the template's after staging is not seeded."""
    if (project / 'Library').exists():
        return
    editor = editor_version(unity_exe)
    if not editor:
        print(f'No template: cannot tell the editor version of {unity_exe}')
        return
    template, reason = (None, 'rebuild requested') if rebuild else find_template(editor, max_age_days)
    if not template:
        print(f'Unity {editor} template: {reason}; building it', flush=True)
        template = build_template(unity_exe, repo, native_dll)
    manifest = project / 'Packages/manifest.json'
    if manifest.is_file() and manifest_hash_after_staging(manifest, editor) != template['manifestHash']:
        print("Not seeded from the template: this project's Packages/manifest.json differs from the template's")
        return
    begin = time.monotonic()
    copy_template(template, project)
    print(f"Seeded {project} from the Unity {editor} template {template['path']} in {time.monotonic() - begin:.0f}s")

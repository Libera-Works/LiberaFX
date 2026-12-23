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
from .unity_project import added_packages, batch_arguments, editor_program, editor_version, read_json, shader_compiler_time, stage_package, write_json

RECIPE = 2   # bump when the build steps below change (2: Linear colour space, #282)
MARKER = '.libera-template.json'
WARMUP_METHOD = 'LiberaFx.Unity.Editor.LiberaShaderWarmup.Run'
_IMPORT_ERRORS = re.compile('|'.join((
    'Failed to add object of type', 'Incorrect path', 'asset database (is )?corrupt', 'ArtifactDB.*(corrupt|failed to open)',
    'Failed to load the artifact')), re.IGNORECASE)
# The shader warm-up decides what a template has compiled (#253: the cloned kernels, synchronous passes), so a change to it
# makes the old templates stale too (#260): its text is part of the recipe.
_WARMUP = paths.REPOSITORY / 'Plugins/Unity/Editor/Tests/LiberaShaderWarmup.cs'


def template_root() -> Path:
    given = os.environ.get('LIBERAFX_UNITY_TEMPLATES')
    return Path(given) if given else paths.workspace_or_temp('.unity-templates', 'liberafx-unity-templates')


def _now_text() -> str:
    return datetime.datetime.now().astimezone().isoformat()


def _age(text: str) -> datetime.timedelta:
    return datetime.datetime.now().astimezone() - datetime.datetime.fromisoformat(text).astimezone()


# --- What a template depends on -----------------------------------------------------------------------------------
def _hash_manifest(manifest: dict) -> str:
    """Hash of the manifest's dependencies (sorted), so formatting does not matter."""
    lines = [f'{name}={version}' for name, version in sorted(manifest.get('dependencies', {}).items(), key=lambda item: item[0].lower())]
    if manifest.get('scopedRegistries'):
        lines.append(json.dumps(manifest['scopedRegistries'], ensure_ascii=False, separators=(',', ':')))
    return hashlib.sha256('\n'.join(lines).encode()).hexdigest()


def manifest_hash(path: Path) -> str:
    return _hash_manifest(read_json(path)) if path.is_file() else ''


def manifest_hash_after_staging(path: Path, editor: str) -> str:
    """The hash once staging has added its packages (entries already there are kept)."""
    manifest = read_json(path)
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
    info = read_json(path / 'template.json')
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
    process = subprocess.Popen([str(unity_exe), *arguments, '-logFile', str(log)],
                               env={**os.environ, **shader_compiler_time()}, **processes.hidden_window())
    try:
        code = process.wait(timeout_seconds)
    except subprocess.TimeoutExpired:
        processes.stop_tree(process.pid)
        process.wait()
        raise RuntimeError(f'Unity timed out after {timeout_seconds:g}s; see {log}') from None
    if code:
        raise RuntimeError(f'Unity exited with {code}; see {log}')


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
        stage_package(repo, build, Path(native_dll) if native_dll else None)
        _run_unity(unity_exe, batch_arguments(build, WARMUP_METHOD, int(editor.split('.')[0]), draws=True), logs / 'warmup.log', warmup_timeout_seconds)
        errors = import_errors(logs / 'create.log') + import_errors(logs / 'warmup.log')
        if errors:
            raise RuntimeError(f"the template's own import logged errors: {' | '.join(errors)}")
        for transient in ('Logs', 'Temp', 'UserSettings/Layouts'):
            files.remove_tree(build / transient, ignore_errors=True)
        done = re.findall('LIBERA-WARMUP done: (.*)', '\n'.join(read_log(logs / 'warmup.log')))
        commit = subprocess.run(['git', '-C', str(repo), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        seconds = round(time.monotonic() - begin)
        write_json(build / 'template.json', {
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


# --- The compiled packages alone ---------------------------------------------------------------------------------
def _packages_project(editor: str) -> Path:
    text = ';'.join(f'{name}={version}' for name, version in sorted(added_packages(editor).items()))
    return template_root() / editor / f'packages-{hashlib.sha256(text.encode()).hexdigest()[:16]}'


def _has_packages(found: tuple[Path, dict[str, str]] | None, editor: str) -> bool:
    return found is not None and added_packages(editor).items() <= found[1].items()


def make_packages(editor: str) -> None:
    """Makes sure that compiled_packages has every package the verifications need, in its version. A change that adds a package would
    otherwise wait for a new template, which nothing makes before a Unity run seeds a new project. One start of Unity on a project
    that has these packages and nothing of LIBERA FX, so it also works while the package does not compile."""
    if _has_packages(compiled_packages(editor), editor):
        return
    target = _packages_project(editor)
    with engine_lock.EngineLocks().held('unity', f'Unity packages project ({editor})'):
        if target.is_dir():   # another run made it meanwhile
            return
        build, log = target.with_name(f'{target.name}.building'), target.with_name(f'{target.name}.log')
        files.remove_tree(build, ignore_errors=True)
        (build / 'Assets').mkdir(parents=True)
        (build / 'Packages').mkdir()
        write_json(build / 'Packages/manifest.json', {'dependencies': added_packages(editor)})
        begin = time.monotonic()
        print(f'Unity {editor}: no project has compiled {", ".join(added_packages(editor))} yet; one start of the editor does (log {log})', flush=True)
        try:
            _run_unity(editor_program(editor), ['-batchmode', '-nographics', '-quit', '-projectPath', str(build)], log, 1800)
            if not _has_packages(_packages_of(build), editor):
                raise RuntimeError(f'Unity ended without compiling the packages; see {log}')
            for part in build.iterdir():   # only what compiled_packages reads
                if part.name not in ('Library', 'Packages'):
                    files.remove_tree(part)
            for part in (build / 'Library').iterdir():
                if part.name != 'ScriptAssemblies':
                    files.remove_tree(part) if part.is_dir() else files.remove_file(part)
            build.rename(target)
        except (OSError, RuntimeError) as error:
            files.remove_tree(build, ignore_errors=True)
            raise RuntimeError(f'Unity {editor} packages project failed: {error}') from error
        print(f'Unity {editor}: packages compiled in {time.monotonic() - begin:.0f}s', flush=True)


def _packages_of(project: Path) -> tuple[Path, dict[str, str]] | None:
    assemblies, lock = project / 'Library/ScriptAssemblies', project / 'Packages/packages-lock.json'
    if not assemblies.is_dir() or not lock.is_file():
        return None
    return assemblies, {name: entry['version'] for name, entry in read_json(lock)['dependencies'].items()}


def compiled_packages(editor: str) -> tuple[Path, dict[str, str]] | None:
    """The compiled assemblies of a project of this editor, and the version of each package it resolved: the first that has every
    package the verifications need, else the first there is. Any template will do, however old or broken its imported assets are:
    the package versions come with the editor. Only to read."""
    folder = template_root() / editor
    current = folder / 'current.txt'
    stamps = sorted((path.name for path in folder.glob('*') if re.fullmatch(r'\d+-\d+', path.name)), reverse=True)
    if current.is_file():   # older ones may be deleted at any moment
        stamps.insert(0, current.read_text(encoding='utf-8-sig').strip())
    there = [found for name in [*stamps, _packages_project(editor).name] if (found := _packages_of(folder / name))]
    return next((found for found in there if _has_packages(found, editor)), there[0] if there else None)


# --- Using one ---------------------------------------------------------------------------------------------------
def copy_template(template: dict, project: Path) -> None:
    """Copies the whole template project into project (which has no Library), writable, and records where it came from in
    <project>/.libera-template.json for the warm-up's broken-template check. Library/Bee is left out: its build graph (*.dag)
    holds absolute paths into the folder the template was built in (<stamp>.building), so a copy whose package scripts changed
    failed with "Scripts have compiler errors" (DirectoryNotFoundException under .building, no CS errors). Unity rebuilds Bee
    from the copied script assemblies; the imported assets and the shader cache are kept."""
    files.copy_tree(Path(template['path']), project, skip=('template.json', 'Library/Bee'))
    write_json(project / MARKER, {'template': template['path'], 'editorVersion': template['editorVersion'], 'seeded': _now_text()})


def mark_broken(project: Path, errors: list[str]) -> str:
    """When a seeded project's warm-up logged import errors: marks its template broken (the next staging rebuilds it) and
    returns the template's path, or '' when the project was not seeded."""
    marker = project / MARKER
    if not marker.is_file():
        return ''
    template = Path(read_json(marker)['template'])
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

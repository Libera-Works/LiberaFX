"""Checks the warmed Unity template logic (Tools/liberatools/unity_template.py, #238) without starting Unity: which template is
used, when one is refused, seeding a copy, marking a template broken, and the project of compiled packages alone."""
import datetime
import json
import os
import stat
import sys
import tempfile
from pathlib import Path

from liberatools import files, paths, processes, unity_project, unity_template as templates

# An editor with no Hub install: the package list is the splines package alone, so the test runs on any machine.
EDITOR = '6000.0.99f1'
failures: list[str] = []


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)


def write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    return path


def is_read_only(path: Path) -> bool:
    return not path.stat().st_mode & stat.S_IWUSR


def run(root: Path) -> None:
    check(templates.editor_version(Path('C:/Program Files/Unity/Hub/Editor/6000.3.30f1/Editor/Unity.exe')) == '6000.3.30f1', 'Editor version from a Hub path.')
    check(templates.editor_version(Path(sys.executable)) == '', 'A program that is no Unity has no editor version.')
    if processes.WINDOWS:
        version = unity_project._product_version(Path(sys.executable))
        check(version.startswith('3.'), f'The product version in a program file is read ({version}).')
    template, reason = templates.find_template(EDITOR)
    check(template is None and reason == 'no template yet', f'Reason without a template: {reason}')

    # A fake built template.
    stamp = '20261215-120000'
    home = root / 'templates' / EDITOR
    path = home / stamp
    manifest = write(path / 'Packages/manifest.json', '{ "dependencies": { "com.unity.ugui": "2.0.0", "com.unity.splines": "2.9.2" } }')
    database = write(path / 'Library/ArtifactDB/db', 'warm')
    write(path / 'Library/Bee/graph.dag', 'absolute paths of the template')
    write(path / 'Assets/LiberaFx/Generated.cs.meta', 'meta')
    (path / 'ProjectSettings').mkdir()
    old = datetime.datetime(2026, 12, 1).timestamp()
    os.utime(database, (old, old))

    def describe(**changes) -> None:
        info = {'editorVersion': EDITOR, 'recipe': templates.recipe_hash(EDITOR), 'manifestHash': templates.manifest_hash(manifest),
                'built': datetime.datetime.now().astimezone().isoformat(), **changes}
        write(path / 'template.json', json.dumps(info))
    # The PowerShell version gave this hash: another value would throw away every template on the machine.
    check(templates.manifest_hash(manifest) == 'b3cdb78394ebdfa49066e0df4e671b32e7e7c4a61f5a045c45d94e7239ddfcbe', f'The hash of a manifest changed: {templates.manifest_hash(manifest)}')
    write(home / 'current.txt', stamp + '\n')
    for changes, words in (({'editorVersion': '6000.0.98f1'}, 'is for editor 6000.0.98f1'), ({'recipe': 'other'}, 'another recipe'),
                           ({'built': '2026-12-01T10:00:00.1234567+09:00'}, 'older than 7 days')):
        describe(**changes)
        template, reason = templates.find_template(EDITOR)
        check(template is None and words in reason, f'A template with {changes} must be refused ({reason}).')
    check(templates.find_template(EDITOR, 0)[0] is not None, 'Without an age limit an old template is fine.')
    describe()
    files.set_read_only(path)

    found, reason = templates.find_template(EDITOR)
    check(found is not None and Path(found['path']) == path, f'A valid template must be found ({reason}).')
    check(templates.find_template('6000.0.98f1')[0] is None, 'Another editor version must not use it.')

    # A project made with -createProject whose manifest becomes the template's once the packages are added.
    fresh = write(root / 'fresh/Packages/manifest.json', '{"dependencies":{"com.unity.ugui":"2.0.0"}}')
    check(templates.manifest_hash_after_staging(fresh, EDITOR) == found['manifestHash'], 'A matching new project must match after staging.')
    write(fresh, '{"dependencies":{"com.unity.ugui":"2.0.0","com.unity.inputsystem":"1.8.0"}}')
    check(templates.manifest_hash_after_staging(fresh, EDITOR) != found['manifestHash'], 'A project with other packages must not match.')

    # Seeding as staging does it: a writable copy without template.json, with the seed marker.
    unity = Path(f'C:/Unity/Hub/Editor/{EDITOR}/Editor/Unity.exe')
    templates.seed_project(unity, root, root / 'fresh', '', False, 7)
    check(not (root / 'fresh/Library').exists(), 'A project with other packages is not seeded.')
    project = root / 'project'
    templates.seed_project(unity, root, project, '', False, 7)
    copied = project / 'Library/ArtifactDB/db'
    check(not is_read_only(copied), 'A seeded copy must be writable.')
    check(copied.stat().st_mtime == old, 'A copied file keeps its time.')
    check((project / 'Assets/LiberaFx/Generated.cs.meta').is_file(), 'The generated .meta files come with the Library.')
    check((project / 'ProjectSettings').is_dir(), 'Empty folders come along.')
    check(not (project / 'template.json').exists(), 'template.json stays in the template.')
    check(not (project / 'Library/Bee').exists(), 'Library/Bee stays in the template.')
    check((project / templates.MARKER).is_file(), 'The seed marker is written.')
    check(is_read_only(path / 'Library/ArtifactDB/db'), 'The template stays read-only.')
    write(copied, 'in use')
    templates.seed_project(unity, root, project, '', False, 7)
    check(copied.read_text() == 'in use', 'A project that has a Library is never seeded again.')

    # Import errors in a seeded copy's log mark the template broken; a later lookup refuses it.
    errors = templates.import_errors(write(root / 'warmup.log', 'Start importing Assets/LiberaFx/Samples/Spawn.asset\n'
                                           'Failed to add object of type LiberaFxSpawnableAsset\nAssetDatabase: asset database is corrupt\ndone\n'))
    check(len(errors) == 2, f'Import errors found: {errors}')
    check(templates.import_errors(write(root / 'clean.log', 'nothing wrong here\n')) == [], 'A clean log has no import errors.')
    check(templates.import_errors(root / 'missing.log') == [], 'Nor has one that is not there.')
    check(templates.mark_broken(project, errors) == str(path), 'The seeded project names its template.')
    check(not (project / templates.MARKER).exists(), 'The seed marker is removed.')
    check(templates.mark_broken(project, errors) == '', 'A project that was not seeded marks nothing.')
    template, reason = templates.find_template(EDITOR)
    check(template is None and 'marked broken' in reason, f'A broken template must not be used ({reason}).')
    (home / f'broken-{stamp}.txt').unlink()

    # A manifest edited in place.
    manifest.chmod(stat.S_IRWXU)
    write(manifest, '{ "dependencies": { "com.unity.ugui": "2.0.1", "com.unity.splines": "2.9.2" } }')
    template, reason = templates.find_template(EDITOR)
    check(template is None and 'manifest' in reason, f'A changed template manifest must be refused ({reason}).')


def packages_alone(root: Path) -> None:
    """A change adds a package that no template has compiled: one start of Unity compiles the packages."""
    editor = '6000.0.98f1'
    home = root / 'templates' / editor
    old = home / '20261215-120000'
    write(old / 'Packages/packages-lock.json', '{"dependencies": {"com.unity.splines": {"version": "2.8.0"}}}')
    (old / 'Library/ScriptAssemblies').mkdir(parents=True)
    starts, resolved = [], {'com.unity.splines': '2.9.2', 'com.unity.mathematics': '1.3.3'}

    def unity(program: Path, arguments: list[str], log: Path, timeout_seconds: float) -> None:
        project = Path(arguments[arguments.index('-projectPath') + 1])
        starts.append(json.loads((project / 'Packages/manifest.json').read_text(encoding='utf-8')))
        if not resolved:
            raise RuntimeError('Unity exited with 1')
        write(project / 'Packages/packages-lock.json', json.dumps({'dependencies': {name: {'version': version} for name, version in resolved.items()}}))
        for file in ('ScriptAssemblies/Unity.Splines.dll', 'ArtifactDB', 'Bee/graph.dag'):
            write(project / 'Library' / file, '')
        write(project / 'ProjectSettings/ProjectVersion.txt', '')
        write(project / '.vsconfig', '')   # Unity leaves files beside the folders too
    templates._run_unity, real = unity, templates._run_unity
    try:
        good, resolved = resolved, {}
        try:
            templates.make_packages(editor)
            check(False, 'A Unity that fails is no error.')
        except RuntimeError as error:
            check('Unity exited with 1' in str(error), f'The reason of the failure: {error}')
        check(sorted(path.name for path in home.iterdir() if path.is_dir()) == [old.name], 'A failed start leaves its project behind.')
        check(templates.compiled_packages(editor)[1] == {'com.unity.splines': '2.8.0'}, 'Without the packages the old template still serves.')
        resolved = good
        templates.make_packages(editor)
        assemblies, versions = templates.compiled_packages(editor)
        check(versions == good and [file.name for file in assemblies.iterdir()] == ['Unity.Splines.dll'], f'The new packages are used: {versions}')
        project = assemblies.parents[1]
        check(sorted(path.name for path in (*project.iterdir(), *(project / 'Library').iterdir())) == ['Library', 'Packages', 'ScriptAssemblies'], 'Only the packages stay.')
        templates.make_packages(editor)
        check(starts == [{'dependencies': {'com.unity.splines': '2.9.2'}}] * 2, f'Unity starts once per set of packages, with these alone: {starts}')
        check(templates.find_template(editor)[0] is None, 'The packages alone are no template to seed a project from.')
        write(old / 'Packages/packages-lock.json', json.dumps({'dependencies': {'com.unity.splines': {'version': '2.9.2'}}}))
        check(templates.compiled_packages(editor)[0].is_relative_to(old), 'A template that has every package comes first.')
    finally:
        templates._run_unity = real


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-template-', dir=paths.scratch_root()))
    os.environ['LIBERAFX_UNITY_TEMPLATES'] = str(root / 'templates')
    os.environ['LIBERAFX_LOCK_DIR'] = str(root / 'locks')   # not behind a real Unity
    try:
        run(root)
        packages_alone(root)
    finally:
        files.remove_tree(root)
    for failure in failures:
        print(f'FAIL: {failure}')
    if failures:
        return 1
    print('OK: Unity templates are used only for their editor and manifest, seed writable copies and are refused once broken.')
    return 0


if __name__ == '__main__':
    sys.exit(main())

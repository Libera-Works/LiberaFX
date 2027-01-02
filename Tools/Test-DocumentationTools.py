"""Checks the documentation tools with made-up documents and stand-ins: the link check, the page of the samples, Update-DocumentationScreenshots (no build, no
editor) and, on Windows, Capture-PrivateDocumentation (a small program plays the editor)."""
import base64
import contextlib
import importlib.util
import io
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import mock

from PIL import Image

from liberatools import doc_links, engine_run, files, paths, processes

TOOLS = Path(__file__).resolve().parent
failures = []
real_start = engine_run.start


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


def write(root: Path, texts: dict[str, str]) -> None:
    for name, text in texts.items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_text(text, encoding='utf-8')


def load(script: str):
    spec = importlib.util.spec_from_file_location('script', TOOLS / script)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run(script: str, fake: Path, repository: Path, *arguments, **constants) -> tuple[int, str]:
    module, text = load(script), io.StringIO()
    for name, value in constants.items():
        check(hasattr(module, name), f'{script} has no {name}')
        setattr(module, name, value)

    def start(command: list[str], **options) -> subprocess.Popen:
        return real_start([sys.executable, str(fake), *command], **options)
    with (mock.patch.object(engine_run, 'start', start), mock.patch.object(engine_run, 'open_output', lambda: None), mock.patch.object(paths, 'REPOSITORY', repository),
          mock.patch.object(sys, 'argv', [script, *map(str, arguments)]), contextlib.redirect_stdout(text), contextlib.redirect_stderr(text)):
        try:
            code = module.main()
        except SystemExit as ended:
            code = ended.code
    return code, text.getvalue()


def links(root: Path) -> None:
    write(root, {
        'README.md': '[a](docs/a.md) ![i](docs/i%20mage.png "title") [gone](docs/gone.md#part)\n```\n[code](nowhere.md)\n```\n<a class="x" HREF="docs/a.md?x=1">\n',
        'docs/a.md': '[web](https://example.com/x) [m](mailto:a@b) [self](#part) [up](../README.md) [l]({{site.x}}/y) [empty]()\n<IMG SRC="none.png">\n',
        'docs/site/deep/ü.md': '[out](../../../../out.md) [abs](/etc/x) [drive](C:/x.md) [scheme](ftp://x/y) [folder](../deep)\n',
        'docs/hidden/x.md': '[gone](gone.md)', 'docs/i mage.png': '', 'other/y.md': '[gone](gone.md)', '.gitignore': 'docs/hidden/',
        'Editor/Views/Windows/MainWindow.axaml': '<Menu/>'})
    write(root.parent, {'out.md': ''})
    subprocess.run(['git', 'init', '-q', str(root)], check=True)
    check(doc_links.broken(root) == ['README.md: missing: docs/gone.md', 'docs/a.md: missing: none.png', 'docs/site/deep/ü.md: not in the repository: ../../../../out.md',
                                    'docs/site/deep/ü.md: not in the repository: /etc/x', 'docs/site/deep/ü.md: not in the repository: C:/x.md',
                                    'docs/site/deep/ü.md: not in the repository: ftp://x/y'], f'Links: {doc_links.broken(root)}')
    check(root / 'docs/i mage.png' in doc_links.linked(root) and root / 'docs/hidden/gone.md' not in doc_links.linked(root), 'Links: what the documents link to')
    code, text = run('Test-DocumentationLinks.py', root, root)
    check(code == 1 and 'docs/a.md: missing: none.png' in text, f'Links: the command says {code} {text}')
    write(root, {'README.md': '', 'docs/a.md': '', 'docs/site/deep/ü.md': ''})
    check(run('Test-DocumentationLinks.py', root, root)[0] == 0, 'Links: good documents pass')


def names(root: Path) -> None:
    """Names that the program does not have: of code, and of what the last release still had."""
    def git(*arguments) -> str:
        return subprocess.run(['git', '-C', str(root), '-c', 'user.name=t', '-c', 'user.email=t@t', *arguments], check=True, capture_output=True, text=True).stdout.strip()
    texts = 'Editor/Assets/Translations/A.en.json'
    write(root, {texts: '{ "A": "Old Button", "B": "Kept" }', 'Plugins/a.h': 'void libera_play();'})
    git('init', '-q')
    git('add', '-A')
    git('commit', '-q', '-m', 'release')
    page = 'Source: [x](https://example.com/commit/' + git('rev-parse', 'HEAD') + ')'
    write(root, {texts: '{ "A": "New Button", "B": "Kept" }', 'docs/site/releases/1.2.md': page, 'docs/site/a.md': '**Kept** `libera_play` **New Button**\n'})
    git('add', '-A')
    git('commit', '-q', '-m', 'today')
    command = lambda: subprocess.run([sys.executable, str(TOOLS / 'Test-DocumentationNames.py'), str(root)], capture_output=True, text=True, encoding='utf-8')
    good = command()
    check(good.returncode == 0 and 'LEFT OUT' not in good.stdout, f'Names: good texts pass: {good.stdout}{good.stderr}')
    write(root, {'docs/site/a.md': '**Kept**\n**File → Old Button** and libera_stop\n'})
    bad = command()
    check(bad.returncode == 1 and 'Old Button: the program of 1.2' in bad.stdout and 'libera_stop: no source' in bad.stdout and bad.stdout.count('docs/site/a.md:2') == 2, f'Names: {bad.stdout}{bad.stderr}')
    write(root, {'docs/site/releases/1.2.md': 'https://example.com/commit/' + 'a' * 40, 'docs/site/a.md': '**Old Button**'})
    left = command()
    check(left.returncode == 0 and 'LEFT OUT' in left.stdout, f'Names: a checkout without the release says so: {left.stdout}{left.stderr}')


def menus(root: Path) -> None:
    """A menu path of the manual that the editor does not have is found, in both languages."""
    write(root, {
        'Editor/Views/Windows/MainWindow.axaml': '<Menu><MenuItem Header="{DynamicResource Text.Menu.Window}"><MenuItem Header="{DynamicResource Text.Menu.Content}"/></MenuItem></Menu>',
        'Editor/Assets/Translations/Menu.en.json': json.dumps({'Menu.Window': '_Window', 'Menu.Content': 'Content...'}),
        'Editor/Assets/Translations/Menu.ja.json': json.dumps({'Menu.Window': 'ウィンドウ(_W)', 'Menu.Content': 'コンテンツ…'}),
        'docs/site/a.md': '**Window → Content** **Window → LIBERA FX** **Window → Nowhere**\n', 'docs/site/ja/a.md': '**ウィンドウ → コンテンツ** **ウィンドウ → どこにもない**\n'})
    subprocess.run(['git', 'init', '-q', str(root)], check=True)
    found = sorted(doc_links.unknown_menus(root))
    check(len(found) == 2 and 'Window → Nowhere' in found[0] and 'ウィンドウ → どこにもない' in found[1], f'Menus: {found}')


def translation_references(root: Path) -> None:
    """[[Key]] references in translation files resolve in the node language, do not recurse, and show unknown keys."""
    translations = root / 'Editor/Assets/Translations'
    write(root, {
        'Editor/Assets/Translations/A.en.json': json.dumps({
            'Node.Name': 'Engine Material', 'Node.Nested': '[[Node.Name]]',
            'Help.Text': 'Use [[Node.Name]], [[Node.Nested]] and [[Missing.Key]].',
        }),
        'Editor/Assets/Translations/A.ja.json': json.dumps({
            'Node.Name': 'エンジンマテリアル', 'Node.Nested': '[[Node.Name]]',
            'Help.Text': '[[Node.Name]] と [[Node.Nested]] と [[Missing.Key]] を使用。',
        }),
    })
    resolved_ja = doc_links.read_translations(translations, 'ja')
    check(resolved_ja['Help.Text'] == 'エンジンマテリアル と [[Node.Name]] と Missing.Key を使用。', f'Refs JA: {resolved_ja}')
    resolved_mixed = doc_links.read_translations(translations, 'en', node_language='ja')
    check(resolved_mixed['Help.Text'] == 'Use エンジンマテリアル, [[Node.Name]] and Missing.Key.', f'Refs mixed: {resolved_mixed}')


def guides(root: Path) -> None:
    guides_that_differ = load('Test-DocumentationLinks.py').guides_that_differ
    rows = '| Old | Here | How |\n| --- | --- | --- |\n| A | ✓ Same idea | ✗ x |\n| B | {} | b |\n'
    write(root, {'docs/site/moving-from-a.md': rows.format('✗ Missing'), 'docs/site/ja/moving-from-a.md': rows.format('✗ なし')})
    check(guides_that_differ(root) == [], f'Guides: equal marks: {guides_that_differ(root)}')
    write(root, {'docs/site/ja/moving-from-a.md': rows.format('↔ 別のやり方'), 'docs/site/ja/moving-from-b.md': rows})
    found = guides_that_differ(root)
    check(len(found) == 2 and 'moving-from-a.md, first in row 2 ' in found[0] and 'moving-from-b.md, first in row 1 ' in found[1], f'Guides: {found}')


def anchors(root: Path) -> None:
    english = '# Page\n\n## One\n\n<a id="own"></a>\n### Two *words*\n\n```\n# no heading\n```\n\n## Three {#third}\n\ntext <span id="inside"></span>\n'
    japanese = '# 頁\n\n## 一 {#one}\n\n### 二 {#two-words}\n<a id="own"></a>\n\n文\n\n## 三 {#third}\n\n文 <span id="inside"></span>\n'
    write(root, {'docs/site/a.md': english, 'docs/site/ja/a.md': japanese, 'docs/site/only-english.md': '# x\n'})
    check(doc_links.anchors_elsewhere(root) == [], f'Anchors: the same places: {doc_links.anchors_elsewhere(root)}')
    write(root, {'docs/site/ja/a.md': japanese.replace('<a id="own"></a>\n', '').replace('## 三', '<a id="own"></a>\n## 三').replace('{#one}', '{#third}').replace('三 {#third}', '三 {#one}')})
    found = doc_links.anchors_elsewhere(root)
    check(len(found) == 3 and all(any(f'#{name} is at' in line for line in found) for name in ('own', 'one', 'third')) and "'三', in the English page at 'Two *words*'" in ' '.join(found), f'Anchors: moved ones: {found}')
    write(root, {'docs/site/ja/a.md': japanese + '\n## 四\n'})
    found = doc_links.anchors_elsewhere(root)
    check(found == ['docs/site/ja/a.md: has 5 headings, the English page 4'], f'Anchors: another number of headings: {found}')
    write(root, {'docs/site/ja/a.md': japanese, 'docs/site/b.md': '[a](a.md#third) [b](a.md#gone) [c](#x)\n\n## X\n\n## 5 {#5-five}\n', 'docs/site/ja/b.md': '[a](a.md#one)\n\n## X\n\n## 五\n'})
    found = doc_links.dead_anchors(root)
    check(len(found) == 2 and '#gone in a.md' in ' '.join(found) and '5-five} begins with a digit' in ' '.join(found), f'Anchors: links to sections: {found}')


def code(root: Path) -> None:
    page = 'text\n\n<!-- code: src/a.cs -->\n```csharp\nclass A\n{\n}\n```\n'
    write(root, {'src/a.cs': '// note\nclass A\n{\n}\n', 'docs/site/a.md': page, 'docs/site/ja/a.md': page})
    check(doc_links.other_code(root) == [], f'Code: the same as the file: {doc_links.other_code(root)}')
    write(root, {'docs/site/a.md': page.replace('class A', 'class B'), 'docs/site/b.md': page.replace('a.cs', 'gone.cs'), 'docs/site/ja/a.md': '<!-- code: src/a.cs -->\n\ntext\n'})
    found = doc_links.other_code(root)
    check(len(found) == 3 and 'docs/site/b.md: no file src/gone.cs' in found, f'Code: other code, no file, no block: {found}')


def gallery(root: Path) -> None:
    """The page of the samples: a sample without a text or a picture, a picture that is too large, and a page that is not written again fail."""
    entry = {'en': 'A dot.', 'ja': '点。', 'pages': ['a']}
    kinds = [{'id': 'dots', 'en': 'Dots', 'ja': '点', 'samples': {'One': entry, 'OnGpu': entry, 'OnCpu': entry, 'Plain': {**entry, 'function': True}}}]
    page = '# Samples\n\n<!-- samples:begin -->\n<!-- samples:end -->\n\nEnd.\n'
    write(root, {'docs/site/samples.md': page, 'docs/site/ja/samples.md': page, 'docs/site/a.md': '# A\n',
                 'docs/site/_data/navigation.json': json.dumps({'groups': [{'items': [{'path': 'a.html', 'en': 'Page A', 'ja': '頁'}]}]}),
                 **{f'docs/site/images/samples/{name}.jpg': 'x' for name in ('One', 'OnGpu', 'OnCpu', 'Plain')},
                 'Editor/Assets/Samples/One.lfxproj': json.dumps({'graphs': {'main': {'code': ['group = group()']}, 'group': {'code': ['`My dots` = particles(rate: 3)', "fluid2D(name: 'particles(')"]}}}),
                 # One card for both (#562): only its setting says where it runs, not a text that looks like it.
                 'Editor/Assets/Samples/OnGpu.lfxproj': json.dumps({'graphs': {'main': {'code': ["dots = particles(material: dot, name: 'It\\'s', runsOn: .Gpu, seed: 3)"]}}}),
                 'Editor/Assets/Samples/OnCpu.lfxproj': json.dumps({'graphs': {'main': {'code': ["dots = particles(name: 'a, runsOn: .Gpu')", 'on start {', '  play()', '}']}}}),
                 'Editor/Assets/Samples/Plain.lfxproj': '{"graphs": {"main": {"code": []}}}'})

    def result(kinds: list[dict], *arguments: str) -> tuple[int, str]:
        write(root, {'Editor/Assets/Samples/Samples.json': json.dumps({'kinds': kinds})})
        return run('Write-SampleGallery.py', root, root, *arguments)
    check(result(kinds, '--check')[0] == 1, 'Gallery: a page that was not written is out of date')
    check(result(kinds)[0] == 0 and result(kinds, '--check') == (0, ''), 'Gallery: written, it is up to date')
    text = (root / 'docs/site/samples.md').read_text('utf-8')
    check('CPU + GPU · [Page A](a.md)' in text and text.index('{#dots}') < text.index('{#function}') < text.index('No particles') and text.endswith('End.\n'), f'Gallery: the page: {text}')
    for name, wanted in (('OnGpu', 'GPU'), ('OnCpu', 'CPU')):
        check(f'\n{wanted} · [Page A](a.md)' in text.partition(f'\n{name}\n')[2].partition('</div>')[0], f'Gallery: {name} is made of {wanted}: {text}')
    check('](../images/samples/One.jpg)' in (root / 'docs/site/ja/samples.md').read_text('utf-8'), 'Gallery: the Japanese page finds the pictures')
    for change, wanted in (({'One': entry, 'OnGpu': entry, 'OnCpu': entry}, 'Plain: has no entry'), ({**kinds[0]['samples'], 'Gone': entry}, 'Gone: is in Samples.json, but there is no such sample'),
                           ({**kinds[0]['samples'], 'One': {**entry, 'ja': ''}}, 'One: has no text "ja"'), ({**kinds[0]['samples'], 'One': {**entry, 'pages': ['b']}}, 'One: there is no page b.md')):
        code, said = result([{**kinds[0], 'samples': change}], '--check')
        check(code == 1 and wanted in said, f'Gallery: {wanted}: {said}')
    write(root, {'docs/site/images/samples/One.jpg': 'x' * 40_001, 'docs/site/images/samples/Old.jpg': 'x'})
    (root / 'docs/site/images/samples/Plain.jpg').unlink()
    code, said = result(kinds, '--check')
    check(code == 1 and all(part in said for part in ('One: its picture has 40,001 bytes', 'Old.jpg: is a picture of no sample', 'Plain: has no picture')), f'Gallery: pictures: {said}')


def engine_marks(_: Path) -> None:
    table = load('Write-RendererTable.py')
    engines, tests = ['Unreal', 'Godot'], {'godot:known'}

    def problems(unreal: dict, godot: dict) -> str:
        return ' '.join(table.problems([{'en': 'Row', 'Unreal': unreal, 'Godot': godot}], engines, tests))
    unknown, code = {'is': 'unknown'}, {'is': 'no', 'from': 'code'}
    check(problems(code, {'is': 'limited', 'check': 'godot:known'}) == '', 'Marks: a test and a look at the code are enough')
    for godot, wanted in (({'is': 'yes'}, 'name the test of Godot'), ({'is': 'yes', 'check': 'godot:gone'}, 'there is no test godot:gone'),
                          ({'is': 'yes', 'check': 'unity:known'}, 'name the test of Godot'), ({'is': 'works'}, 'works is not one of'),
                          ({'is': 'unknown', 'check': 'godot:known'}, 'unknown has no check')):
        check(wanted in problems(unknown, godot), f'Marks: {godot} gives {problems(unknown, godot)!r}')
    check('no difference' in problems({'is': 'yes', 'from': 'code'}, {'is': 'yes', 'check': 'godot:known'}), 'Marks: a row that works everywhere')
    names = table.engine_tests()
    check({name.partition(':')[0] for name in names} == {'shared', 'unreal', 'unity', 'godot'}, f'Marks: {len(names)} engine tests found')


# Plays the test program: one picture per suite, its data folder empty and its own.
PROGRAM = r'''
import os, sys
from pathlib import Path
words = sys.argv[1:]
if words[0] == 'dotnet' and words[1] == 'build':
    sys.exit(0)
switch, output = words[-2:]
data = Path(os.environ['LIBERAFX_DATA_ROOT'])
assert data.is_dir() and not any(data.iterdir())
(data / 'used').write_text('')
Path(output).mkdir(parents=True)
name = {'--gpu-documentation': os.environ.get('GPU_PICTURE', 'gpu.png')}.get(switch, switch[2:] + '.png')
if os.environ.get('PICTURES'):
    from PIL import Image
    picture = Image.new('RGB', (8, 8), 'black')
    if switch == '--gpu-documentation':
        picture.paste('red', (0, 0, 8, 7))
    picture.save(Path(output) / name)
else:
    (Path(output) / name).write_text(switch)
(Path(output) / 'notes.txt').write_text('')
sys.exit(int(os.environ.get('CODE', 0)) if switch == '--ribbon-documentation' else 0)
'''


def screenshots(root: Path) -> None:
    write(root, {'fake.py': PROGRAM, 'r/README.md': '![a](docs/site/images/editor/gpu.png)', 'r/docs/site/images/editor/old.png': '', 'r/docs/site/images/editor/note.txt': '', 'test.dll': ''})
    repository, images = root / 'r', root / 'r/docs/site/images/editor'
    subprocess.run(['git', 'init', '-q', str(repository)], check=True)

    def update(*arguments) -> tuple[int, str]:
        return run('Update-DocumentationScreenshots.py', root / 'fake.py', repository, *arguments)
    (root / 'temporary').mkdir()
    with mock.patch.object(tempfile, 'tempdir', str(root / 'temporary')):
        code, text = update()
    check(not any((root / 'temporary').iterdir()), 'Screenshots: the temporary folder stays')
    check(code == 0 and 'Updated 9 documentation screenshot(s)' in text and (images / 'gpu.png').read_text() == '--gpu-documentation', f'Screenshots: {code} {text}')
    check('old.png' in text and (images / 'old.png').is_file() and 'gpu.png' not in text.split('WARNING')[1] and not (images / 'notes.txt').exists(), f'Screenshots: the unreferenced are named: {text}')
    code, text = update('--test-exe', root / 'test.dll', '--remove-unreferenced')
    check(code == 0 and sorted(item.name for item in images.iterdir()) == ['gpu.png', 'note.txt'], f'Screenshots: the unreferenced are deleted: {text}')
    scratch = root / 'scratch'
    check(update('--scratch-directory', scratch, '--test-exe', root / 'test.dll')[0] == 0 and (scratch / 'captures/fluid-2d/fluid-2d-documentation.png').is_file(), 'Screenshots: the scratch folder stays')
    check(update('--scratch-directory', scratch)[0] == 1 and (scratch / 'data/gpu/used').is_file(), 'Screenshots: a scratch folder that is there is refused')
    with mock.patch.dict(os.environ, GPU_PICTURE='Editor-Documentation.png'):
        code, text = update()
        check(code == 1 and 'a second' in text, f'Screenshots: two pictures with one name: {text}')
    (images / 'gpu.png').write_text('before')
    with mock.patch.dict(os.environ, CODE='4'):
        code, text = update()
        check(code == 1 and "'ribbon' failed (exit 4)" in text and (images / 'gpu.png').read_text() == 'before', f'Screenshots: a failed suite changes nothing: {text}')
    # --compare changes nothing and names what differs; --take copies what was named.
    compared = root / 'compared'
    with mock.patch.dict(os.environ, PICTURES='1'):
        for image in images.glob('*.png'):
            image.unlink()
        for name, colour in {'gpu.png': 'red', 'ribbon-documentation.png': 'black', 'noise-documentation.png': 'red', 'gone.png': 'red'}.items():
            Image.new('RGB', (8, 8), colour).save(images / name)
        before = {item.name: item.read_bytes() for item in images.iterdir()}
        code, text = update('--compare', compared, '--test-exe', root / 'test.dll')
    lines = [line.split(':')[0].strip() for line in text.splitlines() if line.startswith('  ')]
    check(code == 0 and {item.name: item.read_bytes() for item in images.iterdir()} == before, f'Screenshots: a comparison changes nothing: {code} {text}')
    check('8 of 9' in text and 'gpu.png' in lines and 'ribbon-documentation.png' not in lines and lines.index('editor-documentation.png') < lines.index('noise-documentation.png') < lines.index('gpu.png'),
          f'Screenshots: what differs is named, the new and the most different first: {text}')
    check('any more: gone.png' in text, f'Screenshots: a picture that no suite makes is named: {text}')
    page = (compared / 'comparison.html').read_text(encoding='utf-8')
    check(page.count('<h2>') == 8 and (compared / 'differences/gpu.png').as_uri() in page, 'Screenshots: the page shows the differences')
    check(update('--take', compared, 'gpu', 'wrong')[0] == 1 and (images / 'gpu.png').read_bytes() == before['gpu.png'], 'Screenshots: with a wrong name nothing is taken')
    check(update('--take', compared, 'gpu', 'noise-documentation.png')[0] == 0 and (images / 'gpu.png').read_bytes() == (compared / 'captures/gpu/gpu.png').read_bytes()
          and (images / 'editor-documentation.png').is_file() == ('editor-documentation.png' in before), 'Screenshots: only what is named is taken')
    write(repository, {'README.md': '[x](gone.md)'})
    check(update()[0] == 1 and update('--skip-link-check')[0] == 0, 'Screenshots: the links are checked at the end')
    check(update('--test-exe', root / 'none.exe')[0] == 1, 'Screenshots: a test program that is not there')


# Plays the editor: a named pipe with its endpoint, and an MCP server on the port it was told.
EDITOR = r'''
import http.server, json, os, sys, threading, time, _winapi
from pathlib import Path
play = json.loads(Path(__file__).with_name('play.json').read_text())
port, seen = int(os.environ['LIBERAFX_MCP_DEBUG_PORT']), []
assert os.environ['LIBERAFX_MCP_DEBUG'] == os.environ['LIBERAFX_DEBUG_ISOLATED_INSTANCE'] == '1' and os.environ['LIBERAFX_PREVIEW_DEBUG_PORT'] != str(port)
Path(__file__).with_name('pid').write_text(f"{os.getpid()} {os.environ['LIBERAFX_DATA_ROOT']}")

class Server(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_): pass
    def do_POST(self):
        asked = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        name, arguments = asked['params']['name'], asked['params']['arguments']
        seen.append([self.headers['X-LiberaFx-Token'], name, arguments])
        Path(__file__).with_name('seen.json').write_text(json.dumps(seen))
        if play.get('redirect'):
            self.send_response(302); self.send_header('Location', 'http://127.0.0.1:9/'); self.end_headers(); return
        result = {'content': []}
        if name == 'libera_graph_capture_documentation':
            if len(seen) <= 1 + play.get('hidden', 0):
                result = {'isError': True, 'content': [{'type': 'text', 'text': play.get('why', 'The active graph view is not visible.')}]}
            else:
                facts = {'sample': arguments['sample'], 'scope': 'graph-viewport-only', 'enginePlaybackVerified': False, **play.get('facts', {})}
                result = {'content': [{'type': 'image', 'mimeType': 'image/png', 'data': play['image']}, {'type': 'text', 'text': json.dumps(facts)}]}
        text = json.dumps({'jsonrpc': '2.0', 'id': asked['id'], 'result': result})
        stream = play.get('stream')
        body = (f'event: message\ndata: {text}\n\n' if stream else text).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if stream else 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

if play.get('ends'):
    sys.exit(1)
time.sleep(0.3)
pipe = _winapi.CreateNamedPipe(rf'\\.\pipe\LiberaFx.Editor.Debug.{os.getpid()}', 2, 0, 1, 4096, 4096, 0, _winapi.NULL)   # outbound, bytes
server = http.server.ThreadingHTTPServer(('127.0.0.1', port), Server)
threading.Thread(target=server.serve_forever, daemon=True).start()
try:
    _winapi.ConnectNamedPipe(pipe)
except OSError:
    pass
_winapi.WriteFile(pipe, json.dumps({'mcpEndpoint': f"http://127.0.0.1:{port + play.get('other', 0)}/mcp", 'mcpToken': play.get('token', 'secret')}).encode())
_winapi.CloseHandle(pipe)
time.sleep(60)
'''


def private_capture(root: Path) -> None:
    write(root, {'fake.py': EDITOR, 'e/LiberaFx.exe': '', 'e/Assets/Samples/SolarSystem.lfxproj': '', 'e/Assets/Samples/Fireworks.lfxproj': ''})
    if not processes.WINDOWS:
        return
    spec = importlib.util.spec_from_file_location('script', TOOLS / 'Capture-PrivateDocumentation.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with socket.create_server(('127.0.0.1', 0)) as taken:
        for process_id, own in ((os.getpid(), True), (os.getpid() + 1, False)):
            try:
                module.listening(process_id, taken.getsockname()[1])
                check(own, "Capture: another program's port counts as the editor's")
            except ConnectionError:
                check(not own, "Capture: the editor's own port is not found")
    count = 0

    def capture(*arguments, **play) -> tuple[int, str, Path]:
        nonlocal count
        count += 1
        output = root / f'out{count}'
        write(root, {'play.json': json.dumps({'image': base64.b64encode(b'picture').decode(), **play})})
        code, text = run('Capture-PrivateDocumentation.py', root / 'fake.py', root, '--editor-exe', root / 'e/LiberaFx.exe', '--output-directory', output, *arguments,
                         CLOSE_SECONDS=0.2, START_SECONDS=5)
        pid, data = (root / 'pid').read_text().split(' ', 1)
        check(not processes.is_running(int(pid)) and data == str(output / 'editor-data') and 'secret' not in text, f'Capture: the editor is closed, the data is isolated, the token is not shown: {text}')
        return code, text, output
    for stream in (False, True):
        code, text, output = capture(stream=stream, hidden=2)
        check(code == 0 and (output / 'SolarSystem.png').read_bytes() == b'picture' and json.loads((output / 'SolarSystem.json').read_text())['scope'] == 'graph-viewport-only', f'Capture: {code} {text}')
    seen = json.loads((root / 'seen.json').read_text())
    check(seen[0] == ['secret', 'libera_graph_open_project', {'path': str(root / 'e/Assets/Samples/SolarSystem.lfxproj')}] and len(seen) == 4
          and seen[-1][1:] == ['libera_graph_capture_documentation', {'sample': 'SolarSystem.lfxproj', 'frameAll': True}], f'Capture: what the editor was asked: {seen}')
    check((capture('--sample', 'Fireworks.lfxproj')[2] / 'Fireworks.png').is_file(), 'Capture: the other sample')
    for reason, play in {'failed: other trouble': {'hidden': 1, 'why': 'other trouble'}, 'expected image and graph-only': {'facts': {'scope': 'window'}}, 'expected loopback endpoint': {'other': 1},
                         'did not name its endpoint': {'ends': True}, 'failed: HTTP Error 302': {'redirect': True}}.items():
        code, text, output = capture(**play)
        check(code == 1 and reason in text and not list(output.glob('*.png')), f"Capture: '{reason}': {code} {text}")
    (root / 'taken').mkdir()
    code, text = run('Capture-PrivateDocumentation.py', root / 'fake.py', root, '--editor-exe', root / 'e/LiberaFx.exe', '--output-directory', root / 'taken')
    check(code == 1 and 'new output directory' in text, 'Capture: an output folder that is there is refused')
    for path in (r'\\server\share\x', 'out'):
        check(run('Capture-PrivateDocumentation.py', root / 'fake.py', root, '--editor-exe', root / 'e/LiberaFx.exe', '--output-directory', path)[0] == 2, f'Capture: {path} is refused')


def site(root: Path) -> None:
    """The site that GitHub builds: every picture that a page shows is copied, and only the home page's cards need a link."""
    staged = subprocess.run([sys.executable, str(TOOLS / 'Stage-DocumentationVersion.py'), str(root / 'site'), '--channel', 'dev'], capture_output=True, text=True, encoding='utf-8')
    check(staged.returncode == 0, f'Site: {staged.stdout} {staged.stderr}')
    shown = {(page.parent / name).resolve() for page in (root / 'site').rglob('*.md')
             for name in re.findall(r'!\[[^\]]*\]\(([^)\s:]+)', page.read_text('utf-8'))}
    missing = sorted(str(picture.relative_to((root / 'site').resolve())) for picture in shown if not picture.is_file())
    check(len(shown) > 200 and not missing, f'Site: {len(shown)} pictures, not copied: {missing}')
    rendered = load('Test-RenderedDocumentation.py')
    plain, link, code = ('<div class="doc-card"><p class="doc-card-title">' + title + '</p></div>' for title in ('A', '<a href="x">A</a>', '<code>A</code>'))
    for name, text, right in (('index.html', link, True), ('ja/index.html', plain, False), ('index.html', '', False), ('samples.html', plain, True), ('samples.html', code, False)):
        check(not rendered.check_cards(name, rendered.Page(text)) == right, f'Site: the cards of {name}: {text}')


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-documentation-', dir=paths.scratch_root()))
    try:
        for case in (links, names, menus, translation_references, guides, anchors, code, gallery, engine_marks, screenshots, private_capture, site):
            (root / case.__name__ / 'x').mkdir(parents=True)
            case(root / case.__name__ / 'x')
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: the documentation links, guides, anchors, sample gallery, engine marks, screenshots, site' + (' and private capture' if processes.WINDOWS else '; the private capture runs on Windows only') + ', with stand-ins.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())

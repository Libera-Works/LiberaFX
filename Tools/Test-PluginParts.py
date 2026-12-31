"""Checks that the runtime of the three plugins knows nothing of the editor, of what only development needs, and of the tests
(docs/design/foundation-2.md 2.6), with the rules of Tools/plugin-parts/<engine>.json.

Editor -> runtime, never back: what the runtime needs from the editor it asks through a small interface that the other side fills. A few places
have to stay in a runtime class; allowed in the data lists each with its reason. A place that is not there fails, and so does an entry that
nothing needs any more. Before that the tool tries itself: every rule must find the faults that its data plants (finds).

  python Tools/Test-PluginParts.py [--engines Unreal,Unity,Godot]"""
import argparse
import sys

from liberatools import engine_run, plugin_parts


def made_up(files: dict[str, str], engine: str = 'Unity', allowed: dict | None = None) -> plugin_parts.Plugin:
    plugin = plugin_parts.load(engine)
    plugin.reasons, plugin.allowed, plugin.files = {'known': 'a reason'}, {'Runtime/Known.cs': {'UNITY_EDITOR': 'known'}} if allowed is None else allowed, files
    return plugin


def own_checks() -> None:
    def faults(plugin: plugin_parts.Plugin) -> list[str]:
        return [fault for fault in plugin_parts.faults(plugin) if 'no file falls under' not in fault]

    known = {'Runtime/Known.cs': '#if UNITY_EDITOR\nint a;\n#endif\nint b;\n'}
    assert plugin_parts.faults(made_up(known)) == []
    assert len(faults(made_up({**known, 'Runtime/A.cs': 'using UnityEditor;\n'}))) == 1
    assert faults(made_up({**known, 'Runtime/A.cs': '// UnityEditor\n/* UnityEditor\n */\n', 'Editor/B.cs': 'using UnityEditor;\n'})) == []
    assert 'Runtime/A.cs:3:' in faults(made_up({**known, 'Runtime/A.cs': '/* a\n */\nLiberaFxAssetOverride.X();\n'}))[0]
    assert len(faults(made_up({**known, 'Runtime/A.cs': 'var a = "http://a"; UnityEditor.X();\n'}))) == 1, 'a // in a string begins no comment'
    assert faults(made_up({**known, 'Runtime/Live/A.cs': 'LiberaFxAssetOverride.X();\n'})) == []
    assert 'is gone' in faults(made_up({}))[0] and 'does not' in faults(made_up({'Runtime/Known.cs': 'a\n'}))[0]
    assert len(plugin_parts.faults(made_up({}, allowed={}))) == 2, 'no file falls under the two rules'
    lines = plugin_parts.count(made_up({**known, 'Editor/Tests/T.cs': 'x\n', 'Runtime/N.cs': '#if !UNITY_EDITOR\nx\n#else\ny\n#endif\n'}))
    assert {part: sum(found.values()) for part, found in lines.items()} == {'runtime': 7, 'development': 0, 'editor': 2, 'tests': 1}, lines

    # Places that are blocks: an entry is good for one of them.
    file, block = 'LiberaRuntimeForUnreal/Source/LiberaRuntimeCore/A.cpp', '#if WITH_EDITOR\nb\n#endif\n'

    def unreal(text: str, why: str | list[str] | None = None) -> int:
        return len(faults(made_up({file: text}, 'Unreal', {file: {'b': why}} if why else {})))

    opens = next(rule['names'] for rule in plugin_parts.load('Unreal').rules if rule.get('place') == 'block')
    found = plugin_parts.blocks('a\n#if WITH_EDITOR\nb\n#if X\nc\n#endif\nd\n#else\ne\n#endif\n#if !WITH_EDITOR\nf\n#endif\n#if X && WITH_EDITORONLY_DATA\ng\n#endif', opens)
    assert [number for number, _ in found] == [2, 14] and found[0][1].endswith('d\n#else'), found
    assert unreal(block) == 1 and unreal(block, 'known') == 0 and unreal(block * 2, 'known') == 1 and unreal(block * 2, ['known', 'known']) == 0
    assert unreal(block, ['known', 'known']) == 1 and unreal('a', 'known') == 1 and unreal(block, 'no such reason') == 1


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engines', default=','.join(plugin_parts.ENGINES))
    own_checks()
    faults = []
    for engine in engine_run.split_names(parser.parse_args().engines):
        plugin = plugin_parts.read(plugin_parts.load(engine), endings=(*plugin_parts.CODE, '.asmdef'))
        here = plugin_parts.faults(plugin) + plugin_parts.planted(plugin)
        places = sum(1 if isinstance(why, str) else len(why) for listed in plugin.allowed.values() for why in listed.values())
        print(f'{engine}: {len(plugin.rules)} rules, {sum(len(rule["finds"]) for rule in plugin.rules)} planted faults, {places} places allowed with a reason, {len(here)} fault(s)')
        faults += here
    print('\n'.join(faults + [f'FAIL: {len(faults)} fault(s) at a border' if faults else 'OK: the runtime names nothing of the editor, the live game or the tests']))
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())

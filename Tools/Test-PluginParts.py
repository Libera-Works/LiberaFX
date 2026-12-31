"""Checks that the runtime of the Unity and Godot plugins knows nothing of the editor, the live game or the tests (docs/design/foundation-2.md
2.6), with the rules of Tools/plugin-parts/<engine>.json. First it checks itself on a made-up plugin.

  python Tools/Test-PluginParts.py [--engines Unity,Godot]"""
import argparse
import sys

from liberatools import engine_run, plugin_parts


def made_up(files: dict[str, str]) -> plugin_parts.Plugin:
    plugin = plugin_parts.load('Unity')
    plugin.allowed = [{'file': 'Runtime/Known.cs', 'names': 'UNITY_EDITOR', 'why': 'a reason'}]
    plugin.files = files
    return plugin


def own_checks() -> None:
    known = {'Runtime/Known.cs': '#if UNITY_EDITOR\nint a;\n#endif\nint b;\n'}
    assert plugin_parts.faults(made_up(known)) == []
    assert len(plugin_parts.faults(made_up({**known, 'Runtime/A.cs': 'using UnityEditor;\n'}))) == 1
    assert plugin_parts.faults(made_up({**known, 'Runtime/A.cs': '// UnityEditor\n/* UnityEditor\n */\n', 'Editor/B.cs': 'using UnityEditor;\n'})) == []
    assert 'Runtime/A.cs:3:' in plugin_parts.faults(made_up({**known, 'Runtime/A.cs': '/* a\n */\nLiberaFxAssetOverride.X();\n'}))[0]
    assert plugin_parts.faults(made_up({**known, 'Runtime/Live/A.cs': 'LiberaFxAssetOverride.X();\n'})) == []
    assert 'take the entry away' in plugin_parts.faults(made_up({}))[0]
    lines = plugin_parts.count(made_up({**known, 'Editor/Tests/T.cs': 'x\n', 'Runtime/N.cs': '#if !UNITY_EDITOR\nx\n#else\ny\n#endif\n'}))
    assert {part: sum(found.values()) for part, found in lines.items()} == {'runtime': 7, 'development': 0, 'editor': 2, 'tests': 1}, lines


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engines', default='Unity,Godot')
    own_checks()
    faults = []
    for engine in engine_run.split_names(parser.parse_args().engines):
        plugin = plugin_parts.load(engine)
        endings = (*plugin_parts.CODE, '.asmdef')
        faults += plugin_parts.faults(plugin_parts.read(plugin, endings=endings))
    print('\n'.join(faults))
    print(f'FAIL: {len(faults)} name(s) on the wrong side of a border' if faults else 'OK: the runtime names nothing of the editor, the live game or the tests')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())

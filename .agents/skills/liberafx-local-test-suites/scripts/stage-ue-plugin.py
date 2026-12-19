"""Copies the checkout's Unreal plugin into the test project of a second engine version (#246: the unreal-5.8 suite).

  python stage-ue-plugin.py --repo <checkout> --unreal-project <project>.uproject

The everyday project links the plugin with a junction, but builds for two engine versions would then share the plugin's
Binaries and Intermediate (local-test-suites skill, Unreal): this project gets its own copy instead. Mirrors
Runtime/Integrations/Unreal/LiberaRuntimeForUnreal into <project>/Plugins/LiberaRuntimeForUnreal, keeps that copy's own
Binaries and Intermediate (so rebuilds stay incremental), and writes the gitignored .libera-core-source-path (the checkout's
Runtime folder) into the copy, as a linked development plugin has."""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import files

PLUGIN = 'LiberaRuntimeForUnreal'
SOURCE_PATH = '.libera-core-source-path'


def stage(repo: Path, project: Path) -> Path:
    if project.suffix != '.uproject' or not project.is_file():
        raise ValueError(f'Not an Unreal project file: {project}')
    source, target = repo / 'Runtime/Integrations/Unreal' / PLUGIN, project.parent / 'Plugins' / PLUGIN
    if not (source / f'{PLUGIN}.uplugin').is_file():
        raise ValueError(f'The plugin was not found in {source}')
    if target.is_symlink() or target.is_junction():
        # Mirroring through a link would write into the checkout it points at.
        raise ValueError(f'{target} is a link to {target.resolve()}; this project needs its own copy of the plugin. '
                         'Remove the link (not its target) first.')
    files.sync_tree(source, target, skip_folders=('Binaries', 'Intermediate'), skip_files=(SOURCE_PATH,), purge=True)
    (target / SOURCE_PATH).write_text(str(repo / 'Runtime'), encoding='utf-8')
    return target


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--repo', type=files.full_path, required=True)
    parser.add_argument('--unreal-project', type=files.full_path, required=True)
    options = parser.parse_args()
    try:
        target = stage(options.repo, options.unreal_project)
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    print(f'Staged the plugin of {options.repo} into {target}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

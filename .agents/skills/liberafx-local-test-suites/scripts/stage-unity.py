"""Copies the repository's Unity package into an isolated Unity project.

  python stage-unity.py --repo <repository> --unity-project <isolated project> [--native-dll <liberafx_native library>]
      [--unity-exe <Unity>] [--template auto|none|rebuild] [--template-max-age-days 7]

With --unity-exe, a project that has no Library yet (a new copy, or a folder that does not exist) is first seeded from the
warmed template of that editor version (Tools/liberatools/unity_template.py, #238), which is built first when it is missing,
stale or marked broken (about 45 minutes, once per editor version). A project whose Packages/manifest.json would differ from
the template's after staging is not seeded. --template none never seeds; rebuild builds a new template first."""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import engine_lock, engine_run, files, processes, unity_project, unity_template


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--repo', type=files.full_path, required=True)
    parser.add_argument('--unity-project', type=files.full_path, required=True)
    parser.add_argument('--native-dll', type=files.full_path)
    parser.add_argument('--unity-exe', type=files.full_path)
    parser.add_argument('--template', choices=['auto', 'none', 'rebuild'], default='auto')
    parser.add_argument('--template-max-age-days', type=float, default=7)
    options = parser.parse_args()
    engine_run.open_output()
    try:
        if options.unity_exe and options.template != 'none':
            unity_template.seed_project(options.unity_exe, options.repo, options.unity_project, str(options.native_dll or ''),
                                        options.template == 'rebuild', options.template_max_age_days)
        unity_project.stage_package(options.repo, options.unity_project, options.native_dll)
    except (OSError, RuntimeError, ValueError, engine_lock.LockTimeout) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())

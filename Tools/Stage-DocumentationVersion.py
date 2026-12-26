"""Stage one version of the documentation site for Jekyll (#288).

Pages has two versions: the root, built from the latest release tag, and /dev/, built from main. Both are
staged by this script from main's checkout (the one this file is in):

- the frame comes from here: _config.yml, the layout, includes, style sheet, search script and icon;
- the content comes from --content-root: the reviewed pages and navigation, their images and the Assets the
  node reference is generated from (a checkout of the release tag for the root, this checkout for /dev/);
- generated content comes from the content's own generator: the node reference is written by the tag's
  Tools/Generate-NodeReference.py, whose prose links the pages that tag has;
- the release notes index comes from here, and so do the notes of versions the tag does not have yet (a
  release's own notes are written after its tag); the tag's older notes are its own.

When an old tag's content does not fit this frame or these scripts, staging or the checks fail and nothing is
deployed (the live site stays as it was). Fix it here with a compatibility path that covers the latest release
tag; it can go at the next release, because only the latest tag is ever built.
"""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "Tools"
SITE_BASE = "/LiberaFX"
# Reviewed images that live outside docs/site (Stage-Documentation.py rewrites their links).
SHARED_IMAGES = ("afterimage-gate-editor.png", "sprite-animation-en.png", "sprite-animation-ja.png")
PICTURES = (".png", ".jpg")


def run(*arguments):
    subprocess.run([sys.executable, *map(str, arguments)], check=True)


def copy_images(content, target):
    for image in SHARED_IMAGES:
        source = content / "docs/images" / image
        if source.is_file():
            shutil.copyfile(source, target / "images" / image)
    folders = content / "docs/site/images"
    for source in sorted(folders.rglob("*")) if folders.is_dir() else []:
        if source.suffix not in PICTURES:
            continue
        destination = target / "images" / source.relative_to(folders)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)


def write_config(target, base, channel, version, other_base):
    config = (ROOT / "docs/site/_config.yml").read_text(encoding="utf-8")
    config, count = re.subn(r"^baseurl:.*$", f"baseurl: {base}", config, flags=re.MULTILINE)
    if count != 1:
        raise ValueError("docs/site/_config.yml must set baseurl once")
    config += f"\nlibera_docs:\n  channel: {channel}\n  version: \"{version}\"\n  other_base: {other_base}\n"
    (target / "_config.yml").write_text(config, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("destination", type=Path, help="Fresh staging directory")
    parser.add_argument("--channel", choices=("release", "dev"), required=True,
                        help="release = the root (latest release tag); dev = /dev/ (main)")
    parser.add_argument("--content-root", type=Path, default=ROOT,
                        help="Checkout the pages, images and Assets come from (default: this checkout)")
    parser.add_argument("--version", default="", help="Release version the root names, e.g. 2026.12.469")
    args = parser.parse_args()
    content = args.content_root.resolve()
    version = args.version.removeprefix("v")
    if args.channel == "release" and not re.fullmatch(r"[0-9]{4}\.[0-9]{1,2}\.[0-9]+", version):
        parser.error("--channel release needs --version year.month.build")
    base, other_base = (SITE_BASE, f"{SITE_BASE}/dev") if args.channel == "release" else (f"{SITE_BASE}/dev", SITE_BASE)
    target = args.destination
    if target.exists() and any(target.iterdir()):
        parser.error(f"Use a fresh staging directory: {target}")
    for folder in ("images", "ja", "_layouts", "assets/css"):
        (target / folder).mkdir(parents=True, exist_ok=True)

    write_config(target, base, args.channel, version or "main", other_base)
    run(TOOLS / "Stage-Documentation.py", target, "--source-root", content)
    shutil.copyfile(ROOT / "docs/site/_layouts/bilingual.html", target / "_layouts/bilingual.html")
    shutil.copyfile(ROOT / "docs/site/assets/css/liberadark.css", target / "assets/css/liberadark.css")
    shutil.copyfile(ROOT / "Editor/Assets/Brand/LiberaFx.ico", target / "assets/libera-fx.ico")
    copy_images(content, target)
    generator = content / "Tools/Generate-NodeReference.py"
    if content == ROOT or not generator.is_file():
        run(TOOLS / "Generate-NodeReference.py", target, "--assets", content / "Editor/Assets")
    else:
        run(generator, target)
    for language in ("", "ja"):
        shutil.copyfile(ROOT / "docs/site" / language / "release-notes.md", target / language / "release-notes.md")
    run(TOOLS / "Stage-ReleaseNotes.py", target, "--content-root", content)
    print(f"Staged the {args.channel} documentation ({version or 'main'}) for {base}/ from {content}")


if __name__ == "__main__":
    main()

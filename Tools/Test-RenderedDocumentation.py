"""Check staged Jekyll output, including local images, links and heading anchors.

Pages has two versions (#288): the root from the latest release tag and /dev/ from main. Check each rendered
version alone with its --base: every local link must stay inside that version, except the one marked
class="version-switch" link per page, which must lead to the other version's home in the same language.
"""
import argparse
import json
import re
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit


class Page(HTMLParser):
    def __init__(self, text):
        super().__init__(convert_charrefs=True)
        self.links = []
        self.ids = set()
        self.lang = None
        self.search_index = None
        self.search_input = False
        self.cards = []
        self.card_depth = 0
        self.card_title_tag = None
        self.robots = []
        self.switches = []
        self.text = text
        self.feed(text)

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        classes = attrs.get("class", "").split()
        if tag == "div":
            if self.card_depth:
                self.card_depth += 1
            elif "doc-card" in classes:
                self.card_depth = 1
                self.cards.append({"title_link": False, "code": False})
        if self.card_depth:
            if "doc-card-title" in classes:
                self.card_title_tag = tag
            if tag == "a" and self.card_title_tag and attrs.get("href"):
                self.cards[-1]["title_link"] = True
            if tag in ("pre", "code"):
                self.cards[-1]["code"] = True
        if tag == "html":
            self.lang = attrs.get("lang")
        if tag == "form" and attrs.get("id") == "site-search":
            self.search_index = attrs.get("data-index")
        if tag == "input" and self.search_index is not None:
            self.search_input = True
        if "id" in attrs:
            self.ids.add(attrs["id"])
        if tag == "meta" and attrs.get("name") == "robots":
            self.robots.append(attrs.get("content", ""))
        if tag == "a" and "version-switch" in classes:
            self.switches.append(attrs.get("href"))
            return
        for key in ("href", "src"):
            if attrs.get(key):
                self.links.append(attrs[key])

    def handle_endtag(self, tag):
        if tag == self.card_title_tag:
            self.card_title_tag = None
        if tag == "div" and self.card_depth:
            self.card_depth -= 1
            if not self.card_depth:
                self.card_title_tag = None


def check_cards(name, page):
    """The cards of the home page lead somewhere. The cards of other pages, such as the samples, may only show something."""
    home = name in ("index.html", "ja/index.html")
    errors = [f"{name}: missing home navigation cards"] if home and not page.cards else []
    for index, card in enumerate(page.cards, 1):
        if card["code"] or home and not card["title_link"]:
            errors.append(f"{name}: card {index} must render {'a title link' if home else 'its text'}, not a code block")
    return errors


def check_search(root, pages, base):
    """Each language has a generated search index whose links resolve, and every page has the search box."""
    errors = []
    for prefix in ("", "ja/"):
        index = root / f"{prefix}search.json"
        if not index.is_file():
            errors.append(f"{prefix}search.json: missing search index")
            continue
        entries = json.loads(index.read_text(encoding="utf-8"))
        sections = 0
        for entry in entries:
            target = entry["u"][len(base):] if entry["u"].startswith(base) else None
            if target is None or target not in pages or (prefix and not target.startswith(prefix)) or (
                    not prefix and target.startswith("ja/")):
                errors.append(f"{prefix}search.json: page outside the site or language: {entry['u']}")
                continue
            for anchor, heading, *_ in entry["s"]:
                sections += 1
                if anchor and anchor not in pages[target].ids:
                    errors.append(f"{prefix}search.json: missing anchor {entry['u']}#{anchor}")
                if not heading:
                    errors.append(f"{prefix}search.json: empty heading in {entry['u']}")
        if sections < 100:
            errors.append(f"{prefix}search.json: only {sections} sections indexed")
    for name, page in pages.items():
        expected = f"{base}ja/search.json" if name.startswith("ja/") else f"{base}search.json"
        if page.search_index != expected or not page.search_input:
            errors.append(f"{name}: missing search box for {expected}")
    return errors


def check_version_marks(name, page, args, base):
    """The version label or unreleased banner, noindex and the one link between the versions (#288)."""
    errors = []
    language = "ja/" if name.startswith("ja/") else ""
    if not args.channel:
        if page.switches:
            errors.append(f"{name}: version-switch link in a site checked without --channel")
        return errors
    other = "/" + args.other_base.strip("/") + "/" + language
    if [urljoin(base + name, link) for link in page.switches] != [other]:
        errors.append(f"{name}: needs exactly one version-switch link to {other}, found {page.switches}")
    noindex = any("noindex" in content for content in page.robots)
    if args.channel == "dev":
        if not noindex:
            errors.append(f"{name}: /dev/ pages must carry <meta name=\"robots\" content=\"noindex\">")
        if "unreleased-banner" not in page.ids:
            errors.append(f"{name}: missing the unreleased banner")
    else:
        if noindex:
            errors.append(f"{name}: release pages must stay indexable")
        if "docs-version" not in page.ids or f"v{args.version.lstrip('v')}" not in page.text:
            errors.append(f"{name}: missing the version label v{args.version.lstrip('v')}")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path)
    parser.add_argument("--base", default="/LiberaFX/", help="URL path the version is served at, e.g. /LiberaFX/dev/")
    parser.add_argument("--channel", choices=("release", "dev"),
                        help="Also check the version marks: release = version label and a /dev/ link; "
                             "dev = unreleased banner, noindex and a link to the release")
    parser.add_argument("--version", help="Release version the root names (with --channel release)")
    parser.add_argument("--other-base", help="URL path of the other version (with --channel)")
    args = parser.parse_args()
    base = "/" + args.base.strip("/") + "/"
    if args.channel and not args.other_base:
        parser.error("--channel needs --other-base")
    if args.channel == "release" and not args.version:
        parser.error("--channel release needs --version")
    root = args.site.resolve()
    pages = {p.relative_to(root).as_posix(): Page(p.read_text(encoding="utf-8")) for p in root.rglob("*.html")}
    if not pages:
        parser.error("No rendered HTML found")
    errors = []
    for name, page in pages.items():
        expected = "ja" if name.startswith("ja/") else "en"
        if page.lang != expected:
            errors.append(f"{name}: expected language {expected}")
        errors += check_cards(name, page)
        if re.search(r"<p>\s*\|[^<]*\|", page.text):
            errors.append(f"{name}: a table is shown as text; it needs an empty line before and after it")
        errors += check_version_marks(name, page, args, base)
        for link in page.links:
            url = urlsplit(urljoin("https://documentation.invalid" + base + name, link))
            if url.netloc != "documentation.invalid" or url.scheme not in ("http", "https"):
                continue
            path = unquote(url.path)
            if not path.startswith(base):
                errors.append(f"{name}: local URL escapes site base: {link}")
                continue
            target = path[len(base):]
            if not target or target.endswith("/"):
                target += "index.html"
            if not (root / target).is_file():
                errors.append(f"{name}: missing target {link}")
            elif url.fragment and target in pages and unquote(url.fragment) not in pages[target].ids:
                errors.append(f"{name}: missing anchor {link}")
    errors += check_search(root, pages, base)
    if errors:
        raise SystemExit("\n".join(sorted(set(errors))))
    print(f"Verified local links, images, anchors and languages across {len(pages)} rendered pages")


if __name__ == "__main__":
    main()

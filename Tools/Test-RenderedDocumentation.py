"""Check staged Jekyll output, including local images, links and heading anchors."""
import argparse
import json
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


def check_search(root, pages):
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
            target = entry["u"][len("/LiberaFX/"):] if entry["u"].startswith("/LiberaFX/") else None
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
        expected = "/LiberaFX/ja/search.json" if name.startswith("ja/") else "/LiberaFX/search.json"
        if page.search_index != expected or not page.search_input:
            errors.append(f"{name}: missing search box for {expected}")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path)
    args = parser.parse_args()
    root = args.site.resolve()
    pages = {p.relative_to(root).as_posix(): Page(p.read_text(encoding="utf-8")) for p in root.rglob("*.html")}
    if not pages:
        parser.error("No rendered HTML found")
    errors = []
    for name, page in pages.items():
        expected = "ja" if name.startswith("ja/") else "en"
        if page.lang != expected:
            errors.append(f"{name}: expected language {expected}")
        if name in ("index.html", "ja/index.html") and not page.cards:
            errors.append(f"{name}: missing home navigation cards")
        for index, card in enumerate(page.cards, 1):
            if not card["title_link"] or card["code"]:
                errors.append(f"{name}: navigation card {index} must render a title link, not a code block")
        for link in page.links:
            url = urlsplit(urljoin("https://documentation.invalid/LiberaFX/" + name, link))
            if url.netloc != "documentation.invalid" or url.scheme not in ("http", "https"):
                continue
            path = unquote(url.path)
            if not path.startswith("/LiberaFX/"):
                errors.append(f"{name}: local URL escapes site base: {link}")
                continue
            target = path[len("/LiberaFX/"):]
            if not target or target.endswith("/"):
                target += "index.html"
            if not (root / target).is_file():
                errors.append(f"{name}: missing target {link}")
            elif url.fragment and target in pages and unquote(url.fragment) not in pages[target].ids:
                errors.append(f"{name}: missing anchor {link}")
    errors += check_search(root, pages)
    if errors:
        raise SystemExit("\n".join(sorted(set(errors))))
    print(f"Verified local links, images, anchors and languages across {len(pages)} rendered pages")


if __name__ == "__main__":
    main()

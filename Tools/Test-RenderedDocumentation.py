"""Check staged Jekyll output, including local images, links and heading anchors."""
import argparse
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit


class Page(HTMLParser):
    def __init__(self, text):
        super().__init__(convert_charrefs=True)
        self.links = []
        self.ids = set()
        self.lang = None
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
    if errors:
        raise SystemExit("\n".join(sorted(set(errors))))
    print(f"Verified local links, images, anchors and languages across {len(pages)} rendered pages")


if __name__ == "__main__":
    main()

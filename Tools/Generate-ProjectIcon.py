"""Generates the .lfxproj document icon from the brand icon.

A light page with a folded corner and the LIBERA FX mark, so a project file reads as a document of the
app rather than the app itself. Writes Editor/Assets/Brand/LiberaFxProject.ico (Windows) and .icns (macOS).

    python Tools/Generate-ProjectIcon.py
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

BRAND = Path(__file__).resolve().parent.parent / "Editor" / "Assets" / "Brand"
SIZE = 1024


def page() -> Image.Image:
    canvas = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    left, top, right, bottom, fold, radius = 176, 48, 848, 976, 208, 56
    outline = [(left + radius, top), (right - fold, top), (right, top + fold), (right, bottom - radius),
               (right - radius, bottom), (left + radius, bottom), (left, bottom - radius), (left, top + radius)]
    shadow = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    ImageDraw.Draw(shadow).polygon([(x + 10, y + 18) for x, y in outline], fill=(0, 0, 0, 110))
    canvas.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(18)))
    sheet = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    draw = ImageDraw.Draw(sheet)
    draw.polygon(outline, fill=(244, 244, 250, 255))
    for cx, cy in [(left + radius, bottom - radius), (right - radius, bottom - radius), (left + radius, top + radius)]:
        draw.ellipse([cx - radius, cy - radius, cx + radius, cy + radius], fill=(244, 244, 250, 255))
    draw.rectangle([left + radius, top, right - fold, bottom], fill=(244, 244, 250, 255))
    draw.rectangle([left, top + radius, right, bottom - radius], fill=(244, 244, 250, 255))
    draw.rectangle([left + radius, top + fold, right - radius, bottom], fill=(244, 244, 250, 255))
    # The folded corner.
    draw.polygon([(right - fold, top), (right - fold, top + fold - 24), (right - fold + 24, top + fold), (right, top + fold)],
                 fill=(206, 204, 228, 255))
    # Cut the page's top-right corner off along the fold.
    mask = Image.new("L", canvas.size, 255)
    ImageDraw.Draw(mask).polygon([(right - fold, top - 1), (right + 1, top - 1), (right + 1, top + fold)], fill=0)
    sheet.putalpha(Image.composite(sheet.getchannel("A"), Image.new("L", canvas.size, 0), mask))
    canvas.alpha_composite(sheet)
    return canvas


def compose() -> Image.Image:
    canvas = page()
    mark = Image.open(BRAND / "LiberaFx.png").convert("RGBA").resize((560, 560), Image.LANCZOS)
    canvas.alpha_composite(mark, (232, 330))
    return canvas


def main() -> None:
    icon = compose()
    icon.save(BRAND / "LiberaFxProject.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    icon.save(BRAND / "LiberaFxProject.icns")
    print("Wrote LiberaFxProject.ico and .icns to", BRAND)


if __name__ == "__main__":
    main()

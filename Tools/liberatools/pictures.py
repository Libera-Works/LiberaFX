"""Compares two pictures: how much of them differs, and a picture of the difference."""
from pathlib import Path

from PIL import Image, ImageChops


def heat_palette() -> list[int]:
    palette = []
    for value in range(256):
        t = value / 255.0
        red = min(1.0, t * 3.0)
        green = min(1.0, max(0.0, t * 3.0 - 1.0))
        blue = min(1.0, max(0.0, t * 3.0 - 2.0))
        palette += [int(red * 255), int(green * 255), int(blue * 255)]
    return palette


def compare(path_a: str | Path, path_b: str | Path, threshold: int, heat_path: str | Path) -> dict:
    """The share of pixels whose largest channel differs by more than the threshold, the mean and the largest difference (0-255).
    The difference goes to heat_path: black where the pictures agree, red to yellow to white where they differ."""
    a = Image.open(path_a).convert("RGB")
    b = Image.open(path_b).convert("RGB")
    note = ""
    if a.size != b.size:
        note = f"sizes differ ({a.size[0]}x{a.size[1]} vs {b.size[0]}x{b.size[1]}): second scaled"
        b = b.resize(a.size, Image.BILINEAR)
    red, green, blue = ImageChops.difference(a, b).split()
    largest = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    histogram = largest.histogram()
    pixels = a.size[0] * a.size[1]
    over = sum(histogram[threshold + 1:]) * 100.0 / pixels
    mean = sum(value * count for value, count in enumerate(histogram)) / pixels
    peak = max((value for value, count in enumerate(histogram) if count), default=0)
    heat = largest.point(lambda value: min(255, value * 4)).convert("P")
    heat.putpalette(heat_palette())
    heat.convert("RGB").save(heat_path)
    return {"over": round(over, 2), "mean": round(mean, 2), "max": peak, "note": note}

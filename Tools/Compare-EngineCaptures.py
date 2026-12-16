"""#279: compares the images the three engines drew of one scene after a full engine run.

Usage: python Tools/Compare-EngineCaptures.py <captures folder> [--previous <diff.json of the last full run>]
           [--config Tools/engine-capture-pairs.json]

For every comparison and image of the config it looks up <captures>/<engine>/<test>/<image>.png (FAIL_<test> too) and
writes, under <captures>/diff/<comparison>/<image>/:
  <engine>.png              each engine's image
  <a>-vs-<b>.png            the difference: black where the engines agree, red to yellow to white where they differ
For each pair it measures: the share of pixels whose largest channel difference is above the threshold, the mean and
the largest difference (8-bit steps, 0-255). The rows go to <captures>/diff.json and <captures>/diff.md and are printed,
with the change since --previous (a share that grew by 2 points or more is marked "!").
Images of different sizes are compared after scaling the second to the first's size (noted). Report only: the exit code
is 0 unless the arguments are wrong.
"""
import argparse
import json
import os
import shutil
import sys

from PIL import Image, ImageChops

PAIRS = [("unreal", "unity"), ("unreal", "godot"), ("unity", "godot")]
GROWTH_POINTS = 2.0


def heat_palette():
    palette = []
    for value in range(256):
        t = value / 255.0
        red = min(1.0, t * 3.0)
        green = min(1.0, max(0.0, t * 3.0 - 1.0))
        blue = min(1.0, max(0.0, t * 3.0 - 2.0))
        palette += [int(red * 255), int(green * 255), int(blue * 255)]
    return palette


def find_image(root, engine, test, image):
    for folder in (test, "FAIL_" + test):
        path = os.path.join(root, engine, folder, image + ".png")
        if os.path.isfile(path):
            return path, folder.startswith("FAIL_")
    return None, False


def compare(path_a, path_b, threshold, heat_path):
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("captures")
    parser.add_argument("--previous", default="")
    parser.add_argument("--config", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "engine-capture-pairs.json"))
    arguments = parser.parse_args()
    root = os.path.abspath(arguments.captures)
    if not os.path.isdir(root):
        print(f"No captures folder: {root}")
        return 2
    with open(arguments.config, encoding="utf-8") as stream:
        config = json.load(stream)
    threshold = int(config.get("threshold", 16))
    previous = {}
    if arguments.previous and os.path.isfile(arguments.previous):
        with open(arguments.previous, encoding="utf-8") as stream:
            for row in json.load(stream).get("rows", []):
                previous[(row["comparison"], row["image"], row["pair"])] = row

    output = os.path.join(root, "diff")
    if os.path.isdir(output):
        shutil.rmtree(output)
    rows = []
    for comparison in config["comparisons"]:
        for image, notes in comparison["images"].items():
            folder = os.path.join(output, comparison["name"], image)
            found = {}
            for engine, test in comparison["tests"].items():
                path, failed = find_image(root, engine, test, image)
                if path:
                    os.makedirs(folder, exist_ok=True)
                    shutil.copyfile(path, os.path.join(folder, engine + ".png"))
                    found[engine] = (path, failed)
            for first, second in PAIRS:
                row = {"comparison": comparison["name"], "image": image, "pair": f"{first}-{second}", "notes": notes}
                missing = [engine for engine in (first, second) if engine not in found]
                if missing:
                    row.update({"over": None, "mean": None, "max": None, "note": "no image from " + ", ".join(missing)})
                else:
                    row.update(compare(found[first][0], found[second][0], threshold,
                                       os.path.join(folder, f"{first}-vs-{second}.png")))
                    failed = [engine for engine in (first, second) if found[engine][1]]
                    if failed:
                        row["note"] = "; ".join(filter(None, [row["note"], "failed test: " + ", ".join(failed)]))
                before = previous.get((row["comparison"], row["image"], row["pair"]))
                row["previousOver"] = before.get("over") if before else None
                rows.append(row)

    with open(os.path.join(root, "diff.json"), "w", encoding="utf-8", newline="\n") as stream:
        json.dump({"threshold": threshold, "rows": rows}, stream, indent=2)
    lines = [f"Engine image comparison (#279): share of pixels differing by more than {threshold}/255, mean and largest "
             f"difference (0-255). Images: {output}", "",
             "| Comparison | Image | Pair | Over % | Change | Mean | Max | Note |",
             "| --- | --- | --- | --- | --- | --- | --- | --- |"]
    for row in rows:
        if row["over"] is None:
            change = ""
        elif row["previousOver"] is None:
            change = "new"
        else:
            delta = row["over"] - row["previousOver"]
            change = f"{delta:+.2f}" + (" !" if delta >= GROWTH_POINTS else "")
        cells = [row["comparison"], row["image"], row["pair"],
                 "-" if row["over"] is None else f"{row['over']:.2f}", change,
                 "-" if row["mean"] is None else f"{row['mean']:.2f}", "-" if row["max"] is None else str(row["max"]),
                 "; ".join(filter(None, [row["note"], row["notes"]]))]
        lines.append("| " + " | ".join(cells) + " |")
    text = "\n".join(lines) + "\n"
    with open(os.path.join(root, "diff.md"), "w", encoding="utf-8", newline="\n") as stream:
        stream.write(text)
    sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())

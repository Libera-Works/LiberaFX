"""The GPU Decal Renderer draws a decal for each living particle at its place (#175, docs/site/decal-renderer.md).

16 particles in a row, 0.5 m apart, go 0.1 m/s along z, each with a decal of 1 m on the ground below: a strip of 8.5 m."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
SECONDS = (1, 3)
decals = Scene('point-set/gpu-decal.lfxp', manual_root=True, view=View(10, ground=True))
done = 0
for second in SECONDS:
    decals.step(60 * (second - done), rendered=True).picture(str(second))
    done = second
away = Scene('point-set/gpu-decal.lfxp', manual_root=True, position=(1, 0, 2), view=View(10, ground=True)).step(60, rendered=True).picture('1')
SCENES = {'decals': decals, 'owner elsewhere': away}


def check(records: dict[str, Record]) -> None:
    away, home = (record.pictures['1'] for record in (records['owner elsewhere'], records['decals']))
    pixels = [[(x, y) for y in range(p.size) for x in range(p.size) if max(p.pixel(x, y)) > .1] for p in (home, away)]
    must(all(pixels), 'the decals of an owner that stands elsewhere are drawn')
    left, bottom = ([pick(pixel[axis] for pixel in lit) * home.view.metres / home.size for lit in pixels] for axis, pick in ((0, min), (1, max)))
    must(abs(left[1] - left[0] - 1) < .05 and abs(bottom[0] - bottom[1] - 2) < .05, f'an owner at (1, 0, 2) has its decals {left[1] - left[0]:.2f} m to the right and {bottom[0] - bottom[1]:.2f} m farther')
    middles = []
    for second in SECONDS:
        picture = records['decals'].pictures[str(second)]
        half, scale = picture.size // 2, picture.view.metres / picture.size
        lit = [(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .1]
        must(lit, f'{second} s: the decals are drawn')
        left, right, top, bottom = (pick(pixel[axis] for pixel in lit) for axis, pick in ((0, min), (0, max), (1, min), (1, max)))
        width, depth = (right - left + 1) * scale, (bottom - top + 1) * scale
        must(abs(width - 8.5) < .1 and abs((left + right + 1) / 2 - half) * scale < .05, f'{second} s: the row is {width:.2f} m long, not 8.5, from {left} to {right}')
        must(abs(depth - 1) < .1, f'{second} s: a decal is {depth:.2f} m deep, not 1')
        must(len(lit) * scale * scale > .7 * width * depth, f'{second} s: no decal is missing: {len(lit) * scale * scale:.2f} m2 are lit')
        middles.append((half - (top + bottom + 1) / 2) * scale)
    moved = middles[1] - middles[0]
    must(abs(moved - .1 * (SECONDS[1] - SECONDS[0])) < .07, f'the row goes 0.1 m/s: {moved:.3f} m in {SECONDS[1] - SECONDS[0]} s')

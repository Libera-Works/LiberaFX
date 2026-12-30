"""Each camera draws the cards of its own distance and of the quality tier, fades them by itself, and what no camera draws rests (#146, #185, #236, #249, #254, #391).

docs/design/quality-lod.md. quality-lod: red is always on, green from Medium up, blue on High closer than 20 m. quality-lod-fade-*: on closer than
20 m; its colour is red, and yellow while it fades out. quality-stop-*: off on Low, and what was in it is gone. feature-levels-*: for the Feature
Level of each renderer of one engine: red is always on, blue is off at level 3, green and a magenta GPU sprite at level 1."""
from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must


def view(metres_away: float, size: int = 160, wide: float = 4.4) -> View:
    return View(wide, (0, 0, -metres_away), (0, 0, 0), (0, 1, 0), size=size)


NEAR, FAR = view(5), view(30)
FADES = {'fade': 0, 'fade-gpu': 0, 'fade-model': 0, 'fade-cpu-ribbon': 150, 'fade-gpu-ribbon': 150, 'fade-direct-ribbon': 150}   # frames until it is there
TRAILS = 'skip-cpu-trail', 'skip-gpu-trail'
FLUIDS = 'quality-stop-fluid-2d', 'quality-stop-fluid-3d'
TIERS = {'High': (2, 60), 'Low': (0, 8), 'High again': (2, 3), 'High later': (2, 57)}   # and the frames there

SCENES = {'cards': Scene('draw-order/quality-lod.lfxp', view=NEAR, beside=FAR, also=LIMITED).tier(2).step(6, rendered=True).picture('High').tier(0).step(6, rendered=True).picture('Low')}
for name, grown in FADES.items():
    SCENES[name] = (Scene(f'draw-order/quality-lod-{name}.lfxp', view=NEAR, beside=view(6)).tier(2).step(grown + 4, rendered=True).picture('both near')
                    .look(FAR, beside=True).step(4, rendered=True).picture('fading'))
for name in TRAILS:
    SCENES[name] = (Scene(f'draw-order/quality-lod-{name}.lfxp', view=NEAR, beside=FAR).tier(2).step(40, rendered=True).picture('near')
                    .look(FAR).step(24, rendered=True).picture('away').look(NEAR).step(6, rendered=True).picture('back'))
for name in FLUIDS:
    scene = SCENES[name] = Scene(f'draw-order/{name}.lfxp', view=view(5, wide=6))
    for when, (tier, frames) in TIERS.items():
        scene.tier(tier).step(frames, rendered=True).picture(when)
for engine in ('godot', 'unity', 'unreal'):
    for level in (1, 3):
        SCENES[f'{engine} level {level}'] = Scene(f'draw-order/feature-levels-{engine}-{level}.lfxp', view=view(5, wide=8), only=engine).tier(2).step(12, rendered=True).picture('drawn')


def pixels(picture: Picture) -> dict[str, int]:
    count = dict.fromkeys(('red', 'green', 'blue', 'yellow', 'magenta'), 0)
    names = {(1, 0, 0): 'red', (0, 1, 0): 'green', (0, 0, 1): 'blue', (1, 1, 0): 'yellow', (1, 0, 1): 'magenta'}
    for y in range(picture.size):
        for x in range(picture.size):
            color = picture.pixel(x, y)
            if max(color) > .5 and (name := names.get(tuple(int(value > .4) for value in color))):
                count[name] += 1
    return count


def check(records: dict[str, Record]) -> None:
    wrong = []

    def drawn(where: str, picture: Picture, wanted: str) -> None:
        """wanted: these colours and no other."""
        seen = pixels(picture)
        if {name for name, count in seen.items() if count > (20 if name in wanted.split() else 0)} != set(wanted.split()):
            wrong.append(f'{where}: drawn is {seen}, not only {wanted or "nothing"}')

    cards = records['cards']
    drawn('High, 5 m', cards.pictures['High'], 'red green blue')
    drawn('High, 30 m', cards.beside['High'], 'red green')
    drawn('Low, 5 m', cards.pictures['Low'], 'red')
    drawn('Low, 30 m', cards.beside['Low'], 'red')
    for name in FADES:
        if name in records:
            for when, camera, wanted in (('both near', 'near', 'red'), ('both near', 'other', 'red'), ('fading', 'near', 'red'), ('fading', 'other', 'yellow')):
                drawn(f'{name}, {when}, {camera} camera', (records[name].pictures if camera == 'near' else records[name].beside)[when], wanted)
    for name in TRAILS:
        if name in records:
            red = {when: pixels(picture)['red'] for when, picture in records[name].pictures.items()}
            if red['near'] < 20 or red['away'] or red['back'] * 2 < red['near']:
                wrong.append(f'{name}: the whole trail is there when a camera comes back, and nothing while none is near: {red} pixels')
    for name in FLUIDS:
        if name in records:
            lit = {when: sum(value > .35 for value in picture.bright()) for when, picture in records[name].pictures.items()}
            if lit['High'] < 20 or lit['Low'] or lit['High again'] * 4 >= lit['High'] * 3 or lit['High later'] * 2 <= lit['High']:
                wrong.append(f'{name}: fire on High, none on Low, and back on High it begins anew: {lit} pixels')
    for level, wanted in ((1, 'red blue'), (3, 'red green magenta')):
        name = f'{cards.engine} level {level}'
        if name in records:
            drawn(f'Feature Level {level}', records[name].pictures['drawn'], wanted)
    must(not wrong, '; '.join(wrong))

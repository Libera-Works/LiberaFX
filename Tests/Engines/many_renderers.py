"""Every renderer of one CPU system is drawn, each in its own colour and size, and Stop leaves nothing (#420, docs/design/docs-of-renderers.md).

Seen from above: at z = 3 two sprites, red of 2 m and green of 1 m; at z = -2 the red sprite again and a blue box of 1 m. The sample
CpuTrailLights has a sprite, a ribbon and a light in one system and shows something. (Godot's Compatibility renderer has no procedural textures
for it.)"""
from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

SHAPES = ((-1, 3, 2, 'red'), (1.5, 3, 1, 'green'), (-1, -2, 2, 'red'), (1.5, -2, 1, 'blue'))   # x, z, metres
ABOVE = View(10)
SCENES = {'shapes': Scene('effect-node/many-renderers.lfxp', view=ABOVE, also=LIMITED).step(10, rendered=True).picture('playing').stop().step(2, rendered=True).picture('stopped'),
          'sample': Scene('samples/CpuTrailLights.lfxp', view=ABOVE).step(60, rendered=True).picture('playing')}


def expect(picture: Picture, x: float, z: float, wanted: str, told: str) -> None:
    must(picture.name((x, 0, z)) == wanted, f'{told}: ({x:.2f}, {z:.2f}) is {picture.at((x, 0, z))}, not {wanted}')


def check(records: dict[str, Record]) -> None:
    pictures = records['shapes'].pictures
    for x, z, metres, color in SHAPES:
        for part, wanted in ((0, color), (.4, color), (.6, 'black')):
            for right, ahead in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                at = x + right * part * metres, z + ahead * part * metres
                expect(pictures['playing'], *at, wanted, f'the {color} shape of {metres} m')
                expect(pictures['stopped'], *at, 'black', 'after Stop')
    if 'sample' not in records:
        return
    lit = sum(value > .1 for value in records['sample'].pictures['playing'].bright())
    must(lit > 80, f'CpuTrailLights is drawn: {lit} pixels')

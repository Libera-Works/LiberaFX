"""The instances of one effect share a draw, as effects do, and a picture shows no difference (#652, docs/design/draw-batching.md).

Seen from above. A square covers what is below it; its place is its color, and x the seconds that it lives (Tests/ManyGroupsFixture.cs). Squares that lie over
each other, spawned from the lowest and from the highest: the highest is seen. 400 squares take as many draws as one alone: an engine may need one for
each camera."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

FILE = 'effect-node/many-instances.lfxp'
ABOVE, BESIDE = View(4, at=(1, 0, 0), eye=(1, 10, 0)), View(4, at=(1, 0, 0), eye=(1, 20, 0))
LOW, HIGH = (1, 0, 0), (.5, 1.5, 0)   # red, yellow-green; both are at (0.75, 0, 0)
SIDE = 20


def begin(*places: tuple) -> Scene:
    scene = Scene(Effect(FILE), view=ABOVE, beside=BESIDE).step(2, rendered=True)
    for place in places:
        scene.signal('place', *place)
    return scene.step(2, rendered=True).read('two').picture('two')


many = Scene(Effect(FILE), view=View(SIDE / 2 + 2, at=(SIDE / 4 + 1, 0, SIDE / 4), eye=(SIDE / 4 + 1, 10, SIDE / 4)))
for index in range(SIDE * SIDE):
    many.signal('place', 1 + index % SIDE / 2, .5, index // SIDE / 2)
    if index == 0:
        many.step(2, rendered=True).read('alone')
    if index % 100 == 99:
        many.step(1, rendered=True)   # a frame takes 256 Signals with a value
SCENES = {
    # One after the other leaves: the highest after half a second, when the other goes on alone. Then a new one joins it.
    'low first': begin(LOW, HIGH).pause().step(4, rendered=True).picture('paused').pause(False).step(40, rendered=True).read('one').picture('one')
    .signal('place', *HIGH).step(2, rendered=True).read('joined').picture('joined'),
    'high first': begin(HIGH, LOW),
    'many': many.step(2, rendered=True).read('all').picture('all'),
}


def check(records: dict[str, Record]) -> None:
    for name in ('low first', 'high first'):
        record = records[name]
        for when in ('two', 'paused', 'one', 'joined'):
            if when not in record.pictures:
                continue
            for camera, pictures in (('', record.pictures), (', beside', record.beside)):
                seen = [pictures[when].name((x, 0, 0)) for x in (.25, .75, 1.25)]
                # Yellow-green is a mixed color.
                must(seen == (['black', 'red', 'red'] if when == 'one' else ['mixed', 'mixed', 'red']), f'{name}, {when}{camera}: {seen}')
    for name, when, like, alone in (('low first', 'two', 'low first', 'one'), ('low first', 'joined', 'low first', 'one'),
                                    ('high first', 'two', 'low first', 'one'), ('many', 'all', 'many', 'alone')):
        effect, single = records[name][when].effects[0], records[like][alone].effects[0]
        must(single.particles == 1 and single.draws > 0, f'{like}, {alone}: {single.particles} squares in {single.draws} draws')
        must(effect.draws == single.draws, f'{name}, {when}: {effect.draws} draws for {effect.particles} squares, and {single.draws} for one alone')
    everything = records['many']
    must(everything['all'].effects[0].particles == SIDE * SIDE, f'{everything["all"].effects[0].particles} squares live')
    dark = [(x, z) for x in range(SIDE) for z in range(SIDE) if max(everything.pictures['all'].at((1 + x / 2, 0, z / 2))) < .1]
    must(not dark, f'{len(dark)} squares are missing, the first at {dark[:3]}')

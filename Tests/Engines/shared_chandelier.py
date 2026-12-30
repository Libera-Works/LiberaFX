"""One effect burns a flame on every candle that the objects of the engine publish under a shared name (#201, docs/design/shared-point-sets.md).

Chandelier A gives its child objects, B points of its own space, C points of the world. When B goes, its candles read Alive 0 for a
moment (flames of size 0), and are gone then. Before anything publishes, the effect's read dangles (#203)."""
from liberatools.engine_tests import Particle, Record, Scene, cell, must

NAME = 'SM_Chandelier/Candles'
CANDLES = {'A': ((0, 2, 0), [(.5, 2, 0), (-.25, 2, .433), (-.25, 2, -.433)]), 'B': ((3, 3, 1), [(3.4, 3, 1), (2.6, 3, 1)]), 'C': ((-2, 2.5, 2), [(-2, 2.6, 2)])}
RISE, SIZE = .4 * .5, .06
APART = None   # which frame of the engine a source publishes in is up to the engine
scene = Scene('shared-chandelier/shared-chandelier.lfxp', cpu={'flames': cell('shared-chandelier/shared-chandelier.txt', 0, 1)})
scene.shared.append(NAME)
scene.step(3, rendered=True).read('dangling')
for (name, (place, candles)), how in zip(CANDLES.items(), ('children', 'local', 'world')):
    scene.publish(name, NAME, candles, how, place)
SCENES = {'lights': scene.step(60, rendered=True).read('lit').remove_source('B').step(40, rendered=True).read('grace').step(150, rendered=True).read('gone')}


def on_candle(flame: Particle, candle: tuple) -> bool:
    x, y, z = (a - b for a, b in zip(flame.position, candle))
    return abs(x) < 1e-3 and abs(z) < 1e-3 and -1e-3 < y < RISE + .05


def check(records: dict[str, Record]) -> None:
    record = records['lights']
    must(record['dangling'].dangling == [NAME], f'a name that nobody publishes dangles, not {record["dangling"].dangling}')
    must(record['lit'].dangling == [], f'nothing dangles any more, but {record["lit"].dangling}')
    every = [candle for _, candles in CANDLES.values() for candle in candles]
    flames = record['lit'].cpu['flames'].values()
    for flame in flames:
        must(any(on_candle(flame, candle) for candle in every), f'the flame at {flame.position} is on no candle')
        must(abs(flame.size[0] - SIZE) < 1e-5, f'a candle that is published burns at full size, not {flame.size[0]}')
    for candle in every:
        must(any(on_candle(flame, candle) for flame in flames), f'the candle at {candle} has no flame')
    stats = record['lit'].shared[NAME]
    must((stats.publishers, stats.points, stats.readers) == (3, 6, 1), f'{stats}, not 3 publishers, 6 points and 1 reader')
    old = CANDLES['B'][1]
    left = [flame for flame in record['grace'].cpu['flames'].values() if any(on_candle(flame, candle) for candle in old)]
    must(len(left) > 0 and all(flame.size[0] < 1e-6 for flame in left), f'the candles that went read Alive 0 for a moment: {[flame.size[0] for flame in left]}')
    must(all(abs(flame.size[0] - SIZE) < 1e-5 for flame in record['grace'].cpu['flames'].values() if flame not in left), 'the other flames burn on')
    must(not any(on_candle(flame, candle) for flame in record['gone'].cpu['flames'].values() for candle in old), 'after a moment they are gone')
    must(record['gone'].shared[NAME].publishers == 2, f'two publishers are left, not {record["gone"].shared[NAME].publishers}')

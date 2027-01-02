"""The surface of a Fluid 3D throws points where it is hit, and GPU particles are born from them (#399, docs/design/fluid-spray.md).

Water pours into a pool, 0.6 m deep, in a box of 2 m. Each point makes two Drops, which keep the place and the velocity of their birth. Still water
throws nothing, a second play throws the same to the bit, and what has no room is counted. Water that is off on Low throws nothing, and begins
anew when it is on again. The foam of the same water is born on it and goes with it: not thrown up, as a drop is."""
import math

from liberatools.engine_tests import Effect, Record, Scene, must

FROM_SPEED, HIGHEST, WIDEST = 1.25, .85, .4   # the jet meets the pool in the middle of the box
APART = None   # each engine writes the numbers of a fluid in its own precision


def effect(name: str, **arguments) -> Effect:
    return Effect(f'point-set/{name}.lfxp', names=f'point-set/{name}.nodes.txt', gpu={'Drops': 1 if name.endswith('full') else 8192}, **arguments)


def play(name: str) -> Scene:
    return Scene(effect(name)).step(150, rendered=True).read('end')


SCENES = {'still': play('fluid-spray-still'), 'pour': play('fluid-spray'), 'again': play('fluid-spray'), 'full': play('fluid-spray-full'),
          'foam': play('fluid-spray-foam'), 'calm': play('fluid-spray-foam-still'),
          'off': Scene(effect('fluid-spray-stop', plays=False)).tier(2).play().step(90, rendered=True).read('on')
          .tier(0).step(30, rendered=True).read('off').tier(2).step(90, rendered=True).read('on again')}


def check(records: dict[str, Record]) -> None:
    still, pour, again, full = (records[name]['end'] for name in ('still', 'pour', 'again', 'full'))
    must(still.births['Drops'].events == 0 and not still.gpu['Drops'], f'still water throws nothing: {still.births}')
    born, drops = pour.births['Drops'], pour.gpu['Drops']
    must(born.events > 20 and born.births == 2 * born.events and born.dropped == 0, f'every point makes two drops: {born}')
    must(len(drops) == born.births, f'every drop lives: {len(drops)} of {born.births}')
    must(len({one.position for one in drops.values()}) == born.events, 'every point has a place of its own')
    for one in drops.values():
        x, y, z = one.position
        must(-1e-4 < y < HIGHEST and math.hypot(x - 1, z - 1) <= WIDEST, f'{one.id} starts where the jet meets the pool: {one.position}')
        must(math.hypot(*one.velocity) >= FROM_SPEED and one.velocity[1] > 0, f'{one.id} is thrown up, faster than From speed: {one.velocity}')
    must(again.gpu['Drops'] == drops, 'a second play throws the same drops, to the bit')
    must(still.effects[0].unborn == 0 and pour.effects[0].unborn == 0, 'with room for all, nothing is counted')
    dropped, counted = full.births['Drops'].dropped, full.effects[0].unborn
    must(dropped > 20 and 0 < counted <= dropped, f'the statistics count what had no room: {counted} of {dropped}')
    foam, calm = records['foam']['end'], records['calm']['end']
    patches = foam.gpu['Drops']
    must(calm.births['Drops'].events == 0, f'still water has no foam: {calm.births}')
    must(foam.births['Drops'].events > 20 and all(-1e-4 < one.position[1] < 1 for one in patches.values()), f'foam lies where the water is churned: {foam.births}')
    must(any(one.velocity[1] <= 0 for one in patches.values()), 'foam goes with the water, which falls in some places; a drop is always thrown up')
    on, off, later = (records['off'][when].births['Drops'].events for when in ('on', 'off', 'on again'))
    must(on > 20 and off == on and later > off, f'water that is off throws nothing: {on}, {off}, {later} points')

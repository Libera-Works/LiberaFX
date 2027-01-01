"""Effects collect a Sphere that the engine moves, and objects of the engine feel the Fields of an effect (#100, #562, docs/design/world-layers.md, actor-field.md).

The Hand is a Field Source of the engine at x = 5: a Sphere of 0.5 m with strength 0.5 and four Channels. The Pebble effect at x = 4 reads it, on the
CPU and on the GPU, unless the Hand ignores the effect, is switched off or is gone. The Gust effect publishes wind that blows up, with physics; a
receiver of the engine feels it, half of it a metre outside of its box, and nothing once the effects have stopped.
A Hand that ignores the Pebble from before its Play does not push it either, until it no longer ignores it."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

SEEN = {'pebble': cell('wf/field-glue.txt', 1, 2), 'spinner': cell('wf/field-actor.txt', 0, 1)}
SCENES = {'hand and wind': Scene(Effect('wf/gust.lfxp'), Effect('wf/pebble.lfxp', manual_root=True, position=(4, 0, 0), cpu=SEEN, gpu={'gpu': 0}, names='wf/field-actor.txt'))
          .field_source('Hand', ('Libera.Hand.Left',), (5, 0, 0), .5, .5, (.1, .2, .3, .4)).receiver('wind', ('Libera.Wind',), [(2, 0, 0), (.5, 0, 0), (10, 0, 0)])
          .step(6).read('seen').change_field('Hand', ignored=1).step(3).read('ignored').change_field('Hand').step(3).read('seen again')
          .change_field('Hand', enabled=False).step(3).read('off').change_field('Hand').step(3).read('on').move_source('Hand', (20, 0, 0)).step(3).read('away')
          .change_field('Hand', bone=(5, 0, 0)).step(3).read('posed by a bone').change_field('Hand', lost=True).step(3).read('posed by no bone')
          .move_source('Hand', (5, 0, 0)).change_field('Hand').step(3).read('back').remove_source('Hand').step(3).read('gone')
          .stop(0).stop(1).step(3, rendered=True).read('stopped'),
          'chosen before Play': Scene(Effect('wf/pebble.lfxp', manual_root=True, position=(4, 0, 0), cpu=SEEN, names='wf/field-actor.txt', plays=False))
          .field_source('Hand', ('Libera.Hand.Left',), (5, 0, 0), .5, .5, (.1, .2, .3, .4)).change_field('Hand', ignored=0).play().step(6).read('ignored')
          .change_field('Hand').step(3).read('seen')}


def near(values: tuple, wanted: tuple) -> bool:
    return all(abs(a - b) < 1e-4 for a, b in zip(values, wanted, strict=True))


def check(records: dict[str, Record]) -> None:
    record = records['hand and wind']
    seen = record['seen']
    must(all(state.together == 2 for state in seen.effects), 'both effects are stepped in one go')
    half, full, far = seen.felt['wind']
    must(near(half.force, (0, 1.5, 0)) and near((half.influence,), (.5,)) and half.count == 1, f'a metre outside of its box the wind is half: {half}')
    must(near(full.force, (0, 3, 0)) and far.count == 0, f'in the box it is whole, and far away there is none: {full}, {far}')
    must(seen.pushes == 1, f'the physics of the engine gets one force: {seen.pushes}')
    inside, beside = (seen.cpu['pebble'][index].color for index in (1, 2))
    must(near(inside[1:3], (-.5, 1)), f'in the Hand: {inside}')
    must(near(beside[1:], (.5, 0, .5)), f'beside the Hand, pushed by 2 x its strength x the weight 0.5: {beside}')
    around = seen.cpu['spinner'][2].color   # at x = 6, weight 0.75: the push goes around the Hand, not away from it
    must(near((around[0], around[1] ** 2 + around[2] ** 2, around[3]), (0, .75 ** 2, .1)), f'Around pushes along the Hand, and reads its Channels: {around}')
    twin = next(iter(seen.gpu['gpu'].values()))
    must(near(twin.color, (*around[:3], .75)) and near(twin.size, (.1, .4)), f'the GPU reads the same: {twin}, {around}')
    for when, push in (('ignored', 0), ('seen again', .5), ('off', 0), ('on', .5), ('away', 0), ('posed by a bone', .5), ('posed by no bone', 0), ('back', .5), ('gone', 0)):
        must(near((record[when].cpu['pebble'][2].color[3],), (push,)), f'{when}: the Hand pushes with {push}: {record[when].cpu["pebble"][2].color}')
    for when, push in (('ignored', 0), ('seen', .5)):
        color = records['chosen before Play'][when].cpu['pebble'][2].color
        must(near((color[3],), (push,)), f'ignored since before Play, {when}: the Hand pushes with {push}: {color}')
    still = record['stopped'].felt['wind'][1]
    must(still.count == 0 and near(still.force, (0, 0, 0)), f'the wind of a stopped effect is gone: {still}')

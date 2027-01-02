"""A Flow Map is a fluid that stands still, made once for each reader, also for one that comes back or whose read-back is lost (#455, docs/design/fluid-fields.md).

20 groups with a Flow Map each are started at once: they are not among the 16 fluids that an effect may step. Then a group that ends after 1.5 s and
starts again after 3 s is the only reader. Without its texture the effect does not start, and tells which one is missing. A picture of 5000 texels in
a row is read like a small one (#647). An engine that loads the large copies of a picture only when somebody shows it loads them for a Flow Map too (#535)."""
from liberatools.engine_tests import OK, Effect, Record, Scene, must

GROUPS = 20
NAME = '/Game/FX/T_FlowMapFixture.T_FlowMapFixture'
FLOW = {NAME: ((.75, .125, 0, 1), (.25, .125, 0, 1), (.75, .875, 0, 1), (.25, .875, 0, 1))}
WIDE = {NAME: (5000, ((.75, .125, 0, 1),) * 2500 + ((.25, .125, 0, 1),) * 2500 + ((.75, .875, 0, 1),) * 2500 + ((.25, .875, 0, 1),) * 2500)}


def effect(name: str, **arguments) -> Effect:
    return Effect(f'wf/flow-map-{name}.lfxp', fluids=True, **arguments)


SCENES = {'missing': Scene(effect('again', plays=False)).play(answer='play').read('refused'),
          'many': Scene(effect('many', textures=FLOW)).step(60, rendered=True).read('end'),
          'lost': Scene(effect('many', textures=FLOW, plays=False)).lose(GROUPS).play().step(60, rendered=True).read('end'),
          'wide': Scene(effect('many', textures=WIDE)).step(60, rendered=True).read('end'),
          'streamed': Scene(effect('many', textures=FLOW, streamed=True)).step(180, rendered=True).read('end'),
          'again': Scene(effect('again', textures=FLOW)).step(45, rendered=True).read('first').step(165, rendered=True).read('second')}


def check(records: dict[str, Record]) -> None:
    must(records['missing'].answers['play'] != OK and NAME in records['missing']['refused'].effects[0].error,
         f'the missing texture is named: {records["missing"]["refused"].effects[0].error}')
    for name in ('many', 'lost', 'wide', 'streamed'):
        maps = records[name]['end'].effects[0].fluids
        must(len(maps) == GROUPS, f'{name}: {len(maps)} Flow Maps for {GROUPS} groups')
        must(all(one.deliveries == 1 and one.speed > .8 for one in maps), f'{name}: each comes back once, with its flow: {maps}')
        must(len({one.texture for one in maps}) == 1, f'{name}: the picture is on the graphics card once')
    for when, count in (('first', 1), ('second', 2)):
        maps = records['again'][when].effects[0].fluids
        must(len(maps) == 1 and maps[0].deliveries == count, f'the {when} group reads the map: {maps}')

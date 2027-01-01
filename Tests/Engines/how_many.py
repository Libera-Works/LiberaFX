"""An effect has as many Spawnable Groups, and as many draws at once, as its author made (#647, docs/design/limits-and-costs.md).

Seen from above. 600 groups: On Start spawns the first and the last, a square of 1 m each. 4480 draws: 70 instances of a group with 64 CPU Particles,
all in one place; only Unreal had a limit there, and Godot with Direct3D 12 needs a larger project setting for so many (docs/site/engine-differences.md)."""
from liberatools.engine_tests import LIMITED, OK, Record, Scene, View, must

ABOVE = View(8)


def scene(name: str, only: str = '') -> Scene:
    return Scene(f'effect-node/many-{name}.lfxp', view=ABOVE, plays=False, also=LIMITED, only=only).play(answer='play').step(4, rendered=True).read('end', only_ids=True).picture('drawn')


SCENES = {'groups': scene('groups'), 'draws': scene('draws', 'unreal')}


def check(records: dict[str, Record]) -> None:
    for name, places in (('groups', (-2, 2)), ('draws', (-2,))):
        if not (record := records.get(name)):
            continue
        effect = record['end'].effects[0]
        must(record.answers['play'] == OK and not effect.error, f'{name}: it plays: {record.answers["play"]} {effect.error}')
        for x in places:
            must(record.pictures['drawn'].drawn((x, 0, 0), 1) > .9, f'{name}: the square at x = {x} is drawn: {record.pictures["drawn"].at((x, 0, 0))}')
        must(record.pictures['drawn'].name((0, 0, 3)) == 'black', f'{name}: nothing else is drawn')

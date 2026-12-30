"""The quality tier of the game decides a Quality Branch, and without one the default of the project, else High (#146, docs/design/quality-lod.md §4.3).

OnStart goes through a Quality Branch of High and up; its value is 1 for whenTrue. The second effect was compiled with Low as the default."""
from liberatools.engine_tests import LIMITED, Record, Scene, cell, must

NONE, LOW, ULTRA, CINEMATIC = -1, 0, 3, 4
WANTED = {('AuthoredQuality', NONE): 1, ('AuthoredQuality', LOW): 0, ('AuthoredQuality', ULTRA): 1, ('AuthoredQualityDefaultLow', NONE): 0, ('AuthoredQualityDefaultLow', CINEMATIC): 1}
SCENES = {f'{file} {tier}': Scene(f'quality/{file}.lfxp', plays=False, nodes={'branch': cell('quality/AuthoredQuality.json', 'quality')}, also=LIMITED).tier(tier).play().step().read('start')
          for file, tier in WANTED}


def check(records: dict[str, Record]) -> None:
    for (file, tier), wanted in WANTED.items():
        value = records[f'{file} {tier}']['start'].effects[0].nodes['branch'][0]
        must(value == wanted, f'{file} on tier {tier}: the branch has {value}, not {wanted}')

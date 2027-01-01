"""The default tier of the platform profile counts as long as the effect brings the profile, and not after the game has taken it away (#123, #647).

The value of the Quality Branch is 1 from High up. The game has chosen no tier. A profile that
cannot be read changes nothing."""
from liberatools.engine_tests import Record, Scene, cell, must

WITHOUT = {'unreal': 'the profile is a setting of the project, an effect cannot bring one'}
LOW = '[profile]\ndefaultTier = Low\n'
WANTED = {'with it': 0, 'taken away': 1, 'brought again': 0, 'one that cannot be read': 1}
SCENES = {'a profile': Scene('quality/AuthoredQuality.lfxp', plays=False, profile=LOW, nodes={'branch': cell('quality/AuthoredQuality.json', 'quality')})
          .play().step().read('with it').stop().profile('').play().step().read('taken away')
          .stop().profile(LOW).play().step().read('brought again').stop().profile('').play().step().stop().profile('[profile]\ndefaultTier = Nothing\n').play().step().read('one that cannot be read')}


def check(records: dict[str, Record]) -> None:
    found = {name: records['a profile'][name].effects[0].nodes['branch'][0] for name in WANTED}
    must(found == WANTED, f'the branch has {found}, not {WANTED}')

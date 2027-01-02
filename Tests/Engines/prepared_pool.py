"""An effect plays on an ordinary host when every prepared one is in use and the pool may not grow (#647, docs/site/engine-integration.md, Prepare playback).

The game prepares one. Unity has prepared 16 by itself before, as for every effect of a scene, so 18 play.

A game prepares as many kinds as it likes: only preparedPoolMemoryMiB is a limit. The game that prepares more reads so in the log, once, and the effect
plays all the same. The pools belong to the effect's asset: they are there after a play, and go when the game lets the asset go (#135)."""
from liberatools.engine_tests import OK, Effect, Record, Scene, must

# The limit per template is one that no other question has, so no other pool fits.
PROFILE = '[limits]\npreparedHostPool = 1\nmaxActivePerTemplate = 77\n'


def scene() -> Scene:
    made = Scene(*(Effect('wf/gust.lfxp', plays=False, profile=PROFILE) for _ in range(18))).prepare(1)
    for index in range(18):
        made.play(of=index, answer=f'{index:02}')
    return made.step(2).read('end')


KINDS, INSUFFICIENT_WORK = 70, 4


def many(profile: str = '') -> Scene:
    made = Scene(Effect('direct-sprite.lfxp', plays=False, profile=profile))
    for hosts in range(1, KINDS + 1):   # another number of hosts is another pool
        made.prepare(hosts, answer=f'prepare {hosts:02}')
    return made.count_pools('pools').play(answer='play').step(2).read('end')


ASKED = 240   # frames: Unity tells an asset nothing when it goes, so each frame asks one that holds something whether it is still there


def unloaded() -> Scene:
    made = Scene(Effect('direct-sprite.lfxp', plays=False), Effect('wf/gust.lfxp', plays=False))
    made.prepare(2, answer='prepare 0').prepare(2, of=1, answer='prepare 1').count_pools('before')
    made.play(answer='play').step(2).read('plays').stop().step(2).count_pools('after a play')
    return made.unload().step(ASKED).count_pools('without the first').unload(of=1).step(ASKED).count_pools('without both')


SCENES = {'a full pool': scene(), 'many pools': many(), 'no memory': many('[limits]\npreparedPoolMemoryMiB = 1\n'), 'unloaded': unloaded()}


def check(records: dict[str, Record]) -> None:
    record = records['a full pool']
    must(all(value == OK for value in record.answers.values()), f'Play answers {record.answers}')
    playing = [effect.playing for effect in record['end'].effects]
    must(all(playing), f'who plays: {playing}')
    record = records['many pools']
    pools = record.answers.pop('pools')
    must(all(value == OK for value in record.answers.values()) and pools >= KINDS, f'the answers are {record.answers}, {pools} pools')
    must(not record.told, f'nothing to tell: {record.told}')
    record = records['no memory']
    asked = [record.answers[f'prepare {hosts:02}'] for hosts in range(1, KINDS + 1)]
    must(asked[0] == OK and asked[-1] == INSUFFICIENT_WORK and set(asked) == {OK, INSUFFICIENT_WORK}, f'the answers are {asked}')
    must(len(record.told) == 1 and 'preparedPoolMemoryMiB' in record.told[0], f'the log names the limit once: {record.told}')
    must(record.answers['play'] == OK and record['end'].effects[0].playing, 'the effect plays')
    record = records['unloaded']
    must(record['plays'].effects[0].playing, 'the effect plays from its pool')
    must(record.answers['before'] >= 2 and record.answers['after a play'] == record.answers['before'], f'the pools stay after a play: {record.answers}')
    must(0 < record.answers['without the first'] < record.answers['before'], f'the pools of the other effect stay: {record.answers}')
    must(record.answers['without both'] == 0, f'the pools go with their effects: {record.answers}')

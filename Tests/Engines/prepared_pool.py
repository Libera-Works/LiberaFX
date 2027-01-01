"""An effect plays on an ordinary host when every prepared one is in use and the pool may not grow (#647, docs/site/engine-integration.md, Prepare playback).

The game prepares one. Unity has prepared 16 by itself before, as for every effect of a scene, so 18 play.

There is room for 64 pools, and the runners clear them after each scene. The game that prepares more reads in the log which limit it met, once, and the effect plays all the same."""
from liberatools.engine_tests import OK, Effect, Record, Scene, must

# The limit per template is one that no other question has, so no other pool fits.
PROFILE = '[limits]\npreparedHostPool = 1\nmaxActivePerTemplate = 77\n'


def scene() -> Scene:
    made = Scene(*(Effect('wf/gust.lfxp', plays=False, profile=PROFILE) for _ in range(18))).prepare(1)
    for index in range(18):
        made.play(of=index, answer=f'{index:02}')
    return made.step(2).read('end')


ROOM, INSUFFICIENT_WORK = 64, 4


def many() -> Scene:
    made = Scene(Effect('direct-sprite.lfxp', plays=False))
    for hosts in range(1, ROOM + 3):   # another number of hosts is another pool
        made.prepare(hosts, answer=f'prepare {hosts:02}')
    return made.play(answer='play').step(2).read('end')


SCENES = {'a full pool': scene(), 'many pools': many()}


def check(records: dict[str, Record]) -> None:
    record = records['a full pool']
    must(all(value == OK for value in record.answers.values()), f'Play answers {record.answers}')
    playing = [effect.playing for effect in record['end'].effects]
    must(all(playing), f'who plays: {playing}')
    record = records['many pools']
    wanted = {f'prepare {hosts:02}': OK if hosts <= ROOM else INSUFFICIENT_WORK for hosts in range(1, ROOM + 3)} | {'play': OK}
    must(record.answers == wanted, f'the answers are {record.answers}')
    must(len(record.told) == 1 and f'{ROOM} pools' in record.told[0], f'the log names the limit once: {record.told}')
    must(record['end'].effects[0].playing, 'the effect plays')

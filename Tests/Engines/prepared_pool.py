"""An effect plays on an ordinary host when every prepared one is in use and the pool may not grow (#647, docs/site/engine-integration.md, Prepare playback).

The game prepares one. Unity has prepared 16 by itself before, as for every effect of a scene, so 18 play."""
from liberatools.engine_tests import OK, Effect, Record, Scene, must

WITHOUT = {'unreal': 'the profile that stops the pool is a setting of the project'}
# The limit per template is one that no other question has, so no other pool fits.
PROFILE = '[limits]\npreparedHostPool = 1\nmaxActivePerTemplate = 77\n'


def scene() -> Scene:
    made = Scene(*(Effect('wf/gust.lfxp', plays=False, profile=PROFILE) for _ in range(18))).prepare(1)
    for index in range(18):
        made.play(of=index, answer=f'{index:02}')
    return made.step(2).read('end')


SCENES = {'a full pool': scene()}


def check(records: dict[str, Record]) -> None:
    record = records['a full pool']
    must(all(value == OK for value in record.answers.values()), f'Play answers {record.answers}')
    playing = [effect.playing for effect in record['end'].effects]
    must(all(playing), f'who plays: {playing}')

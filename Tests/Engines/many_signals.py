"""However many Signals come in one frame, each is told once and in order, and no effect loses time (#647, docs/design/game-api.md).

Three effects answer "a" with "told a" and "b" with "told b". The game hears the first one only. The first two get 1000 Signals between two frames, twice,
far more than Core keeps before it asks for a read (128); the third gets none and shows what the time must be."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, must

ORDER = ['abbaabab'[index * 5 % 8] for index in range(1000)]
STEP = 1 / 64
scene = Scene(*[Effect('effect-node/many-signals.lfxp', position=(2 * index, 0, 0)) for index in range(3)], also=LIMITED).step(4, seconds=STEP).read('before')
for when in ('once', 'twice'):
    for name in ORDER:
        scene.signal(name).signal(name, of=1)
    scene.step(1, seconds=STEP).read(when)
SCENES = {'three': scene.step(4, seconds=STEP).read('after')}


def check(records: dict[str, Record]) -> None:
    record = records['three']
    told = ['told ' + name for name in ORDER]
    for when, heard, frames in (('before', [], 0), ('once', told, 1), ('twice', told * 2, 2), ('after', told * 2, 6)):
        read = record[when]
        must(read.heard == heard, f'{when}: {len(read.heard)} Signals are told and not {len(heard)}, or not in order')
        for index, effect in enumerate(read.effects):
            passed = effect.time - record['before'].effects[index].time
            must(effect.playing and not effect.error and abs(passed - frames * STEP) < 1e-5,
                 f'{when}: effect {index} went on by {passed} s, not {frames * STEP} s {effect.error}')

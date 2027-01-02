"""All fluids of a picture share one limit of work, so that a slow graphics card still answers in time (#622, docs/design/fluid-budget.md).

One water of 64 x 64 x 64 cells is below the limit: it keeps the time of its effect, and nothing is said. Six of them that take long steps are far
above it: each waits at times and goes on again, none is left behind, and it is said once that the fluid is slower: for each
effect, in Unity for each asset (#192)."""
from liberatools.engine_tests import Effect, Record, Scene, must

WATER, MANY, FRAMES = 'samples/Fluid3DWater.lfxp', 6, 24
APART = None   # which of them waits in which picture follows from the order in which an engine steps its effects
SCENES = {'one': Scene(WATER, fluids=True).step(30, rendered=True).read('end'),
          'many': Scene(*(Effect(WATER, position=(3 * index, 0, 0), fluids=True) for index in range(MANY))).step(FRAMES, seconds=1 / 15, rendered=True).read('end')}


def check(records: dict[str, Record]) -> None:
    one, many = records['one'], records['many']
    alone = one['end'].effects[0]
    must(abs(alone.simulated[0] - alone.time) < 1e-3, f'a fluid below the limit keeps the time: {alone.simulated} of {alone.time} s')
    must(not one.told, f'and nothing is said: {one.told}')
    effects = many['end'].effects
    times = [effect.simulated[0] for effect in effects]
    must(all(effect.playing for effect in effects), 'every effect goes on')
    must(max(times) < .9 * effects[0].time, f'the limit takes effect: {times} of {effects[0].time} s')
    must(min(times) > .5 * max(times), f'no fluid is left behind: {times}')
    slower = [line for line in many.told if 'runs slower than the effect' in line]
    must(len(many.told) == len(slower) == (1 if many.column.startswith('unity') else MANY), f'it is said once: {many.told}')

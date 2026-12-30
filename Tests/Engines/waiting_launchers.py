"""Effects that wait for a Signal play on with nothing alive, and take a hit when it comes (#257, docs/site/emit-without-new-effects.md).

A hundred launchers wait for two and a half seconds. Then one gets a hit; the others wait on."""
from liberatools.engine_tests import Effect, Record, Scene, must

SCENES = {'hundred': Scene(*(Effect('batch/ElementHits.lfxp') for _ in range(100))).step(150).read('waiting').signal('HitFire', 1, 0, 0).step(3).read('hit')}


def check(records: dict[str, Record]) -> None:
    waiting, hit = (records['hundred'][when].effects for when in ('waiting', 'hit'))
    must(all(state.playing and state.particles == 0 for state in waiting), 'every launcher waits, with nothing alive')
    must(all(state.together == len(waiting) for state in waiting), f'all are stepped in one go: {waiting[0].together}')
    must(hit[0].particles > 0, f'the hit is there: {hit[0]}')
    must(all(state.playing and state.particles == 0 for state in hit[1:]), 'the others wait on')

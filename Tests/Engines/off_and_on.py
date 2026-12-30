"""A fluid, or GPU particles, that were off begin anew: nobody on the CPU gets what they were before (#391, #549, #574, #590).

On Low (tier 0) they are off, for one step only, while read-backs of the steps before are still on their way. fluid-stop-grid has a fluid of each kind
that a Field reads, fluid-stop-points one whose cells World Fields collect; the particles-stop effects are the same for GPU particles, which are born
once, so that nothing of them may ever be read again. While no time passes nothing is asked for. A fluid that is born between two frames simulates the
rest of its first one; Inside is right from the first step on, also on Low; and a fluid goes on while its owner has no size."""
import math

from liberatools.engine_tests import Effect, Record, Scene, State, cell, must

ROUNDS = 3
# effect -> what comes back, how many send it, and what a CPU particle reads without the GPU particles
SENT = {'fluid-stop-grid': ('fluids', 2, None), 'fluid-stop-points': ('points', 1, None), 'particles-stop-points': ('points', 1, 1), 'particles-stop-grid': ('gathers', 1, 0)}
SIZES = (12, 33, 63, 93)   # frames: without a size, with one, without, with


def effect(name: str, **arguments) -> Effect:
    return Effect(f'wf/{name}.lfxp', fluids=True, **arguments)


def reader(name: str, index: int = 0) -> str:
    return cell(f'wf/{name}.txt', 0, index)


SCENES = {}
for name, (_, _, without) in SENT.items():
    scene = SCENES[name] = Scene(effect(name, cpu={} if without is None else {'reader': reader(name)}))
    if without is None:
        scene.step(30, rendered=True).step(5, seconds=0, rendered=True).read('paused').step(10, seconds=0, rendered=True).read('after').step(30, rendered=True).read('goes on')
    for turn in range(ROUNDS):
        # The last step before it asks for a read-back that comes too late.
        scene.step(30, rendered=True).step().read(f'on {turn}').tier(0).step(rendered=True).read(f'off {turn}').tier(2).step().read(f'early {turn}')
        scene.step(rendered=True).read(f'next {turn}').step(3, rendered=True).read(f'later {turn}')
SCENES['late'] = Scene(effect('fluid-late')).step(20, rendered=True).read('end')
for tier in (2, 0):
    scene = SCENES[f'inside on {tier}'] = Scene(effect('fluid-placed', cpu={place: reader('fluid-placed', index) for index, place in enumerate(('flat', 'volume', 'origin'))}))
    scene.tier(tier).step(seconds=0)
    for step in range(5):
        scene.step(rendered=True).read(str(step))
scene = SCENES['size'] = Scene(effect('fluid-growing', cpu={'reader': reader('fluid-growing')}))
for frame in range(1, SIZES[-1] + 1):
    scene.place((0, 0, 0), scale=(min(max(-4 * math.cos(math.tau * frame / 60), 0), 1),) * 3).step(rendered=True)
    if frame in SIZES:
        scene.read(str(frame))
SETS = (1, 10)   # steps on Low
for frames in SETS:
    scene = SCENES[f'sets {frames}'] = Scene(effect('particles-stop-sets', cpu={'reader': reader('particles-stop-sets')}, gpu={'watch': 1}))
    scene.step(30, rendered=True).read('on').step().tier(0)
    for step in range(frames + 20):
        if step == frames:
            scene.tier(2)
        scene.step(rendered=True).read(str(step))


def sent(name: str, state: State) -> list[int]:
    return [fluid.deliveries for fluid in state.fluids] if SENT[name][0] == 'fluids' else getattr(state, SENT[name][0])


def seen(particles: dict) -> tuple:
    must(particles, 'a reader lives')
    return particles[min(particles)].color   # some effects have a second one, outside of everything


def check(records: dict[str, Record]) -> None:
    for name, (_, count, without) in SENT.items():
        record = records[name]
        number = lambda when: sent(name, record[when].effects[0])
        if without is None:
            must(len(number('paused')) == count and min(number('paused')) > 0, f'{name}: {count} are read back: {number("paused")}')
            must(number('after') == number('paused'), f'{name}: nothing is asked for while no time passes: {number("paused")}, then {number("after")}')
            must(all(a > b for a, b in zip(number('goes on'), number('after'))), f'{name}: it goes on after the pause: {number("after")}, then {number("goes on")}')
        for turn in range(ROUNDS):
            on, off, early = (number(f'{when} {turn}') for when in ('on', 'off', 'early'))
            must(len(on) == count and min(on) > 0, f'{name}, round {turn}: {count} are read back: {on}')
            what = f'{name}, round {turn}: nothing of what it was before comes back: {on}, off {off}, then {early}, {number(f"next {turn}")}'
            if record.engine == 'unreal':   # it takes what has arrived before it stops the fluid, and what a step makes two steps later at the earliest
                must(all(0 <= b - a <= 1 for a, b in zip(on, off)) and early == number(f'next {turn}') == off, what)
            else:
                must(on == off == early, what)
            if without is None:
                if turn:
                    must(all(a > b for a, b in zip(on, number(f'early {turn - 1}'))), f'{name}, round {turn}: it is read back again: {on}')
                continue
            read = {when: seen(record[f'{when} {turn}'].cpu['reader'])[3] for when in ('on', 'early', 'later')}
            must(read['on'] > without + .01 if turn == 0 else read['on'] == without, f'{name}, round {turn}: the CPU reads {read["on"]} while it is on')
            must(read['early'] == read['later'] == without, f'{name}, round {turn}: the CPU reads none of them afterwards: {read}')
    times = records['late']['end'].effects[0].simulated
    must(len(times) == 2 and all(abs(time - (20 / 60 - .108)) < 1e-3 for time in times), f'two fluids simulate from their birth on: {times}')
    for tier in (2, 0):
        for step in range(5):
            inside = [seen(records[f'inside on {tier}'][str(step)].cpu[place])[3] for place in ('flat', 'volume', 'origin')]
            must(inside == [1, 1, 0], f'tier {tier}, step {step}: inside the flat fluid, the volume and at the origin: {inside}')
    for frame in SIZES:
        read = records['size'][str(frame)]
        inside, times = seen(read.cpu['reader'])[3], read.effects[0].simulated
        must(inside == (1 if frame in (33, 93) else 0), f'frame {frame}: a Field finds the fluid only while it has a size: {inside}')
        must(len(times) == 1 and abs(times[0] - frame / 60) < 1e-3, f'frame {frame}: the fluid is simulated on: {times}')
    for frames in SETS:
        record = records[f'sets {frames}']
        counts = lambda when: (seen(record[when].cpu['reader'])[:3], seen(record[when].gpu['watch'])[:3])
        must(counts('on') == ((16, 16, 16), (16, 16, 16)), f'all points, lines and events are read while they are on: {counts("on")}')
        must(counts('0')[1] == (0, 0, 0), f'{frames} steps off: the GPU counts none at once: {counts("0")[1]}')
        for step in range(1, frames + 20):
            must(counts(str(step)) == ((0, 0, 0), (0, 0, 0)), f'{frames} steps off: step {step} still reads {counts(str(step))}')

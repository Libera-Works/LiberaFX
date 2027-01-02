"""Effects in an effect, groups that begin and end, a Warmup, and births that follow Point Sets of the Effect Graph (#180, #369, #419, #534).

Two Effect nodes play one effect: both end by themselves, then the effect does. Groups tell the game when they begin and end, in the steps that
Core's own test says. With a Warmup of 210 steps an effect has the particles that it has without one 210 steps later, and particles on the GPU give the
same picture (#562). One of 1,200 steps goes on over several frames: nothing is seen until it is warm, and then it is the same picture (#630). Births follow places that the graph reads from Point Sets, step by step."""
from liberatools.engine_tests import Record, Scene, View, cell, must

WARMUP, AFTER, STEPS = 210, 75, 39
LONG, PARTS = 1200, 5   # the steps of warmup-gpu-long.lfxp, and the advances that Core takes for them (GpuFrameTests.cpp)
SENT = {6: 'ask', 20: 'ring', 60: 'again'}
HEARD = {6: 'answered', 12: 'innerGone', 16: 'played', 20: 'rang', 30: 'heldEnded', 36: 'outerGone', 41: 'afterGone', 65: 'lateGone'}   # scope-life.txt


def counted(name: str, steps: int, first: int = 1) -> Scene:
    scene = Scene(f'effect-node/{name}.lfxp')
    if first > 1:
        scene.step(first - 1)
    scene.read(f'{first - 1}')   # what Play has made
    for step in range(first, steps + 1):
        scene.step().read(f'{step}')
    return scene


def life() -> Scene:
    scene = Scene('effect-node/scope-life.lfxp')
    for step in range(1, 91):
        if step in SENT:
            scene.signal(SENT[step])
        scene.step().read(f'{step}')
    return scene


places = counted('host-point-sets', STEPS)
for step in range(1, STEPS + 1):
    places.fact(f'{step}', cell('effect-node/host-point-sets.txt', 0, step))
SCENES = {'two': Scene('effect-node/effect-node.lfxp').step(6).read('early').until_finished('end', 600).read('over'), 'life': life(),
          'without': counted('warmup-none', WARMUP + AFTER, WARMUP + 1), 'warmup': counted('warmup', AFTER), 'places': places,
          'gpu, without': Scene('effect-node/warmup-gpu-none.lfxp', view=View(10)).step(WARMUP + 5, rendered=True).picture('early').step(40, rendered=True).picture('late'),
          'gpu, warmup': Scene('effect-node/warmup-gpu.lfxp', view=View(10)).step(5, rendered=True).picture('early').step(40, rendered=True).picture('late'),
          'gpu, long without': Scene('effect-node/warmup-gpu-none.lfxp', view=View(10)).step(LONG + 30).step(10, rendered=True).picture('late'),
          'gpu, long': Scene('effect-node/warmup-gpu-long.lfxp', view=View(10)).picture('cold').step(PARTS - 1 + 30).step(10, rendered=True).picture('late')}


def particles(record: Record) -> dict[int, int]:
    return {int(step): read.effects[0].particles for step, read in record.reads.items()}


def check(records: dict[str, Record]) -> None:
    if 'gpu, warmup' in records:
        for when in ('early', 'late'):
            plain, ahead = (records[scene].pictures[when].bright() for scene in ('gpu, without', 'gpu, warmup'))
            must(sum(value > .1 for value in plain) > 100, f'{when}: the particles on the GPU are drawn')
            other = sum(abs(one - two) > .05 for one, two in zip(plain, ahead))
            must(other <= 20, f'{when}: on the GPU {other} pixels are not as without a Warmup')
        cold = records['gpu, long'].pictures['cold'].bright()
        must(max(cold) - min(cold) < .05, 'a long Warmup shows nothing before it is warm')
        plain, ahead = (records[scene].pictures['late'].bright() for scene in ('gpu, long without', 'gpu, long'))
        must(sum(value > .1 for value in plain) > 100, 'after a long Warmup the particles on the GPU are drawn')
        other = sum(abs(one - two) > .05 for one, two in zip(plain, ahead))
        must(other <= 20, f'after a Warmup in {PARTS} frames {other} pixels are not as without one')
    if 'two' not in records: # Unity asks its second pipeline only for pictures
        return
    early, over = records['two']['early'], records['two']['over']
    must(early.playing and early.effects[0].particles > 0, f'the effects of both nodes play: {early.effects[0]}')
    must(0 < records['two'].frames['end'] < 600 and not over.playing, f'both end, then the effect does: after {records["two"].frames["end"]} steps')
    for step, read in records['life'].reads.items():
        wanted = sorted(name for when, name in HEARD.items() if when <= int(step))
        must(sorted(read.heard) == wanted, f'after step {step} the game has heard {read.heard}, not {wanted}')
    must(records['life']['90'].playing, 'with End automatically when idle off the effect waits')
    without, warmed = particles(records['without']), particles(records['warmup'])
    must(max(without.values()) > 0, 'there are particles')
    must(all(warmed[step] == without[WARMUP + step] for step in warmed), f'with a Warmup {warmed}, without it {without}')
    for step, count in particles(records['places']).items():
        if step == 0:
            continue
        must(count == int(records['places'].facts[f'{step}']), f'step {step}: {count} births, not {records["places"].facts[f"{step}"]}')

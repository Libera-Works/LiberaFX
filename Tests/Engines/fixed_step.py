"""A fixed step gives the same particles at every frame rate, on the CPU and on the GPU (#147, #250, docs/design/time-determinism.md).

60 steps a second, 30 births a second, a burst in step 31 and one in step 34 (the two steps of one frame at 30 fps). Render Interpolation
changes what is drawn, not what is simulated. In a pause the bursts wait, and are born together when time goes on."""
from liberatools.engine_tests import Record, Scene, must

ALIVE = 38   # 30 a second for 1 s, bursts of 5 and 3


def second(fps: int, interpolate: bool = False) -> Scene:
    """1 s, then a quarter of a step: the frames do not add up to 1 s exactly, and with it every rate runs the same 60 steps."""
    scene = Scene('fixed-step/fixed-step.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0}, interpolate=interpolate)
    scene.step(fps, seconds=1 / fps).step(seconds=1 / 240)
    return scene.read('drawn').interpolate(False).read('end') if interpolate else scene.read('end')


SCENES = {'30': second(30), '60': second(60), '144': second(144), 'between': second(144, True),
          'off before it plays': Scene('fixed-step/fixed-step.lfxp', manual_root=True, plays=False).interpolate(False).play().step(144, seconds=1 / 144).read('end'),
          'pause': Scene('fixed-step/pause-burst.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0})
          .step(seconds=0).read('0').step().read('1').signal('Go').step(seconds=0).read('2').step(seconds=0).read('3')
          .signal('Go').step(seconds=0).read('4').step().read('5').step().read('6')}
APART = 1e-4


def check(records: dict[str, Record]) -> None:
    want = records['60']['end']
    must(len(want.same_living('cpu', 'gpu', '60 fps: ')) == ALIVE, f'60 fps: {len(want.cpu["cpu"])} particles, not {ALIVE}')
    for name in ('30', '144', 'between'):
        read = records[name]['end']
        for side in ('cpu', 'gpu'):
            must(getattr(read, side) == getattr(want, side), f'{name}: the particles of the {side} are not those of 60 fps, bit for bit')
    must(records['144']['end'].effects[0].blend == 1, f'without interpolation the last step is drawn: {records["144"]["end"].effects[0].blend}')
    must(records['off before it plays']['end'].effects[0].blend == 1, 'interpolation that the game switches off before the effect plays is not off')
    blend = records['between']['drawn'].effects[0].blend
    must(0 < blend < 1, f'with interpolation a frame lies between two steps: {blend}')
    counts = [(len(records['pause'][str(frame)].cpu['cpu']), len(records['pause'][str(frame)].gpu['gpu'])) for frame in range(7)]
    must(counts == [(2, 2)] * 5 + [(8, 8)] * 2, f'the CPU and GPU particles of start, step, burst, pause, burst, step, step: {counts}')

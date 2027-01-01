"""The effects that a user starts from play as they are, with nothing bound to them (#163, #211, #422).

Each has particles on the CPU in its first second, and a looping one still plays after it. The Trail also starts without a camera: its particles and
its time go on, and the ribbon, which faces the camera, is there only while there is one."""
from liberatools.engine_tests import Effect, Record, Scene, must

LOOPING = ('ReferenceFire', 'ReferenceSmoke', 'ReferenceSparks', 'ReferenceMagicCircle', 'ReferenceTrail', 'ReferenceAura', 'ReferenceBeam', 'ReferenceToonFlame',
           'ReferenceMagicFire', 'SimpleFlame', 'CandleFlame', 'FlameInWind', 'GpuRibbonSleeve', 'WeatherSnow', 'SnowCrystals')
ONCE = ('ReferenceExplosion', 'ReferenceMuzzleFlash', 'ReferenceLandingDust', 'ReferenceSplash', 'SparkPortal')


def watched(name: str) -> Scene:
    scene = Scene(f'samples/{name}.lfxp')
    for frame in range(20):   # the flash of a muzzle is over within the second
        scene.step(3).read(f'{frame}')
    return scene


trail = Scene(Effect('samples/ReferenceTrail.lfxp', plays=False)).camera(False).play()
for phase, on in (('before', False), ('with a camera', True), ('after', False)):
    trail.camera(on).step(30).read(phase)
SCENES = {**{name: watched(name) for name in (*LOOPING, *ONCE)}, 'no camera': trail}


def check(records: dict[str, Record]) -> None:
    for name in (*LOOPING, *ONCE):
        reads = records[name].reads.values()
        must(max(read.effects[0].particles for read in reads) > 0, f'{name} has particles in its first second')
        must(name in ONCE or list(reads)[-1].playing, f'{name} loops, and still plays after a second')
    phases = {when: read.effects[0] for when, read in records['no camera'].reads.items()}
    must(all(state.playing and state.particles > 0 for state in phases.values()), f'the Trail plays without a camera: {phases}')
    must(phases['with a camera'].drawn > max(phases['before'].drawn, phases['after'].drawn), f'its ribbon is drawn only with a camera: {phases}')

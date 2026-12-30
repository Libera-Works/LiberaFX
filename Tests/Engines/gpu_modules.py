"""The standard modules do the same in a kernel as on the CPU, and an effect variable reaches both (#175, #359).

GpuStandardModules has the same module stack (Initialize Particle, Point Attraction Force, Limit Velocity, Velocity / Color / Size over
Life) in a row of the CPU and in one of the GPU, 2 m in front of it. The variable is the blue of both rows and the red of a particle of the
Effect Graph; it starts at 0.75 and is set to 0.25 after half a second."""
from liberatools.engine_tests import Record, Scene, distance, must

OFFSET = 2
SCENES = {'rows': Scene('gpu-modules/gpu-modules.lfxp', manual_root=True, cpu=('cpu', 'effect'), gpu={'gpu': 0}).step(20).read('before').step(40).read('after')}


def check(records: dict[str, Record]) -> None:
    for when, value in (('before', .75), ('after', .25)):
        read = records['rows'][when]
        cpu, gpu, effect = (list(particles.values()) for particles in (read.cpu['cpu'], read.gpu['gpu'], read.cpu['effect']))
        must((len(cpu), len(gpu), len(effect)) == (16, 16, 1), f'{when}: 16, 16 and 1 particles, not {len(cpu)}, {len(gpu)} and {len(effect)}')
        seen = [effect[0].color[0]] + [one.color[2] for one in cpu + gpu]
        must(all(abs(one - value) < 1e-4 for one in seen), f'{when}: the variable is {value}: {seen}')
    for one in gpu:
        place = (one.position[0], one.position[1], one.position[2] - OFFSET)
        twin = min(cpu, key=lambda other: distance(place, other.position))   # the particles start 0.5 m apart
        must(distance(place, twin.position) < 2e-3, f'GPU particle {one.id} is at {place}, the nearest of the CPU at {twin.position}')
        must(max(abs(a - b) for a, b in zip(one.color, twin.color)) < 2e-3, f'GPU particle {one.id}: Color {one.color}, CPU {twin.color}')
        must(max(abs(a - b) for a, b in zip(one.size, twin.size)) < 1e-3, f'GPU particle {one.id}: Size {one.size}, CPU {twin.size}')

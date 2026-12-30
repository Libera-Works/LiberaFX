"""A topology of CPU particles that is made on the graphics card joins what the CPU joins (#88, docs/design/topology-backend.md).

Each effect plays twice at once, and the vertices of its ribbons are compared every fourth step."""
from liberatools.engine_tests import Effect, Record, Scene, must

NAMES = ('trail', 'chain', 'spatial', 'shortest-path', 'propagation', 'sequential', 'merged', 'chain-placed')
WHITE = {'/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture': ((1, 1, 1, 1),) * 4}
EVERY, READS = 4, 15
SCENES = {name: Scene(*(Effect(f'topo/{name}.lfxp', textures=WHITE, compute=compute) for compute in (False, True))) for name in NAMES}
for scene in SCENES.values():
    for read in range(READS):
        scene.step(EVERY, rendered=True).read(str(read))


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        most = 0
        for read in range(READS):
            cpu, gpu = record[str(read)].effects
            where = f'{name}, step {(read + 1) * EVERY}'
            must(cpu.joined[0] == 0 and gpu.joined[1] == 0, f'{where}: each where it was asked for, on the graphics card and on the CPU: {cpu.joined}, {gpu.joined}')
            must(len(cpu.ribbons) == len(gpu.ribbons), f'{where}: {len(cpu.ribbons)} numbers of the CPU, {len(gpu.ribbons)} of the graphics card')
            for index, (a, b) in enumerate(zip(cpu.ribbons, gpu.ribbons)):
                must(abs(a - b) <= 1e-3 * max(1, abs(a)), f'{where}: number {index} is {b} on the graphics card, {a} on the CPU')
            most = max(most, len(cpu.ribbons))
        must(most > 0, f'{name} draws a ribbon')
        must(gpu.joined[0] > 0, f'{name}: the graphics card made the topology')

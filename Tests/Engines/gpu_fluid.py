"""GPU particles read a fluid by a copy on the graphics card, and nothing comes back to the CPU for them (#455, docs/design/fluid-fields.md).

Near belongs to the effect of the fluid, Far to an effect that is placed in it. Both stand 3 m away along the flow and are moved by the velocity that they
read; on the CPU a particle in the origin sees how far away they are. Leaf reads the same place on the CPU. By wire, Near reads a fire through a
wire, with its density and its temperature. Pushed, a Fluid 3D moves a fluid that has no flow of its own. A Flow Map lies in the effect and stands still."""
import math

from liberatools.engine_tests import Record, Scene, cell, must

FILE = 'wf/gpu-fluid.txt'
KINDS = ('gpu-only', 'with-cpu', 'by-wire', 'pushed', 'flow-map')   # in the order of the file
FLOW = {'/Game/FX/T_FlowMapFixture.T_FlowMapFixture': ((.75, .125, 0, 1), (.25, .125, 0, 1), (.75, .875, 0, 1), (.25, .875, 0, 1))}
FIRST_TEXEL = math.hypot(3.5, 2.25)   # (3, 3) + (.5, -.75)
APART = None   # each engine writes the numbers of a fluid in its own precision


def scene(kind: str, turn: float) -> Scene:
    row = KINDS.index(kind)
    cpu = {'near': cell(FILE, row, 2), 'far': cell(FILE, row, 3), **({'leaf': cell(FILE, row, 6)} if kind == 'with-cpu' else {})}
    return Scene(f'wf/gpu-fluid-{kind}.lfxp', cpu=cpu, fluids=True, turn=turn, about=(1, 2, 3), textures=FLOW if kind == 'flow-map' else None).step(150, rendered=True).read('end')


SCENES = {**{kind: scene(kind, 0) for kind in KINDS}, **{f'{kind}-turned': scene(kind, 63) for kind in KINDS if kind != 'flow-map'}}


def check(records: dict[str, Record]) -> None:
    seen = {}
    for name, record in records.items():
        read, kind = record['end'], name.removesuffix('-turned')
        fluids = read.effects[0].fluids
        must(len(fluids) == (2 if kind in ('pushed', 'flow-map') else 1) and all(one.grids > 0 for one in fluids), f'{name}: every fluid makes its grid on the GPU: {fluids}')
        came = sum(one.deliveries for one in fluids)
        must(came > 0 if kind == 'with-cpu' else came == 0, f'{name}: {came} grids came back to the CPU')
        for role in ('near', 'far'):
            particles = list(read.cpu[role].values())
            must(particles and particles[0].color[3] == 1, f'{name}: the particles of {role} are seen: {particles}')
            seen[name, role] = particles[0].color[2]
    for kind in KINDS:
        near = seen[kind, 'near']
        if kind == 'flow-map':
            must(all(abs(seen[kind, role] - FIRST_TEXEL) < .02 for role in ('near', 'far')), f'the first texel of the Flow Map moves them: {seen}')
            continue
        must(abs(near - 3) > .05, f'{kind}: a flow moves them: {near}')
        for other in ((kind, 'far'), (f'{kind}-turned', 'near'), (f'{kind}-turned', 'far')):
            must(abs(seen[other] - near) < .02, f'{other} sees the same flow: {seen[other]}, not {near}')
    leaf = next(iter(records['with-cpu']['end'].cpu['leaf'].values())).color
    must(abs(math.hypot(leaf[0], 3 + leaf[1], leaf[2]) - seen['with-cpu', 'near']) < .02, f'the CPU reads the same flow: {leaf}, {seen["with-cpu", "near"]}')

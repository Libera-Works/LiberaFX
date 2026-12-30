"""A Fluid 2D and a Fluid 3D are read by the Fields of their own effect, by their tags (docs/design/field-kinds.md).

Each makes its coarse grid on the GPU, and it comes back to the CPU a few frames later with the flow in it."""
from liberatools.engine_tests import Record, Scene, must

SCENES = {'both': Scene('wf/fluid-fields.lfxp', fluids=True).step(40, seconds=1 / 30, rendered=True).read('end')}


def check(records: dict[str, Record]) -> None:
    fluids = records['both']['end'].effects[0].fluids
    must(sorted(one.kind for one in fluids) == ['Fluid 2D', 'Fluid 3D'], f'both fluids are sources: {fluids}')
    must(all(one.deliveries > 0 and one.speed > 1e-3 for one in fluids), f'each comes back with its flow: {fluids}')

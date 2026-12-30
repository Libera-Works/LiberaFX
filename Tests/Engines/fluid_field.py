"""A Fluid 2D and a Fluid 3D are read by the Fields of their own effect, by their tags (docs/design/field-kinds.md).

Each makes its coarse grid on the GPU, and it comes back to the CPU a few frames later with the flow in it. A GPU particle reads a Fluid 2D itself, in the
same frame: generated-fields takes its speed over from it, generated-mask lives where it is dense, and local-field-nested reads the fluids of the groups around it."""
from liberatools.engine_tests import Effect, Record, Scene, must

SCENES = {'both': Scene('wf/fluid-fields.lfxp', fluids=True).step(40, seconds=1 / 30, rendered=True).read('end')}
READERS = ('generated-fields', 'generated-mask', 'local-field-nested')
SCENES |= {name: Scene(Effect(f'f2d/{name}.lfxp', gpu={'node': 1})).step(30, rendered=True).read('end') for name in READERS}


def check(records: dict[str, Record]) -> None:
    fluids = records['both']['end'].effects[0].fluids
    must(sorted(one.kind for one in fluids) == ['Fluid 2D', 'Fluid 3D'], f'both fluids are sources: {fluids}')
    must(all(one.deliveries > 0 and one.speed > 1e-3 for one in fluids), f'each comes back with its flow: {fluids}')

    one, masked, nested = (list(records[name]['end'].gpu['node'].values()) for name in READERS)
    must(len(one) == 1 and one[0].color[:2] == (1, 0), f'the particle in the fluid is inside, and a place 1000 m beside it is not: {one}')
    must(one[0].velocity[1] > 1 and abs(one[0].velocity[0]) < .5, f'it rises with the smoke, in metres: {one[0].velocity}')
    must(len(masked) == 1, f'it lives where the smoke is dense: {masked}')
    must(len(nested) == 1, f'it runs with the fluids of both groups around it: {nested}')

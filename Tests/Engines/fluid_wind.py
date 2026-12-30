"""A Field that pushes blows the air of a Fluid 2D and what it carries (#191, docs/design/fluid-fields.md).

The sample StillSmoke rises straight up; FluidWind is the same with a breeze along x. Read after two seconds."""
from liberatools.engine_tests import Record, Scene, Water, must

SCENES = {sample: Scene(f'samples/{sample}.lfxp').step(120, rendered=True).water('end', 'Fluid 2D') for sample in ('StillSmoke', 'FluidWind')}


def smoke(water: Water) -> tuple[float, float, float]:
    """How much there is, where its middle is along x (0 is that of the fluid, which is 1 wide), and the mean speed of the air along x."""
    parts = [max(part, 0) for part, _, _ in water.cells]   # w of the dye, which is the smoke here
    middle = sum(part * ((index % water.width + .5) / water.width - .5) for index, part in enumerate(parts)) / max(sum(parts), 1e-9)
    return sum(parts), middle, sum(speed for _, speed, _ in water.cells) / len(parts)


def check(records: dict[str, Record]) -> None:
    (still, middle, calm), (windy, carried, wind) = (smoke(records[sample].water['end']) for sample in SCENES)
    must(still > 1e-3 and windy > 1e-3, f'there is smoke: {still}, {windy}')
    must(abs(middle) < .02 and abs(calm) < .02, f'still smoke rises straight up: middle {middle:.4f}, air {calm:.4f}')
    must(wind > calm + .05, f'the breeze pushes the air: {wind:.4f}, {calm:.4f}')
    must(carried > middle + .03, f'the wind carries the smoke: {carried:.4f}, {middle:.4f}')

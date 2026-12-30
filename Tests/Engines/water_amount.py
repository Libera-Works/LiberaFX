"""Water in a closed tank that rocks keeps its amount and its clear surface (#484, #498, docs/design/fluid-water.md).

The samples RockingWater (side view) and RockingTank (3D), read every second for six seconds."""
from liberatools.engine_tests import Record, Scene, Water, must

SAMPLES = {'RockingWater': 'Fluid 2D', 'RockingTank': 'Fluid 3D'}
SECONDS = 6
SCENES = {}
for sample, kind in SAMPLES.items():
    SCENES[sample] = Scene(f'samples/{sample}.lfxp').step(1, seconds=0, rendered=True).water('0', kind)
    for second in range(1, SECONDS + 1):
        SCENES[sample].step(60, rendered=True).water(str(second), kind)


def amount(water: Water) -> float:
    return sum(part for part, _, _ in water.cells)


def check(records: dict[str, Record]) -> None:
    for sample, record in records.items():
        before = amount(record.water['0'])
        must(before > 100, f'{sample} has water: {before} cells')
        fastest = 0
        for second in range(1, SECONDS + 1):
            water = record.water[str(second)]
            now = amount(water)
            must(abs(now - before) < 1e-4 * before, f'{sample} keeps its water: {now:.4f} of {before:.4f} cells after {second} s')
            parts = [part for part, _, _ in water.cells]
            edge = sum(.05 < part < .95 for part in parts) / (water.width * water.depth)
            must(edge < 4 and max(parts) > .95, f'{sample} keeps a clear surface after {second} s: {edge:.2f} mixed cells in a column, the fullest {max(parts):.3f}')
            fastest = max(fastest, max(x * x + y * y for _, x, y in water.cells) ** .5)
        must(fastest > .3, f'{sample} rocks: {fastest:.2f} m/s')

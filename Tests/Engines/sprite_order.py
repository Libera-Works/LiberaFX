"""Sprites are drawn from the far one to the near one when their particles are sorted, on the CPU and on the GPU, and are as large as their Size (#226, #240).

Eight pairs, 1.5 m large: a blue sprite that is born first stands 2 m before a red one. Without sorting the red one, born later, covers it."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

PAIRS = {'CPU None': -7, 'CPU Exact': -5, 'CPU Cells': -3, 'CPU Buckets': -1, 'GPU None': 1, 'GPU Exact': 3, 'GPU Cells': 5, 'GPU Buckets': 7}
HEIGHT = 20
SCENES = {'row': Scene('visual-check/visual-check.lfxp', view=View(17, (0, HEIGHT, 12), (0, HEIGHT, 0), (0, 1, 0), size=680), also=LIMITED).step(30, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    record = records['row']
    picture = record.pictures['end']
    for name, x in PAIRS.items():
        red, green, blue = color = picture.at((x, HEIGHT, 0))
        if name.startswith('GPU') and not record.gpu_parts:
            must(max(color) < .02, f'{name}: this renderer leaves it out, but shows {color}')
            continue
        must(blue < red if name.endswith('None') else blue > red, f'{name}: the {"red" if name.endswith("None") else "blue"} sprite is in front, but the pair shows {color}')
        left, row = picture.where((x + 1, HEIGHT, 0))   # seen from the front, +x is on the left
        width = sum(max(picture.pixel(int(left) + pixel, int(row))) > .1 for pixel in range(int(2 * picture.size / picture.view.metres)))
        must(abs(width * picture.view.metres / picture.size - 1.5) < .08, f'{name}: a Size of 1.5 is {width * picture.view.metres / picture.size:.2f} m wide')

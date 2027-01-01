"""A ribbon whose UV mode is Tile shows a fluid's picture again in every repeat, whatever the picture says of its own edges (#647, docs/site/ribbon-renderer.md).

An Engine Texture in its material is white at the ends and red in the middle: between two repeats all is white, without a line of the picture's mean."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SCENES = {name: Scene(f'f2d/{name}.lfxp', view=View(120, (0, 0, -200), (0, 0, 0), (0, 1, 0), size=200)).step(90, rendered=True).picture('end')
          for name in ('generated-ribbon', 'generated-ribbon-tile')}
PICTURE = 256, [(1, 1, 1, 1) if x < 64 or x >= 192 else (1, 0, 0, 1) for _ in range(256) for x in range(256)]
SCENES |= {side: Scene(f'material-parameters/tilepicture-{side}-chain.lfxp', textures={'/Game/LiberaTests/T_Repeat.T_Repeat': PICTURE}, mips=True,
                       view=View(3, (0, 2, -10), (0, 2, 0), (0, 1, 0), size=480), also=LIMITED if side == 'cpu' else ()).step(300, rendered=True).picture('end')
           for side in ('cpu', 'gpu')}


def check(records: dict[str, Record]) -> None:
    if 'generated-ribbon' in records:
        once, twice = (record.pictures['end'] for record in (records['generated-ribbon'], records['generated-ribbon-tile']))
        half = twice.size // 2
        lit = [sum(max(twice.pixel(x, y)) > .051 for y in range(twice.size) for x in side) for side in (range(half), range(half, twice.size))]
        all_of_it = sum(value > .051 for value in once.bright())
        must(all_of_it > 1000, f'the ribbon with the picture once is drawn: {all_of_it} pixels')
        must(all(abs(part - all_of_it / 2) < .1 * all_of_it for part in lit), f'each repeat is the picture in half its width, {all_of_it / 2:.0f} pixels: {lit}')
    for side in {'cpu', 'gpu'} & set(records):
        picture = records[side].pictures['end']
        column = [picture.pixel(picture.size // 2, y) for y in range(picture.size)]
        runs, run = [], []  # the green of each stretch that is not white
        for red, green, _ in column:
            if green > .8 or red < .3:
                runs += [run] if run else []
                run = []
            else:
                run.append(green)
        reds = [run for run in runs if min(run) < .2]
        must(len(reds) >= 6, f'{side}: a red part in every repeat: {len(reds)}')
        must(len(reds) == len(runs), f'{side}: nothing but white between two repeats: {[[round(green, 2) for green in run] for run in runs if run not in reds]}')

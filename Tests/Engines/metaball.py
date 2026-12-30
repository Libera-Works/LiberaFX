"""Metaballs of the CPU, of the GPU and of a Direct Draw are one closed surface whose top is in the light of the sun, and Stop takes it away (docs/design/metaball-renderer.md).

The samples CpuMetaball, GpuMetaball and DirectMetaball, and one surface that two renderers share. A surface that is wound the wrong way
shows its inside, which is dark on top. Unreal's built-in surface has no light (docs/site/engine-differences.md)."""
from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

SCENES = {name: Scene(f'metaball/{name}-metaball.lfxp', view=View(3, (0, .1, -10), (0, .1, 0), (0, 1, 0), size=240), also=() if name == 'gpu' else LIMITED)
          .step(75, rendered=True).picture('playing').stop().step(6, rendered=True).picture('stopped') for name in ('cpu', 'gpu', 'direct', 'shared')}


def surface(picture: Picture) -> tuple[int, float, float]:
    """Its pixels, and how bright the highest and the lowest pixel of each column are on average."""
    count, ends = 0, []
    for x in range(picture.size):
        column = [bright for y in range(picture.size) if (bright := max(picture.pixel(x, y))) > .04]
        count += len(column)
        if len(column) > 8:
            ends.append((sum(column[1:4]) / 3, sum(column[-4:-1]) / 3))
    return count, *(sum(end[side] for end in ends) / max(len(ends), 1) for side in (0, 1))


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        count, top, bottom = surface(record.pictures['playing'])
        must(count > 200, f'{name}: the surface is drawn: {count} pixels')
        must(record.engine == 'unreal' or name == 'gpu' or top > 1.3 * bottom,
             f'{name}: the sun shines on the top of the surface, which is {top:.2f} bright and its bottom {bottom:.2f}')
        rest = surface(record.pictures['stopped'])[0]
        must(rest == 0, f'{name}: after Stop {rest} pixels are still there')

"""A ribbon of the CPU goes from one point to the next in their colours, here from red to green, and Stop takes it away (docs/site/ribbon-renderer.md)."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SCENES = {'ribbon': Scene('spawnable/spawnable.ribbon.lfxp', meshes={'/Engine/BasicShapes/Cube.Cube': 'cube'},
                          view=View(3, (1, 0, -10), (1, 0, 0), (0, 1, 0)), also=LIMITED).step(6, rendered=True).picture('end').stop().step(4, rendered=True).picture('stopped')}


def check(records: dict[str, Record]) -> None:
    end = records['ribbon'].pictures['end']
    row = [end.at((x, 0, 0)) for x in (.1, .5, 1, 1.5, 1.9)]
    must(row[0][0] > .9 and row[0][1] < .4 and row[-1][1] > .9 and row[-1][0] < .4, f'it begins red and ends green: {row}')
    must(all(a[0] > b[0] and a[1] < b[1] and max(a[2], b[2]) < .02 for a, b in zip(row, row[1:])), f'and goes from the one to the other: {row}')
    must(all(abs(light - .735) < .03 for light in row[2][:2]), f'half red and half green in linear light in the middle, so the colour counts once: {row[2]}')
    must(max(end.at((-.1, 0, 0))) == 0 == max(end.at((2.1, 0, 0))), 'nothing is drawn beyond its ends')
    must(max(records['ribbon'].pictures['stopped'].bright()) == 0, 'it is gone after Stop')

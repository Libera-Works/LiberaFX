"""The GPU Model Renderer draws a mesh of the engine on each living particle, 1 m large (#48, Plugins/Unity/GPU-USAGE.txt)."""
import math

from liberatools.engine_tests import Effect, Record, Scene, View, must

VIEW = View(6, (0, 20, -20), (0, .5, 0), (0, 1, 0), size=480)
SCENES = {'cubes': Scene(Effect('gpu-model.lfxp', gpu={'particles': 0}, meshes={'/Engine/BasicShapes/Cube.Cube': 'cube'}), view=VIEW).step(30, rendered=True).read('end').picture('end')}


def check(records: dict[str, Record]) -> None:
    record = records['cubes']
    living, picture = record['end'].gpu['particles'], record.pictures['end']
    must(living, 'GPU particles live')
    # They fly in one column, so the camera sees the top of the highest cube, at 45 degrees. (Unity's material shows the front too, which no sun lights.)
    x, y, z = max((particle.position for particle in living.values()), key=lambda place: place[1])
    for right, ahead, wanted in ((-.4, -.4, True), (.4, -.4, True), (-.4, .4, True), (.4, .4, True), (-.6, 0, False), (.6, 0, False), (0, .6, False)):
        shown = max(picture.at((x + right, y + .5, z + ahead))) > .05
        must(shown == wanted, f'a cube of 1 m on the highest particle, {(x, y, z)}: {right}, {ahead} m from the middle of its top is {"lit" if shown else "dark"}')
    lit = sum(value > .05 for value in picture.bright()) * (picture.view.metres / picture.size) ** 2
    most = (2 + y) * math.sqrt(.5)
    must(lit < most + .05, f'nothing else is drawn: {lit:.3f} m2, not {most:.3f}')

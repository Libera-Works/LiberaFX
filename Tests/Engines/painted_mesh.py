"""The vertex colour of a mesh of the engine is the number that the mesh has, in a Point Set too (#647, docs/site/point-sets.md).

Artists paint masks with it. The mesh has a red of .25 on the left and of .5 on the right, and the Point Set takes the points with .35 or more.
Not asked in Unreal's mobile renderer: the picture of its sprites is calculated there by nobody, and the plugin says so (#645)."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

SCENES = {'mask': Scene(Effect('point-set/painted-mesh.lfxp', cpu={'points': cell('point-set/painted-mesh.system.txt', 0, 0)}, meshes={'/Game/FX/Painted': 'painted'}), also=('godot.gl_compatibility',))
          .step(seconds=0).read('start')}


def check(records: dict[str, Record]) -> None:
    places = [particle.position[0] for particle in records['mask']['start'].cpu['points'].values()]
    must(len(places) == 256, f'{len(places)} of 256 particles start on the part of the mesh that is painted with .5')
    must(min(places) > .09, f'no particle starts on the part that is painted with .25: {min(places)}')

"""An effect whose mesh or material the game has not given it does not start, and tells which one is missing (#647, docs/site/engine-models.md)."""
from liberatools.engine_tests import OK, Effect, Record, Scene, must

MESH, MATERIAL = '/Game/LiberaFxSamples/Cube.Cube', '/Game/LiberaFxMaterialSample/PulseMaterial.PulseMaterial'
CUBE = {name: 'cube' for name in ('/Engine/BasicShapes/Cube.Cube', MESH)}
MISSING = {'mesh': ('model-draw/Cube.lfxp', {}, 'Cube.Cube'), 'material': ('model-material/MaterialPulse.lfxp', CUBE, MATERIAL), 'GPU': ('driven-gpu-model.lfxp', {}, 'Cube.Cube')}
SCENES = {name: Scene(Effect(file, meshes=meshes, plays=False)).play(answer='play').read('refused') for name, (file, meshes, _) in MISSING.items()}


def check(records: dict[str, Record]) -> None:
    for name, (_, _, missing) in MISSING.items():
        record = records[name]
        error = record['refused'].effects[0].error
        must(record.answers['play'] != OK and missing in error, f'{name}: {missing} is named: {record.answers["play"]} {error}')

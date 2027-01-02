"""An effect that sets a parameter which the material of the game has not does not play, and the log names the parameter (#647, docs/site/engine-integration.md, Engine materials).

The material of the players has Color, and nothing says which parameter belongs to it (#613). A ribbon and a model of each kind set that one, or Missing."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, must

CUBE = {name: 'cube' for name in ('/Engine/BasicShapes/Cube.Cube', '/Game/LiberaFxSamples/Cube.Cube')}
RENDERERS = 'direct-ribbon', 'direct-model', 'gpu-ribbon', 'gpu-model'
SCENES = {f'{renderer} {name}': Scene(Effect(f'material-parameters/named-{renderer}-{name}.lfxp', meshes=CUBE, colored=('/Game/LiberaTests/M_Parameters',), same_name=True, plays=False),
                                      also=LIMITED if renderer.startswith('direct') else ()).play(answer='start').step(3, rendered=True).read('end')
          for renderer in RENDERERS for name in ('has', 'lacks')}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        plays = record.answers['start'] == 0 and record['end'].playing
        if plays != name.endswith('has'):
            wrong.append(f"{name}: the answer is {record.answers['start']}, and it {'plays' if plays else 'does not play'}: {record.told}")
        elif not plays and not any('Missing' in line for line in record.told):
            wrong.append(f'{name}: the log does not name the parameter: {record.told}')
    must(not wrong, '; '.join(wrong))

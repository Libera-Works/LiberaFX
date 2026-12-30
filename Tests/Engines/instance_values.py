"""Each instance of a Spawnable Group keeps the values that the game gives it alone (#404, docs/design/game-api.md).

Two instances get their own speed (a number) and matrix (16 numbers); their graphs hand them back as result and matrixResult. What is not
there, or does not fit, is refused and changes nothing."""
from liberatools.engine_tests import OK, Record, Scene, must

NAMES = ('speed', 'result', 'matrix', 'matrixResult')
OWN = [((17.25,), tuple(1.5 + lane for lane in range(16))), ((29.5,), tuple(101.25 + lane for lane in range(16)))]
scene = Scene('gameio/InstanceGameIo.lfxp', also=('unreal.mobile',), instances={'group': ('gameio/InstanceGameIo.container', NAMES)}).step().signal('spawn').signal('spawn').step().read('born')
for index, (speed, matrix) in enumerate(OWN):
    scene.set_instance('group', index, 'speed', *speed).set_instance('group', index, 'matrix', *matrix)
scene.step().read('own').set_instance('group', -1, 'speed', 1, answer='no instance').set_instance('group', 0, 'nothing', 1, answer='no property')
scene.set_instance('group', 0, 'speed', 1, 2, answer='two numbers').set_instance('group', 0, 'speed', answer='no number')
SCENES = {'two': scene.step().read('refused')}


def check(records: dict[str, Record]) -> None:
    record = records['two']
    born = record['born'].instances['group']
    must(len(born) == 2 and all(values['speed'] == [0] for values in born), f'two instances begin with speed 0: {born}')
    for when in ('own', 'refused'):
        for index, (values, (speed, matrix)) in enumerate(zip(record[when].instances['group'], OWN)):
            for name in NAMES:
                wanted = list(speed if name in ('speed', 'result') else matrix)
                must(values[name] == wanted, f'{when}: {name} of instance {index} is {values[name]}, not {wanted}')
    must(len(record.answers) == 4 and OK not in record.answers.values(), f'something wrong was taken: {record.answers}')

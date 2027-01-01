"""A mistake in a call of the game is told in the log, each once per play and with the same words, and the effect goes on (#647, docs/design/game-api.md 2.6).

A wrong name and a wrong value, for a Property before Play and while the effect plays, and for a Signal. An effect without a package
fails, and that is an error: Play returns it, the log and the error event say it."""
from liberatools.engine_tests import NOT_FOUND, WRONG_TYPE, Effect, Record, Scene, must

NOT_READY = 7
NAME = "Set Property: The effect has no Input Property 'rate'. Did you mean 'Rate'? It has: Rate, Lit, Tint, Size, Offset, Weights, Plain, Target, Frame."
VALUE = "Set Property: The Input Property 'Rate' takes a Float, and the value is a Vector3."
SIGNAL = "Send Signal: The effect has no Input Signal 'Spawn'. Did you mean 'spawn'? It has: spawn."
FULL = "Send Signal: The Input Signal 'spawn' takes no value, and the value is a Float."
EMPTY = 'The effect has no package, or an empty one.'


def wrong_properties(scene: Scene, when: str) -> Scene:
    """Each twice."""
    for turn in '12':
        scene = scene.set('rate', 1, answer=f'name {when} {turn}').set('Rate', 1, 2, 3, answer=f'value {when} {turn}')
    return scene


properties = wrong_properties(Scene(Effect('gameio/InitialValues.lfxp', values=('Heard',), plays=False)), 'before').set('Rate', 2).play().step()
properties = wrong_properties(wrong_properties(properties, 'first').step().stop().play().step(), 'second').step().read('end')
signals = Scene('gameio/InstanceGameIo.lfxp').step()
for turn in '12':
    signals = signals.signal('Spawn', answer=f'name {turn}').signal('spawn', 1, answer=f'value {turn}').step()
SCENES = {'properties': properties, 'signals': signals.read('end'),
          'nothing': Scene(Effect('gameio/InitialValues.lfxp', plays=False)).lose_package().play(answer='start').step(2, rendered=True).read('end')}
# How often the log says what, and what the error event says
WANTED = {'properties': ({NAME: 3, VALUE: 3}, []), 'signals': ({SIGNAL: 1, FULL: 1}, []), 'nothing': ({EMPTY: 1}, [EMPTY])}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, (lines, errors) in WANTED.items():
        record = records[name]
        found = {line: sum(line in text for text in record.told) for line in lines}
        if found != lines or len(record.told) != sum(lines.values()):
            wrong.append(f'{name}: the log says {record.told}, not {lines}')
        if record.errors != errors:
            wrong.append(f'{name}: the error event says {record.errors}, not {errors}')
        for call, answer in record.answers.items():
            right = NOT_READY if call == 'start' else NOT_FOUND if call.startswith('name') else WRONG_TYPE
            if answer != right:
                wrong.append(f'{name}, {call}: the result is {answer}, not {right}')
    heard = records['properties']['end'].effects[0].values['Heard']
    if heard != [2]:
        wrong.append(f'the effect reads {heard}, not the 2 of before')
    must(not wrong, '; '.join(wrong))

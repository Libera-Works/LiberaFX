"""A value that the game sets before Play is there at the first birth, and it stays until the game takes it back (#290, #424, docs/design/game-api.md).

InitialValues: Heard is what the effect reads of Rate, whose own value is 0.25. The game's value goes before that of the component or node,
which goes before that of the effect. BornWith: three particles of a burst at time 0 send the Power (4) that they were born with."""
from liberatools.engine_tests import NOT_FOUND, OK, WRONG_TYPE, Effect, Record, Scene, must

MOBILE = ('unreal.mobile',)
VALUES = ('Heard', 'Lit')


def unborn(**more) -> Effect:
    return Effect('gameio/InitialValues.lfxp', values=VALUES, plays=False, **more)


SCENES = {
    'birth': Scene('gameio/BornWith.lfxp', plays=False, also=MOBILE).set('Power', 8).play().step().read('first').finish(0).step(3).read('over')
    .set('Power', 16).play().step().read('second'),
    'stays': Scene(unborn(), also=MOBILE).set_initial('Rate', .75).set('Rate', 2).play().step().read('2 game').set('Rate', 3).restart().step().read('3 restart')
    .stop().play().step().read('3 play').stop().clear('Rate').play().step().read('0.75 cleared').set('Rate', 5).set('Lit', 0).step().read('5 again')
    .clear().step().read('0.75 all cleared'),
    'another': Scene(unborn(), Effect('gameio/InitialValues.lfxp', plays=False), also=MOBILE).set('Rate', 9, of=1).play(of=1).step().stop(of=1).play().step().read('0.25 new'),
    'start': Scene(unborn(), also=MOBILE).set_initial('Rate', .5).play().step().read('0.5 begins').set_initial('Rate', .75).step().read('0.75 follows')
    .set('Rate', 2).set_initial('Rate', .5).step().read('2 game').clear('Rate').step().read('0.5 cleared').stop().play().step().read('0.5 play')
    .clear_initial('Rate').step().read('0.25 effect'),
    'refused': Scene(unborn(), also=MOBILE).set('rate', 1, answer='set rate').set('Heard', 1, answer='set Heard').clear('rate', answer='clear rate')
    .set('Rate', 1, 2, 3, answer='set 3 numbers').set_initial('rate', 1, answer='initial rate').set_initial('Rate', 1, 2, answer='initial 2 numbers')
    .set('Rate', 1, answer='right').play().step().read('1 only the right one')}
ANSWERS = {'set rate': NOT_FOUND, 'set Heard': NOT_FOUND, 'clear rate': NOT_FOUND, 'set 3 numbers': WRONG_TYPE, 'initial rate': NOT_FOUND,
           'initial 2 numbers': WRONG_TYPE, 'right': OK}


def check(records: dict[str, Record]) -> None:
    birth = records['birth']
    must(not birth['over'].playing, 'Finish(0) ends it')
    first, second = birth['first'].signals, birth['second'].signals[len(birth['over'].signals):]
    for when, signals, power in (('first', first, 8), ('second', second, 16)):
        must(len(signals) >= 3 and all(signal.values == (power,) for signal in signals), f'the {when} burst is born with {[signal.values for signal in signals]}, not {power}')
    for scene in ('stays', 'another', 'start', 'refused'):
        for name, read in records[scene].reads.items():
            heard, wanted = read.effects[0].values['Heard'], [float(name.split()[0])]
            must(heard == wanted, f'{scene}: the effect reads {heard}, not {wanted} ({name})')
            lit = [0.0 if name.startswith('5') else 1.0]
            must(read.effects[0].values['Lit'] == lit, f'{scene}: Lit is {read.effects[0].values["Lit"]}, not {lit} ({name})')
    must(records['refused'].answers == ANSWERS, f'the calls answer {records["refused"].answers}, not {ANSWERS}')

"""An effect that the game has taken out of the scene does not play: Play and Restart say NotReady, and back in the scene it plays (#647, docs/design/game-api.md 2.6).

An object that is switched off, a component that is not registered and a node outside the tree get no frame, so nothing would move."""
from liberatools.engine_tests import Effect, Record, Scene, must

NOT_READY = 7
SCENES = {'outside': Scene(Effect('gameio/InitialValues.lfxp', values=('Heard',), plays=False)).take_out().play(answer='play').restart(answer='restart').step(2)
          .read('outside').take_out(False).step().read('back').play().step(2).read('plays')}


def check(records: dict[str, Record]) -> None:
    record = records['outside']
    must(record.answers == {'play': NOT_READY, 'restart': NOT_READY}, f'outside the scene Play and Restart say NotReady: {record.answers}')
    playing = {name: read.effects[0].playing for name, read in record.reads.items()}
    must(playing == {'outside': False, 'back': False, 'plays': True}, f'it plays only after the Play that comes in the scene: {playing}')

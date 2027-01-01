"""An effect that goes out of sight when it is over (When Finished) is seen again when the game plays it again (#290, #647, docs/site/control-from-the-game.md)."""
from liberatools.engine_tests import Record, Scene, View, must

SCENES = {again: getattr(Scene('material-parameters/light-direct-sprite.lfxp', when_finished='hide', view=View(8, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=160))
                         .step(5, rendered=True).picture('first').finish(0).step(5, rendered=True).picture('over'), again)()
          .step(5, rendered=True).read('end').picture('again') for again in ('play', 'restart')}


def check(records: dict[str, Record]) -> None:
    for again, record in records.items():
        seen = {name: sum(value > .05 for value in picture.bright()) for name, picture in record.pictures.items()}
        must(seen['first'] > 20 and seen['over'] == 0, f'the effect is seen, and then not any more: {seen}')
        must(record['end'].playing and seen['again'] > 20, f'{again} shows it again: {seen}, it plays: {record["end"].playing}')

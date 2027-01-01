"""Every camera that draws an effect shows its Fluid 3D, as it shows its sprites: both halves of a split screen, and no camera of another Render View (#647, docs/site/render-views.md)."""
from liberatools.engine_tests import Record, Scene, View, must

AT = dict(metres=5, eye=(.6, 2, -8), at=(.6, .8, .6), up=(0, 1, 0), size=200)


def seen(beside: View) -> Scene:
    return Scene('samples/Fluid3DSmoke.lfxp', view=View(**AT), beside=beside).step(40, seconds=1 / 30, rendered=True).picture('drawn')


SCENES = {'split screen': seen(View(**AT)), 'Minimap': seen(View(**AT, shows='Minimap'))}


def check(records: dict[str, Record]) -> None:
    drawn = {name: [sum(value > .051 for value in pictures['drawn'].bright()) for pictures in (record.pictures, record.beside)] for name, record in records.items()}
    first, second = drawn['split screen']
    must(first > 200 and abs(first - second) <= .05 * first, f'split screen: {first} pixels of the smoke in the first view and {second} in the second')
    first, second = drawn['Minimap']
    must(first > 200 and second == 0, f'a camera that shows another Render View: {second} pixels of the smoke ({first} in the Game view)')

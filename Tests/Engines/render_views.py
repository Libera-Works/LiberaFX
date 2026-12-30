"""A camera draws the Render Views it is tagged with and no other; one without a tag draws Game (#128, docs/design/camera-views.md).

At one place two effects draw: red and green into Game, blue and yellow into Minimap."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

FRONT = {'eye': (0, 0, -10), 'at': (0, 0, 0), 'up': (0, 1, 0), 'size': 160}
SCENES = {'both': Scene(Effect('draw-order/render-view-game.lfxp'), Effect('draw-order/render-view-minimap.lfxp'), view=View(5, **FRONT), beside=View(5, **FRONT, shows='Minimap'), also=LIMITED)
          .step(6, rendered=True).picture('drawn')}


def check(records: dict[str, Record]) -> None:
    for who, picture in (('Game', records['both'].pictures['drawn']), ('Minimap', records['both'].beside['drawn'])):
        lit = [color for y in range(picture.size) for x in range(picture.size) if max(color := picture.pixel(x, y)) > .3]
        blue, other = sum(color[2] > .3 or min(color[:2]) > .3 for color in lit), sum(color[2] <= .3 and min(color[:2]) <= .3 for color in lit)
        must((other > 20 and blue == 0) if who == 'Game' else (blue > 20 and other == 0), f'the camera of {who} shows {other} pixels of the effect in Game and {blue} of the one in Minimap')

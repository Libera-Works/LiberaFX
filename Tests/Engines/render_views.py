"""A camera draws the Render Views it is tagged with and no other; one without a tag draws Game (#128, docs/design/camera-views.md).

At one place two effects draw: red and green into Game, blue and yellow into Minimap. In 'chosen' the game shows both plays to chosen cameras only
(#580, docs/site/render-graph.md, Show an effect to chosen cameras): what its author drew into Game goes to Minimap, and what is in Minimap stays there
although the game said Left. A Fluid 2D and a Fluid 3D go with their effect."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

FRONT = {'eye': (0, 0, -10), 'at': (0, 0, 0), 'up': (0, 1, 0), 'size': 160}
GAME, MINIMAP = 'draw-order/render-view-game.lfxp', 'draw-order/render-view-minimap.lfxp'
SCENES = {name: Scene(Effect(GAME, shows_to=game), Effect(MINIMAP, shows_to=minimap), view=View(5, **FRONT), beside=View(5, **FRONT, shows='Minimap'), also=LIMITED)
          .step(6, rendered=True).picture('drawn') for name, (game, minimap) in {'both': ('', ''), 'chosen': ('Minimap', 'Left')}.items()}
FLUIDS = {'FluidSmoke': {'metres': 6, 'eye': (0, 2, -10), 'at': (0, 0, 0)}, 'Fluid3DSmoke': {'metres': 5, 'eye': (.6, 2, -8), 'at': (.6, .8, .6)}}
SCENES |= {name: Scene(f'samples/{name}.lfxp', shows_to='Minimap', view=View(**at, up=(0, 1, 0), size=200), beside=View(**at, up=(0, 1, 0), size=200, shows='Minimap'))
           .step(60, seconds=1 / 30, rendered=True).picture('drawn') for name, at in FLUIDS.items()}


def check(records: dict[str, Record]) -> None:
    for name in ('both', 'chosen'):
        for who, picture in (('Game', records[name].pictures['drawn']), ('Minimap', records[name].beside['drawn'])):
            lit = [color for y in range(picture.size) for x in range(picture.size) if max(color := picture.pixel(x, y)) > .3]
            blue, other = sum(color[2] > .3 or min(color[:2]) > .3 for color in lit), sum(color[2] <= .3 and min(color[:2]) <= .3 for color in lit)
            text = f'{name}: the camera of {who} shows {other} pixels of the effect in Game and {blue} of the one in Minimap'
            if name == 'both':
                must((other > 20 and blue == 0) if who == 'Game' else (blue > 20 and other == 0), text)
            else:
                must(other == blue == 0 if who == 'Game' else other + blue > 20, text)
    for name in FLUIDS.keys() & records.keys():   # a renderer without moving textures plays neither
        game, minimap = (sum(value > .051 for value in pictures['drawn'].bright()) for pictures in (records[name].pictures, records[name].beside))
        must(game == 0 and minimap > 50, f'{name}, shown to the cameras of Minimap: {minimap} pixels there and {game} in Game')

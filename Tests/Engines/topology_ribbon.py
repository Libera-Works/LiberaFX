"""The CPU joins particles, points and what a Field has caught, and Ribbons draw the lines (#82, #92, #103, #183, #479, docs/design/topology-ops-restore.md).

The fountain alone, with a Trail, and with each rule that joins its particles; what a Field has caught, without and with its tethers; the points
of a Sphere without and with their lines; rings of points that Direct Draws draw without a particle; the edges of a ball. Each engine counts what
it draws in its own unit, so only one effect is compared with another."""
from liberatools.engine_tests import Record, Scene, must

WHITE = {'/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture': ((1, 1, 1, 1),) * 4}
JOINED = {**dict.fromkeys(('trail', 'chain', 'spatial', 'shortest-path', 'propagation', 'sequential', 'merged', 'chain-placed'), 'plain'),
          'field-tethers': 'field-tethers-plain', 'point-set-topology': 'point-set-topology-plain'}   # with the line -> without it
RINGS, SURFACE = 'point-set-rings', 'surface'
SCENES = {name: Scene(f'topo/{name}.lfxp', textures=WHITE).step(120).read('end') for name in (*JOINED, *sorted(set(JOINED.values())), RINGS, SURFACE)}


def check(records: dict[str, Record]) -> None:
    drawn = {name: record['end'].effects[0].drawn for name, record in records.items()}
    for name, without in JOINED.items():
        must(drawn[name] > drawn[without], f'{name}: the line is drawn: {drawn[name]}, without it {drawn[without]}')
    must(drawn['merged'] > max(drawn['chain'], drawn['spatial']), f'the Merge draws both branches: {drawn}')
    must(drawn['chain-placed'] == drawn['chain'], f'a Draw Matrix moves the line and leaves its shape: {drawn}')
    must(drawn[RINGS] > 0 and drawn[SURFACE] > 0, f'rings without a particle, and the edges of a ball: {drawn}')
    must(records[RINGS]['end'].playing, 'an effect of nothing but Direct Draws has no end of its own')   # #194

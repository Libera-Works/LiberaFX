"""An effect whose Point Set needs a mesh or a texture that the game does not have plays, tells it once, and gets its points when the mesh comes (#581, docs/site/point-sets.md)."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

ROCK = '/Game/FX/Rock'
SCENES = {
    'mesh': Scene(Effect('point-set/missing-mesh.lfxp', cpu={'points': cell('point-set/missing-mesh.system.txt', 0, 0)})).step(30).read('without')
    .give_meshes({ROCK: 'cube'}).step(90).read('with'),
    'texture': Scene('morph/point-set-texture.lfxp', names='morph/point-set-texture.node.txt', cpu=('node',)).step(10).read('without'),
}


def reach(place: tuple) -> float:
    return max(abs(value) for value in place)


def check(records: dict[str, Record]) -> None:
    mesh, texture = records['mesh'], records['texture']
    for particle in mesh['without'].cpu['points'].values():
        must(reach(particle.position) < 1e-6, f'without its mesh no particle has a place on one: {particle.position}')
    places = [reach(particle.position) for particle in mesh['with'].cpu['points'].values()]
    born = [place for place in places if place > 1e-6]
    must(len(born) >= 50, f'{len(born)} particles start on the mesh within a second and a half after it came')
    must(all(abs(place - .5) < 1e-3 for place in born), f'they start on the faces of the cube: {born}')
    particles = texture['without'].cpu['node'].values()
    must(len(particles) == 256 and all(reach(particle.color) < 1e-6 for particle in particles), f'without its texture a Point Set has its points, and 0 for the colour: {len(particles)}')
    for name, record, named in (('mesh', mesh, ROCK), ('texture', texture, 'LogoTexture')):
        told = [text for text in record.told if "The Point Set '" in text and f"'{named}'" in text]
        must(len(told) == 1, f'{name}: the log names the Point Set and {named} once: {record.told}')
        must(not record.errors, f'{name}: it is no error: {record.errors}')

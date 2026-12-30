"""Particles start on a mesh of the engine, on the CPU and on the GPU, and see its normals and triangles (#103, #161, #192, docs/site/point-sets.md).

The cube and the cone of the engine are 1 m large. engine-mesh-tip takes only the points at the cone's tip; engine-mesh-row makes three copies of the
cube, 2 m apart along x and 4 m along z; engine-mesh-full makes more than a Procedural Model can have, which the log says once for all effects of the asset."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

CUBE, CONE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}, {'/Engine/BasicShapes/Cone.Cone': 'cone'}


def effect(name: str, meshes: dict = CUBE, role: str = 'points') -> Effect:
    return Effect(f'point-set/{name}.lfxp', cpu={role: cell(f'point-set/{name}.system.txt', 0, 0)}, meshes=meshes)


SCENES = {name: Scene(effect(name, CONE if name.endswith('tip') else CUBE)).step(seconds=0).read('start') for name in ('engine-mesh', 'engine-mesh-tip', 'engine-mesh-row')}
SCENES['full'] = Scene(effect('engine-mesh-full'), effect('engine-mesh-full', role='other')).step(3).read('end')
SCENES['GPU'] = Scene('point-set/gpu-engine-mesh.lfxp', manual_root=True, gpu={'points': 64}, names='point-set/gpu-point-set.node.txt', meshes=CUBE).step(10, rendered=True).read('end')


def reach(place: tuple) -> float:
    return max(abs(value) for value in place)


def check(records: dict[str, Record]) -> None:
    cube, tip, row = (list(records[name]['start'].cpu['points'].values()) for name in ('engine-mesh', 'engine-mesh-tip', 'engine-mesh-row'))
    must(len(cube) == len(tip) == len(row) == 256, f'256 particles each, not {len(cube)}, {len(tip)} and {len(row)}')
    for particle in cube:
        must(abs(reach(particle.position) - .5) < 1e-3, f'a particle starts on a face of the cube, not at {particle.position}')
    must(any(particle.position[1] > .4 for particle in cube) and any(particle.position[1] < -.4 for particle in cube), 'particles start at the top and at the bottom')
    for particle in tip:
        x, y, z = particle.position
        must(abs(y - .5) < .02 and x * x + z * z < .05 ** 2, f"a particle starts on the cone's tip, not at {particle.position}")
    copies = [0, 0, 0]
    for particle in row:
        x, y, z = particle.position
        copy = min(max(round(x / 2), 0), 2)
        must(abs(reach((x - 2 * copy, y, z - 4 * copy)) - .5) < 1e-3, f'a particle starts on a copy of the cube, not at {particle.position}')
        copies[copy] += 1
    must(min(copies) > 40, f'each copy has particles: {copies}')
    told = [text for text in records['full'].told if 'is empty: its Procedural Model cannot be built: with ' in text and "of the Point Set 'Cube' it has too many vertices" in text]
    must(len(told) == 1, f'the log says once which Point Set is empty and why: {records["full"].told}')
    gpu = records['GPU']['end'].gpu['points'].values()
    must(len(gpu) == 64, f'{len(gpu)} GPU particles live, not 64')
    for particle in gpu:
        must(abs(reach(particle.position) - .5) < 1e-3, f'a GPU particle starts on a face of the cube, not at {particle.position}')
        normal, triangles = particle.color[:3], particle.color[3]
        must(abs(reach(normal) - 1) < 1e-3 and abs(sum(value * value for value in normal) - 1) < 2e-3, f"a GPU particle sees a face's normal, not {normal}")
        must(triangles in (12, 48), f"Point Set Info counts the triangles of the cube, 12, in Unreal's own 48, not {triangles}")


APART = None   # the triangles of each engine's cube have their own order

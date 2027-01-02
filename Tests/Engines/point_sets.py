"""GPU particles are born on Point Sets and read their attributes (#103, #105, #106, #116, docs/design/point-sets-attributes.md).

64 particles on the unit Sphere of the Attribute Graph, Color = (Normal, number of triangles); the same with a Point Set Weight that leaves
the upper half; the points of the Sphere with a colour of their own (noise, noise, 1, 1); with a Normal of
their own, straight up and round the up axis (#491); a closed Procedural Spline of radius 2 in the XZ
plane, Color = (Tangent.x, Tangent.z, global u, length), alone and as the second of three curves in one set; the Sphere from a library that
is in the package (#215). A library that is bound while the game runs is a question for the engines' own tests."""
import math

from liberatools.engine_tests import Particle, Record, Scene, distance, must

COUNT = 64
SPHERES = ('gpu-point-set', 'gpu-point-set-weighted', 'gpu-point-set-library')
CURVES = ('gpu-point-set-curve', 'gpu-point-set-curves')
COLOURED = 'gpu-point-set-attributes'
NORMALS = ('gpu-point-set-normal-up', 'gpu-point-set-normal-round')
LENGTH = 12.5118885   # of the circle, which is made of pieces
SCENES = {name: Scene(f'point-set/{name}.lfxp', manual_root=True, gpu={'gpu': 0}).step(30).read('born') for name in (*SPHERES, *CURVES, COLOURED, *NORMALS)}


def sphere(name: str, particles: list[Particle]) -> None:
    for one in particles:
        normal, radius = one.color[:3], distance(one.position, (0, 0, 0))
        must(.95 < radius < 1.001, f'{name}: {one.id} is on the Sphere: {radius}')
        must(abs(distance(normal, (0, 0, 0)) - 1) < 1e-3, f'{name}: the Normal of {one.id} has the length 1: {normal}')
        must(sum(a * b for a, b in zip(one.position, normal)) > .9 * radius, f'{name}: the Normal of {one.id} points outward: {normal} at {one.position}')
        must(one.color[3] > 100, f'{name}: the Sphere has {one.color[3]} triangles')
    low, high = (way(one.position[1] for one in particles) for way in (min, max))
    must(high > .3 and (low >= -1e-3 if name.endswith('weighted') else low < -.3), f'{name}: spread from y {low} to {high}')


def curve(name: str, particles: list[Particle]) -> None:
    for one in particles:
        (x, y, z), (tangent_x, tangent_z, u, length) = one.position, one.color
        must(abs(math.hypot(x, z) - 2) < .03 and abs(y) < 1e-3, f'{name}: {one.id} is on the circle: {one.position}')
        must(abs(tangent_x * x + tangent_z * z) < .1 and abs(math.hypot(tangent_x, tangent_z) - 1) < 1e-3, f'{name}: the Tangent of {one.id} runs round it: {one.color}')
        around = abs(math.atan2(z, x) / math.tau % 1 - u)
        must(min(around, 1 - around) < .01, f'{name}: the global u of {one.id} follows the angle: {u} at {one.position}')
        must(abs(length - u * LENGTH) < .01, f'{name}: the length at {one.id} is {length}, not {u * LENGTH}')
    places = [one.color[2] * COUNT for one in particles]
    must(all(abs(place - round(place)) < .02 for place in places) and sorted(round(place) % COUNT for place in places) == list(range(COUNT)),
         f'{name}: the uniform pick puts one particle at every k / {COUNT}: {sorted(places)}')


def written(name: str, particles: list[Particle]) -> None:
    for one in particles:
        (x, y, z), normal = one.position, one.color[:3]
        must(.95 < distance(one.position, (0, 0, 0)) < 1.001, f'{name}: the shape stays, {one.id} is on the Sphere: {one.position}')
        must(abs(distance(normal, (0, 0, 0)) - 1) < 1e-3, f'{name}: the Normal of {one.id} has the length 1: {normal}')
        if name.endswith('up'):
            must(distance(normal, (0, 1, 0)) < 1e-4, f'{name}: the Normal of {one.id} is straight up: {normal}')
        elif abs(y) < .9:   # the triangles at the poles have a corner that keeps its own
            must(abs(normal[1]) < 1e-4 and normal[0] * z - normal[2] * x > .99 * math.hypot(x, z), f'{name}: the Normal of {one.id} runs round the axis: {normal} at {one.position}')


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        particles = list(record['born'].gpu['gpu'].values())
        must(len(particles) == COUNT, f'{name}: {len(particles)} of {COUNT} particles')
        if name in CURVES:
            curve(name, particles)
        elif name in SPHERES:
            sphere(name, particles)
        elif name in NORMALS:
            written(name, particles)
        else:
            reds = [one.color[0] for one in particles]
            for one in particles:
                must(.95 < distance(one.position, (0, 0, 0)) < 1.001, f'{name}: {one.id} is on the Sphere: {one.position}')
                must(-1e-4 <= one.color[0] <= 1.0001 and distance(one.color[1:], (one.color[0], 1, 1)) < 1e-4, f'{name}: the colour of {one.id} is (noise, noise, 1, 1): {one.color}')
            must(max(reds) - min(reds) > .1, f'{name}: the noise varies over the Sphere: {min(reds)} to {max(reds)}')

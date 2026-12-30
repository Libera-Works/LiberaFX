"""Points take their colour from a texture of the engine, and particles go from one logo to another with its colours (#102, docs/design/morph-colors.md).

Born on a plane of 3 m that has a texture of 2 x 2 texels, each particle has the colour of the texture at its place, on the CPU and on the GPU. The first row of the texture is
where V is 0 in the engine.
After three seconds every particle of one logo is on the other one and has its colours; so are those of a burst of 4,096 of which only the
points of the Sphere live."""
from liberatools.engine_tests import Particle, Record, Scene, must

TEXELS = ((1, 0, 0, 1), (0, 1, 0, 1), (0, 0, 1, 1), (1, 1, 1, 1))   # red, green, below them blue, white
COUNTS = {'point-set-texture': 256, 'logo-morph': 3000, 'gpu-point-set-texture': 64, 'gpu-logo-morph': 64, 'gpu-point-set-morph': 325}


def scene(name: str) -> Scene:
    gpu = name.startswith('gpu-')
    return Scene(f'morph/{name}.lfxp', manual_root=gpu, names=f'morph/{name}.node.txt', textures={'LogoTexture': TEXELS} if name.endswith('texture') else None, rows='v0',
                 **({'gpu': {'node': 0}} if gpu else {'cpu': ('node',)})).step(10 if name.endswith('texture') else 181).read('end')


SCENES = {name: scene(name) for name in COUNTS}


def texture(one: Particle) -> tuple:
    """Bilinear between the middles of the texels; v goes up."""
    x, y = (min(max((axis / 3 + .5) * 2 - .5, 0), 1) for axis in one.position[:2])
    return tuple((a * (1 - x) + b * x) * (1 - y) + (c * (1 - x) + d * x) * y for a, b, c, d in zip(*TEXELS))


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        read = record['end']
        particles = (read.gpu or read.cpu)['node'].values()
        must(len(particles) == COUNTS[name], f'{name}: {len(particles)} particles, not {COUNTS[name]}')
        for one in particles:
            (x, y, z), (r, g, b, a) = one.position, one.color
            if name.endswith('texture'):
                must(max(abs(p - q) for p, q in zip(one.color, texture(one))) < 2e-3, f'{name}: {one.id} has the colour of the texture at {one.position}: {one.color}, not {texture(one)}')
            elif name.endswith('logo-morph'):
                must((x * x + y * y) ** .5 < .375 * 3 and abs(z) < 1e-3 and abs(r - 1) < 1e-3 and .09 < g < .46 and .09 < b < .61 and -1e-3 < a < 1.001,
                     f'{name}: {one.id} is on the second logo with its colours: {one.position}, {one.color}')
            else:
                must(max(abs(r - 1), abs(g - .55), abs(b - .15)) < 1e-3, f'{name}: {one.id} has arrived: {one.color}')

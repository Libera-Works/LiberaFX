"""GPU particles collide with what the Scene Depth shows, also in long steps, and not with what is behind it (#224, #496, #627, docs/design/world-layers.md).

The depth is given: the plane z = 0, seen from z = 5. 16 particles fall onto it from z = 2. In the second effect a step takes 150 ms; x is the kind of a
particle: 0 falls onto the plane and moves about 1 m in the step that meets it, 1 comes from behind it, 2 flies away behind it. Color: red is the distance,
or green the hits so far. The third view has no perspective: 16 particles fall at (3, 3), where only such a view finds the step in the corner of its picture.
Each scene ends after one hit (step 38, 5 and 33): in step 75, 9 and 65 a particle is back at exactly the height of a hit, where the last bit would decide."""
from liberatools.engine_tests import Record, Scene, must

SCENES = {'falling': Scene('sd/gpu-scene-depth.lfxp', manual_root=True, gpu={'particles': 0}, names='sd/gpu-scene-depth.node.txt', depth=True).step(60, rendered=True).read('end'),
          'long steps': Scene('sd/gpu-scene-depth-long.lfxp', manual_root=True, gpu={'particles': 0}, names='sd/gpu-scene-depth-long.node.txt', depth=True)
          .step(8, seconds=.15, rendered=True).read('end'),
          'no perspective': Scene('sd/gpu-scene-depth-placed.lfxp', manual_root=True, position=(3, 3, 0), gpu={'particles': 0}, names='sd/gpu-scene-depth.node.txt',
                                  depth=True, orthographic=True).step(60, rendered=True).read('end')}


def check(records: dict[str, Record]) -> None:
    falling, long, seen = (list(records[name]['end'].gpu['particles'].values()) for name in SCENES)
    must(len(falling) == len(long) == len(seen) == 16, f'all 16 particles live: {len(falling)}, {len(long)}, {len(seen)}')
    for particle in falling:
        height = particle.position[2]
        must(0 < height < 1, f'a particle lies on the plane, not at {height}')
        must(abs(particle.color[0] - height) < 1e-3, f'the distance is the height above the plane: {particle.color[0]}, {height}')
    for particle in seen:
        height = particle.position[2] - .5
        must(0 < height < 1, f'without perspective a particle lies on the step .5 m high, not at {height + .5}')
        must(abs(particle.color[0] - height) < 1e-3, f'without perspective the distance is the height above the step: {particle.color[0]}, {height}')
    heights = [[], [], []]
    for particle in long:
        kind, height, hits = round(particle.position[0]), particle.position[2], particle.color[1]
        heights[kind].append(height)
        must(0 < height < 2.4 and hits > 0 if kind == 0 else hits == 0, f'a particle of kind {kind} is at {height:.3f} after {hits} hits')
    must(all(heights), f'particles of each kind live: {[len(kind) for kind in heights]}')
    up, down = heights[1][-1], heights[2][-1]
    must(up > 0 and abs(up + 2 * down + 2.7) < 1e-3, f'the particles behind the plane fly on: {up}, {down}')

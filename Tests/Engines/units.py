"""A Field in metres is read in metres, on an owner that is scaled and moves (#162, docs/design/units.md).

The owner is scaled by 2 and goes 1 m/s along x from 2 m on. After 60 frames the Color of each Probe particle is what Core reads there. The two are drawn
2 m apart around x = 6 m, and as large as their Size times 0.05 for each metre to the camera, 20 m in front."""
import math

from liberatools.engine_tests import Record, Scene, View, cell, must

FRAMES = 60
scene = Scene('units/units.lfxp', view=View(8, (6, 0, -20), (6, 0, 0), (0, 1, 0)), also=('unreal.mobile',), position=(2, 0, 0), scale=(2, 2, 2), cpu={'probes': cell('units/units.txt', 0, 1)})
for probe in range(2):
    for lane in range(4):
        scene.fact(f'{probe} {lane}', cell('units/units.txt', 3 + probe, 1 + lane))
for frame in range(1, FRAMES + 1):
    scene.place((2 + frame / 60, 0, 0)).step()
SCENES = {'probes': scene.step(1, seconds=0, rendered=True).read('end').picture('end')}


def check(records: dict[str, Record]) -> None:
    record = records['probes']
    found = record['end'].cpu['probes']
    must(len(found) == 2, f'{len(found)} particles live, not 2')
    for probe, particle in enumerate(found.values()):
        wanted = [float(record.facts[f'{probe} {lane}']) for lane in range(4)]
        must(all(abs(a - b) < 2e-3 for a, b in zip(particle.color, wanted)), f'probe {probe} reads {particle.color}, Core {wanted}')
    picture, size = record.pictures['end'], next(iter(found.values())).size[1] * math.hypot(1, 20) * .05
    bright = picture.bright()
    for x in (5, 7):
        middle, _ = picture.where((x, 0, 0))
        reach = int(picture.size / picture.view.metres)
        lit = [(u, v) for v in range(picture.size) for u in range(int(middle) - reach, int(middle) + reach) if bright[v * picture.size + u] > .1]
        must(lit, f'no sprite is drawn around x = {x} m')
        across, high = ((max(row[lane] for row in lit) + min(row[lane] for row in lit) + 1) / 2 for lane in (0, 1))
        must(abs(across - middle) < 3 and abs(high - picture.size / 2) < 3, f'the sprite of x = {x} m stands {across - middle:.1f} and {high - picture.size / 2:.1f} pixels beside its place')
        tall = (max(row[1] for row in lit) - min(row[1] for row in lit) + 1) * picture.view.metres / picture.size
        must(.6 < tall / size < 1.2, f'the sprite of x = {x} m is {tall:.2f} m high; its size is {size:.2f} m')

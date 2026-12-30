"""A Field in metres is read in metres, on an owner that is scaled and moves (#162, docs/design/units.md).

The owner is scaled by 2 and goes 1 m/s along x from 2 m on. After 60 frames the Color of each Probe particle is what Core reads there."""
from liberatools.engine_tests import Record, Scene, cell, must

FRAMES = 60
scene = Scene('units/units.lfxp', also=('unreal.mobile',), position=(2, 0, 0), scale=(2, 2, 2), cpu={'probes': cell('units/units.txt', 0, 1)})
for probe in range(2):
    for lane in range(4):
        scene.fact(f'{probe} {lane}', cell('units/units.txt', 3 + probe, 1 + lane))
for frame in range(1, FRAMES + 1):
    scene.place((2 + frame / 60, 0, 0)).step()
SCENES = {'probes': scene.read('end')}


def check(records: dict[str, Record]) -> None:
    record = records['probes']
    found = record['end'].cpu['probes']
    must(len(found) == 2, f'{len(found)} particles live, not 2')
    for probe, particle in enumerate(found.values()):
        wanted = [float(record.facts[f'{probe} {lane}']) for lane in range(4)]
        must(all(abs(a - b) < 2e-3 for a, b in zip(particle.color, wanted)), f'probe {probe} reads {particle.color}, Core {wanted}')

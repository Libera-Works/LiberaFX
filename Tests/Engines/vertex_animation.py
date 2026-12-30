"""A Vertex Animation plays with the time of the effect, with the age of a particle and from its pin, and stops without a loop (#351).

A box of eight cubes breaks, read from a texture: its edge is 0.49 m from its middle when whole and 1.24 m when broken. Four boxes play the same second
in four ways; in the second effect a GPU particle draws each."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

WAYS = ("with the effect's time", 'of the particle', 'with a wired place', 'without a loop')
PLACES = {'early': (.2, None, .75, .2), 'late': (.5, .25, .75, 1)}   # of the animation; None: the particle is not born yet
SCENES = {name: Scene(f'{file}.lfxp', view=View(13, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=640), also=LIMITED if name == 'CPU' else ()).step(1, seconds=0).step(6, seconds=1 / 30, rendered=True).picture('early')
          .step(69, seconds=1 / 30, rendered=True).picture('late') for name, file in (('CPU', 'vertex-animation'), ('GPU', 'vertex-animation-gpu'))}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        for when, places in PLACES.items():
            for index, (way, place) in enumerate(zip(WAYS, places)):
                edge = .49 + .75 * (place or 0)
                for right, up in ((1, 1), (-1, 1), (1, -1), (-1, -1)):
                    for reach, wanted in ((edge - .1, place is not None), (edge + .1, False)):
                        at = 3 * index - 4.5 + right * reach, up * reach, 0
                        shown = max(record.pictures[when].at(at)) > .1
                        must(shown == wanted, f'{name}, {when}: the box {way} is {"drawn" if shown else "missing"} {reach:.2f} m from its middle, corner {right}, {up}')

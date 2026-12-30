"""Each instance of a Spawnable Group measures its distance to the cameras from its own Instance Matrix, not from the owner (#262, docs/design/instance-matrix.md).

Both are drawn closer than 20 m only: Here, red, 1 m, at the owner; There, green, 4 m, 30 m farther and 3 m to the right. A camera stands 5 m in front of each."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SCENES = {'two': Scene('draw-order/instance-lod.lfxp', view=View(8, (0, 0, -5), (0, 0, 0), (0, 1, 0), size=160), beside=View(8, (3, 0, 25), (3, 0, 30), (0, 1, 0), size=160), also=LIMITED)
          .tier(2).step(8, rendered=True).picture('drawn')}


def check(records: dict[str, Record]) -> None:
    here, there = records['two'].pictures['drawn'], records['two'].beside['drawn']
    must(here.name((0, 0, 0)) == 'red', f'the camera in front of Here sees it: {here.at((0, 0, 0))}')
    must(here.name((3, 0, 30)) == 'black', f'There, 35 m away from that camera, is not drawn: {here.at((3, 0, 30))}')
    must(there.name((3, 0, 30)) == 'green', f'the camera in front of There sees it: {there.at((3, 0, 30))}')

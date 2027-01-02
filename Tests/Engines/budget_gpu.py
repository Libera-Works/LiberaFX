"""The budget of the platform profile counts the GPU particles that every engine reports of its effects (#233, #128, docs/design/quality-lod.md).

Two GPU sprites of 8 particles each, 40 m apart, and a budget for 8 GPU particles: only the effect nearer to the camera has room. With room for 16
both are seen. The camera sees one of them at a time. An effect that is hidden stays so for half a second."""
from liberatools.engine_tests import Effect, Picture, Record, Scene, View, must

ROOM = {'room for one': 8, 'room for both': 16}
NEAR, FAR = -20, 20


def scene(room: int) -> Scene:
    sprites = (Effect('material-parameters/light-gpu-sprite.lfxp', position=(x, 0, 0), profile=f'[limits]\nmaxGpuParticles = {room}\n') for x in (NEAR, FAR))
    near, far = (View(4, (x, 0, -away), (x, 0, 0), (0, 1, 0), size=160) for x, away in ((NEAR, 5), (FAR, 10)))
    return Scene(*sprites, view=near, beside=far).step(90, rendered=True).picture('end')


SCENES = {name: scene(room) for name, room in ROOM.items()}


def seen(picture: Picture) -> bool:
    return max(picture.bright()) > .05


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        found = {'near': seen(record.pictures['end']), 'far': seen(record.beside['end'])}
        wanted = {'near': True, 'far': name == 'room for both'}
        if found != wanted:
            wrong.append(f'{name}: seen {found}, not {wanted}')
    must(not wrong, '; '.join(wrong))

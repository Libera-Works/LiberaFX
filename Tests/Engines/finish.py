"""Finish waits for GPU particles, tells them its state, and is not Stop (#290, docs/design/game-api.md section 6).

Every particle writes what it reads of Finish State into its position: (side + Is Finishing, Time Since Finish, Progress); the CPU's side
is -3, the GPU's 3. The particles of finish live 2 s, those of finish-auto 0.5 s, those of finish-forever for ever. How the picture fades
is a question for the engines' own tests."""
from liberatools.engine_tests import Read, Record, Scene, must

STEP = 1 / 60
CPU, GPU = -3, 3


def finish(steps: int = 5) -> Scene:
    return Scene('finish/finish.lfxp', cpu=('finish.cpu',), gpu={'gpu': 0}).step(steps)


def alone(name: str) -> Scene:
    return Scene(f'finish/{name}.lfxp', names='finish/finish.txt', gpu={'gpu': 0})


SCENES = {
    'waits': finish(30).read('before').finish().step(30).read('half').finish(1).step(12).read('shorter').step(46).read('late').until_finished('rest', 20).read('over'),
    'forever': alone('finish-forever').step(5).finish().until_finished('rest', 20).read('over'),
    'forever, 0.5 s': alone('finish-forever').step(5).finish(.5).step(10).read('ten').until_finished('rest', 60).read('over'),
    'by itself': alone('finish-auto').step(20).read('ending').until_finished('rest', 60).read('over'),
    'behind a delay': alone('finish-delayed').step(25).read('before').step(11).read('after').until_finished('rest', 90).read('over'),
    'finish at once': finish().finish(0).step().read('over'),
    'stop': finish().stop().step().read('over'),
    'stop while it finishes': finish().finish(1).step(5).stop().step().read('over'),
    'launch': Scene('finish/finish-launch.lfxp', names='finish/finish.txt').step(90).read('flight').signal('hit').until_finished('rest', 60).read('over')}


def tells(read: Read, role: str, side: float, seconds: float | None, progress: float, when: str) -> None:
    """Every particle of the role reads the same: not finishing (None), or finishing for so long."""
    particles = (read.cpu if side < 0 else read.gpu)[role].values()
    wanted = (side + (seconds is not None), seconds or 0, progress)
    must(bool(particles), f'{when}: {role} has particles')
    for one in particles:
        must(max(abs(a - b) for a, b in zip(one.position, wanted)) < 1e-3, f'{when}: {role} {one.id} reads {one.position}, not {wanted}')


def over(record: Record, heard: list[str], when: str) -> None:
    must(not record['over'].playing and record['over'].heard == heard, f'{when}: playing {record["over"].playing}, the game heard {record["over"].heard}, not {heard}')


def check(records: dict[str, Record]) -> None:
    waits = records['waits']
    # A second Finish with a time shortens the wait, and Progress with it: 0.5 s are gone, 1 s is left.
    for name, seconds, progress in (('before', None, 0), ('half', .5, .25), ('shorter', .7, .7 / 1.5), ('late', 88 * STEP, 88 * STEP / 1.5)):
        must(waits[name].playing, f'{name}: Finish waits for the particles')
        tells(waits[name], 'finish.cpu', CPU, seconds, progress, name)
        tells(waits[name], 'gpu', GPU, seconds, progress, name)
    must(1 <= waits.frames['rest'] <= 4, f'the effect is over 90 steps after Finish, not {88 + waits.frames["rest"]}')
    over(waits, ['ownerEnded', 'finished'], 'Finish')

    must(records['forever'].frames['rest'] <= 1, f'Finish without a time does not wait for particles that live for ever: {records["forever"].frames["rest"]}')
    over(records['forever'], ['finished'], 'Finish, for ever')
    timed = records['forever, 0.5 s']
    tells(timed['ten'], 'gpu', GPU, 10 * STEP, 20 * STEP, 'for ever, 0.5 s')
    must(29 <= 10 + timed.frames['rest'] <= 31, f'Finish(0.5) lets them live 30 steps, not {10 + timed.frames["rest"]}')
    over(timed, ['finished'], 'Finish(0.5), for ever')

    ending = records['by itself']
    must(len(ending['ending'].gpu['gpu']) == 16, f'{len(ending["ending"].gpu["gpu"])} of 16 particles live while the effect ends')
    for one in ending['ending'].gpu['gpu'].values():
        must(one.position[0] > GPU + .5 and one.position[1] > .2 and one.position[2] > .4, f'an effect that ends by itself tells it too: {one.position}')
    must(30 <= 20 + ending.frames['rest'] <= 33, f'it waits for the 0.5 s of its particles: {20 + ending.frames["rest"]} steps')
    over(ending, ['finished'], 'by itself')

    delayed = records['behind a delay']
    counts = [len(delayed[name].gpu['gpu']) for name in ('before', 'after')]
    must(counts == [0, 16], f'the burst comes after the delay: {counts}')
    must(60 <= 36 + delayed.frames['rest'] <= 64, f'the delay holds the effect, then the particles do: {36 + delayed.frames["rest"]} steps')
    over(delayed, ['finished'], 'behind a delay')

    over(records['finish at once'], ['ownerEnded', 'finished'], 'Finish(0)')
    over(records['stop'], [], 'Stop')
    over(records['stop while it finishes'], ['ownerEnded'], 'Stop during a Finish')

    launch = records['launch']
    must(launch['flight'].playing and launch['flight'].heard == [], f'the flight goes on until the Signal: {launch["flight"].heard}')
    must(29 <= launch.frames['rest'] <= 33, f'the explosion of 0.5 s plays, then the effect ends: {launch.frames["rest"]} steps')
    over(launch, ['finished'], 'launch')

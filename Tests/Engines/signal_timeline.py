"""The keys of a Signal timeline fire at their times, and not after Stop; the game can still send the same Signal.

Timeline answers its key and the Signal 'trigger' with 'echo'; a key that is only for the preview does not fire. In ScopedTimeline each key starts
an instance, and the effect is over with the last one."""
from liberatools.engine_tests import LIMITED, Record, Scene, must

STEP = 1 / 8
timeline = Scene('timeline/Timeline.lfxp', also=LIMITED).step(1, seconds=0).read('start').step(9, seconds=STEP).read('played')
timeline.signal('trigger').step(1, seconds=STEP).read('asked').stop().step(9, seconds=STEP).read('stopped')
SCENES = {'timeline': timeline, 'groups': Scene('timeline/ScopedTimeline.lfxp', also=LIMITED).step(1, seconds=0).until_finished('first', 200).restart().until_finished('again', 200)}


def check(records: dict[str, Record]) -> None:
    heard = {when: records['timeline'][when].heard for when in ('start', 'played', 'asked', 'stopped')}
    must(heard == {'start': [], 'played': ['echo'], 'asked': ['echo'] * 2, 'stopped': ['echo'] * 2}, f'the timeline: {heard}')
    frames = records['groups'].frames
    must(all(abs(count - 60) <= 1 for count in frames.values()), f'the effect with groups is over with its last key, after 60 frames, but it was after {frames}')

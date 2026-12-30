"""One test for every engine (#602, docs/design/engine-tests.md). A test is a Python file in Tests/Engines: what is played (a scene)
and what must be true of it (check). An engine only plays the scenes and writes down what it read; nothing is judged there.

A scene is made with Scene: which effect, then steps, reads and calls in their order. Record is what one renderer of one engine
wrote for one scene. All numbers, of a scene and of a record, are in the axes and metres of the effect, so every engine must read the
same ones; a player turns its owner into the axes of its engine."""
import dataclasses
import importlib.util
import json
import math
import re
import traceback
from pathlib import Path

VERSION = 1


class Wrong(Exception):
    """What must be true is not."""


def must(condition: bool, text: str) -> None:
    if not condition:
        raise Wrong(text)


# --- What is played ------------------------------------------------------------------------------------------------------
class Scene:
    def __init__(self, effect: str, manual_root: bool = False, position: tuple = (0, 0, 0), gpu: dict[str, int] | None = None, cpu: tuple = (), names: str = ''):
        """effect: below the fixtures, with a .txt of '<role> <node id>' lines beside it (names of the systems; not needed for GPU systems
        alone). cpu: the roles of the CPU systems that are read. gpu: role -> capacity of the GPU systems that are read; with 0, or one that
        several have, they are taken in the order of the engine. manual_root: the root does not end by itself. names: another text file; a
        line of one word is the node of the role 'node'."""
        self.effect, self.manual_root, self.position, self.gpu, self.cpu = effect, manual_root, list(position), gpu or {}, list(cpu)
        self.names = names or re.sub(r'\.lfxp$', '.txt', effect)
        self.steps: list[dict] = []

    def step(self, frames: int = 1, move: tuple | None = None, turn: float = 0, about: tuple = (1, 1, 1)) -> 'Scene':
        """frames of 1/60 s. Before each the owner goes move (in its own axes) and turns by so many degrees."""
        owner = {'move': list(move or (0, 0, 0)), 'turn': turn, 'about': list(about)} if move or turn else {}
        self.steps.append({'what': 'step', 'frames': frames, **owner})
        return self

    def read(self, name: str, only_ids: bool = False) -> 'Scene':
        """Every living particle of the systems. only_ids: who lives, without a value, for a read in each of many frames."""
        self.steps.append({'what': 'read', 'name': name, 'onlyIds': only_ids})
        return self

    def finish(self, seconds: float = -1) -> 'Scene':
        """Without a time it waits for the longest life."""
        self.steps.append({'what': 'finish', 'seconds': seconds})
        return self

    def stop(self) -> 'Scene':
        self.steps.append({'what': 'stop'})
        return self

    def signal(self, name: str) -> 'Scene':
        """The game sends an Input Signal to the effect."""
        self.steps.append({'what': 'signal', 'name': name})
        return self

    def until_finished(self, name: str, most: int) -> 'Scene':
        """Steps until the effect is over; Record.frames[name] has the number."""
        self.steps.append({'what': 'untilFinished', 'name': name, 'frames': most})
        return self

    def as_json(self, name: str) -> dict:
        return {'name': name, 'effect': self.effect, 'names': self.names, 'manualRoot': self.manual_root, 'position': self.position,
                'cpu': self.cpu, 'gpu': [{'role': role, 'capacity': size} for role, size in self.gpu.items()], 'steps': self.steps}


# --- What an engine wrote --------------------------------------------------------------------------------------------------
@dataclasses.dataclass(frozen=True)
class Particle:
    id: int
    position: tuple[float, float, float]
    color: tuple[float, float, float, float]
    size: tuple[float, float]
    velocity: tuple[float, float, float]   # of a GPU particle only


@dataclasses.dataclass(frozen=True)
class Births:
    """Of a GPU system that is born from events: what the GPU itself has counted."""
    births: int
    events: int
    dropped: int


class Read:
    def __init__(self, raw: dict):
        self.playing: bool = raw['playing']   # an effect that is over has no particles to read
        self.heard: list[str] = raw['heard']   # the names of the Signals that the effect itself has sent to the game so far
        self.births: dict[str, Births] = {role: Births(*numbers) for role, numbers in raw['births'].items()}
        self.cpu = {role: self._particles(rows) for role, rows in raw['cpu'].items()}
        self.gpu = {role: self._particles(rows) for role, rows in raw['gpu'].items()}

    @staticmethod
    def _particles(rows: list[list[float]]) -> dict[int, Particle]:
        found = {int(row[0]): Particle(int(row[0]), tuple(row[1:4]), tuple(row[4:8]), tuple(row[8:10]), tuple(row[10:13])) for row in rows}
        must(len(found) == len(rows), f'a particle ID stands twice among {len(rows)} particles')
        return found

    def same_living(self, cpu: str, gpu: str, where: str = '') -> dict[int, tuple[Particle, Particle]]:
        """The living particles of both sides, which must be the same ones."""
        one, other = self.cpu[cpu], self.gpu[gpu]
        must(one.keys() == other.keys(), f'{where}{cpu} and {gpu}: only on the CPU {sorted(one.keys() - other.keys())[:8]}, only on the GPU {sorted(other.keys() - one.keys())[:8]}')
        return {key: (one[key], other[key]) for key in one}


class Record:
    def __init__(self, raw: dict):
        self.error: str = raw.get('error', '')
        self.reads = {name: Read(read) for name, read in raw.get('reads', {}).items()}
        self.frames: dict[str, int] = raw.get('frames', {})

    def __getitem__(self, name: str) -> Read:
        must(name in self.reads, f"the engine did not read '{name}'")
        return self.reads[name]


def distance(a: tuple, b: tuple) -> float:
    return math.dist(a[:3], b[:3])


# --- The tests ------------------------------------------------------------------------------------------------------------
APART = 2e-3


@dataclasses.dataclass
class Test:
    name: str
    question: str
    scenes: dict[str, Scene]
    check: object
    without: dict[str, str]   # engine or engine.renderer -> why it is not asked there
    apart: float = APART   # what two engines may be apart; None: they are not compared


def load(folder: Path) -> list[Test]:
    found = []
    for file in sorted(folder.glob('*.py')):
        spec = importlib.util.spec_from_file_location(f'engine_test_{file.stem}', file)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        question = (module.__doc__ or '').strip().split('\n')[0]
        if not question or not module.SCENES:
            raise ValueError(f'{file.name}: a test needs its question in the first line of its text, and SCENES')
        found.append(Test(file.stem, question, module.SCENES, module.check, getattr(module, 'WITHOUT', {}), getattr(module, 'APART', APART)))
    return found


def write_scenes(tests: list[Test], file: Path) -> None:
    file.parent.mkdir(parents=True, exist_ok=True)
    scenes = [scene.as_json(f'{test.name}.{name}') for test in tests for name, scene in test.scenes.items()]
    file.write_text(json.dumps({'version': VERSION, 'scenes': scenes}, indent=1), encoding='utf-8')


def engines_apart(test: Test, folder: Path, columns: list[str]) -> list[str]:
    """Where a renderer read something else than the first one: another particle, or a value more than APART (or the test's APART) away.
    Only of the renderers whose own answer is right."""
    wrong = []
    first = columns[0] if columns else ''
    for name in test.scenes:
        reads = {column: json.loads((folder / column / f'{test.name}.{name}.json').read_text(encoding='utf-8'))['reads'] for column in columns}
        for column in columns[1:]:
            if test.apart is not None and (found := _apart(reads[first], reads[column], test.apart)):
                wrong.append(f'{test.name} in {column}: scene {name}: {found} in {first}')
    return wrong


def _apart(one: dict, other: dict, most: float) -> str:
    for when, read in one.items():
        for side in ('cpu', 'gpu'):
            for role, rows in read[side].items():
                mine, theirs = ({int(row[0]): row[1:] for row in found[side][role]} for found in (read, other[when]))
                if mine.keys() != theirs.keys():
                    return f'{when}, {role}: particles {sorted(theirs)[:8]} live, not {sorted(mine)[:8]} as'
                for key, values in mine.items():
                    if any(abs(a - b) > most for a, b in zip(values, theirs[key])):
                        return f'{when}, {role}: particle {key} is {[round(value, 5) for value in theirs[key]]}, not {[round(value, 5) for value in values]} as'
    return ''


def judge(test: Test, column: str, folder: Path) -> tuple[str, str]:
    """PASS, FAIL or NONE (not asked, with the reason), and what is wrong."""
    engine = column.split('.')[0]
    if why := test.without.get(column) or test.without.get(engine):
        return 'NONE', why
    records = {}
    try:
        for name in test.scenes:
            file = folder / f'{test.name}.{name}.json'
            must(file.is_file(), f'scene {name}: the engine wrote no record')
            records[name] = Record(json.loads(file.read_text(encoding='utf-8')))
            must(not records[name].error, f'scene {name}: {records[name].error}')
        test.check(records)
    except Wrong as error:
        return 'FAIL', str(error)
    except Exception:   # a record without a value that check asks for, or a mistake in check
        return 'FAIL', traceback.format_exc(limit=-2).strip()
    return 'PASS', ''


# --- For the runners of the engines ---------------------------------------------------------------------------------------
SCENES = 'scenes.json'


def prepare(repository: Path, output: Path) -> None:
    """The scenes for a player, in the folder that it writes its records into (<engine>.<renderer>/ below it)."""
    write_scenes(load(repository / 'Tests/Engines'), output / SCENES)


def wrong_answers(repository: Path, output: Path) -> list[str]:
    """What is wrong with the records of one player's run."""
    columns = sorted(folder.name for folder in output.iterdir() if folder.is_dir()) if output.is_dir() else []
    if not columns:
        return [f'the player of the shared tests wrote nothing into {output}']
    judged = [(test.name, column, *judge(test, column, output / column)) for test in load(repository / 'Tests/Engines') for column in columns]
    return [f'{name} in {column}: {text}' for name, column, result, text in judged if result == 'FAIL']

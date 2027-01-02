"""One test for every engine (#602, docs/design/engine-tests.md). A test is a Python file in Tests/Engines: what is played (a scene)
and what must be true of it (check). An engine only plays the scenes and writes down what it read; nothing is judged there.

A scene is made with Scene: which effect, then steps, reads and calls in their order. Record is what one renderer of one engine
wrote for one scene. All numbers, of a scene and of a record, are in the axes and metres of the effect, so every engine must read the
same ones; a player turns its owner into the axes of its engine."""
import base64
import dataclasses
import importlib.util
import json
import math
import os
import re
import struct
import traceback
import uuid
from pathlib import Path

VERSION = 15


class Wrong(Exception):
    """What must be true is not."""


def must(condition: bool, text: str) -> None:
    if not condition:
        raise Wrong(text)


# --- What is played ------------------------------------------------------------------------------------------------------
def cell(file: str, row: int | str, column: int = 0) -> str:
    """The node id in this word of a text file of the fixtures, for one that has no line '<role> <node id>', or under this name of a .json file."""
    return f'{file}|{row}|{column}'


class Effect:
    """One effect of a scene, on an owner of its own."""
    def __init__(self, effect: str, manual_root: bool = False, position: tuple = (0, 0, 0), gpu: dict[str, int] | None = None,
                 cpu: tuple | dict[str, str] = (), names: str = '', interpolate: bool | None = None, values: tuple = (),
                 nodes: dict[str, str] | None = None, turn: float = 0, about: tuple = (0, 1, 0), scale: tuple = (1, 1, 1),
                 plays: bool = True, published: tuple = (), instances: dict[str, tuple[str, tuple]] | None = None,
                 textures: dict[str, tuple] | None = None, rows: str = 'top', mips: bool = False, painted: bool = False, numbers: bool = False, streamed: bool = False, spline: tuple = (), fluids: bool = False, topologies: tuple = (),
                 meshes: dict[str, str] | None = None, depth: bool = False, orthographic: bool = False, compute: bool | None = None,
                 colored: tuple = (), glowing: tuple = (), halved: tuple = (), lit: tuple = (), particle: tuple = (), profile: str = '', when_finished: str = '', shows_to: str = ''):
        """effect: below the fixtures, with a .txt of '<role> <node id>' lines beside it (names of the systems; not needed for GPU systems
        alone). cpu: the roles of the CPU systems that are read, or role -> cell(). gpu: role -> capacity of the GPU systems that are read;
        with 0, or one that several have, they are taken in the order of the engine. manual_root: the root does not end by itself. names:
        another text file; a line of one word is the node of the role 'node'. interpolate: Render Interpolation, else as the effect has it.
        values: the Properties whose numbers every read has. nodes: name -> cell() of nodes of the root whose value every read has. turn,
        about, scale: how the owner stands at first. plays: False: Scene.play starts it. published: the roles of the GPU systems whose published
        points every read has. instances: role -> (a file with the 16 bytes of a Spawnable Group, the Properties that every read has of its instances).
        textures: identity in the effect -> four colours (r, g, b, a) of a picture of 2 x 2 texels, or (texels in a row, all colours); the first row on top, or with rows='v0'
        where V is 0 in the engine (docs/site/engine-differences.md, Point Texture). mips: they have smaller copies, as an imported picture does. numbers: they are no colours but numbers of 8 bits, such as
        those of a normal map. streamed: a file of the project, each texel 128 x 128 large, of which Unreal and Unity have loaded
        only the small copies when the effect starts; for Godot it is mips. painted: the engine draws them into render textures, and these
        are given. spline: the points of a
        closed Bezier curve of the engine on the owner, each (point, the handle that leaves it); the other handle points the other way (Scene.spline). fluids:
        every read has the fluids that Fields read, and what else of the graphics card comes back to the CPU. meshes: identity in the effect -> 'cube',
        'cone' or 'plane', the shape of the engine, 1 m large, the cone with its tip up, the plane seen only from above; or 'bare': the cube without a material; or 'painted': two strips of the ground, x from
        -.5 to -.1 with the vertex colour (.25, 0, 0, 1) and from .1 to .5 with (.5, .25, .75, 1). colored: the identities of Engine
        Materials that get one of the engine without light, which shows its parameter Color. glowing: of those that get one for a decal, black and with a grey
        light of its own. halved: of those that get one for a decal that shows only the left half of its picture. lit: of those that get a
        white one of the engine that light falls on and that throws shadows where it may. particle: of those that get a white one with the engine's own shader for particles (Unity alone has one). depth: the Scene Depth shows the plane z = 0, seen from z = 5 against z. orthographic: this view has no
        perspective and is 8 m wide, and a step .5 m high fills the quarter of it where x and y are above 2. compute: whether the
        topologies of the CPU particles are made on the graphics card, else as the engine has it. topologies: the roles of the GPU systems whose joined lines, and whose
        particles as they are drawn, every read has. profile: the text of a platform profile (.lfxprofile) that the component or node brings.
        when_finished: 'hide': it goes out of sight when it is over, to be used again (When Finished). shows_to: the Render View that the
        game sets before Play: only cameras that draw it see the effect (Render View of the component or node)."""
        self.effect, self.manual_root, self.position, self.gpu = effect, manual_root, list(position), gpu or {}
        self.cpu = dict(cpu) if isinstance(cpu, dict) else {role: '' for role in cpu}
        self.names = names or re.sub(r'\.lfxp$', '.txt', effect)
        self.interpolate, self.values, self.nodes = interpolate, list(values), nodes or {}
        self.turn, self.about, self.scale = turn, list(about), list(scale)
        self.plays, self.published, self.instances = plays, list(published), instances or {}
        self.painted, self.numbers, self.streamed = painted, numbers, streamed
        self.textures, self.rows, self.mips, self.spline, self.fluids, self.topologies = textures or {}, rows, mips, spline, fluids, list(topologies)
        self.colored, self.glowing, self.halved, self.lit, self.particle = list(colored), list(glowing), list(halved), list(lit), list(particle)
        self.profile, self.when_finished, self.shows_to = profile, when_finished, shows_to
        self.orthographic = orthographic
        self.meshes, self.depth, self.compute = meshes or {}, depth, '' if compute is None else 'on' if compute else 'off'

    def as_json(self, fixtures: Path) -> dict:
        named = _names(fixtures / self.names)
        missing = [role for role, place in self.cpu.items() if not place and role not in named]
        if missing:
            raise ValueError(f'{fixtures / self.names} has no line for {missing}')
        if not (fixtures / self.effect).is_file():
            raise ValueError(f'no effect {fixtures / self.effect}')
        return {'effect': self.effect, 'manualRoot': self.manual_root, 'position': self.position, 'values': self.values,
                'plays': self.plays, 'published': self.published, 'fluids': self.fluids, 'topologies': self.topologies,
                'textures': [{'identity': identity, 'rows': self.rows, 'mips': self.mips, 'painted': self.painted, 'numbers': self.numbers, 'streamed': self.streamed, 'width': width, 'texels': [value for texel in texels for value in texel]}
                             for identity, (width, texels) in ((identity, given if len(given) == 2 else (2, given)) for identity, given in self.textures.items())],
                'depth': self.depth, 'orthographic': self.orthographic, 'compute': self.compute,
                'colored': self.colored, 'glowing': self.glowing, 'halved': self.halved, 'lit': self.lit, 'particle': self.particle,
                'profile': self.profile, 'whenFinished': self.when_finished, 'showsTo': self.shows_to,
                'meshes': [{'identity': identity, 'shape': shape} for identity, shape in self.meshes.items()],
                'spline': _knots(self.spline),
                'instances': [{'role': role, 'node': str(uuid.UUID(bytes=(fixtures / file).read_bytes())), 'values': list(names)}
                              for role, (file, names) in self.instances.items()],
                'turn': self.turn, 'about': self.about, 'scale': self.scale,
                'nodes': [{'role': name, 'node': _cell(fixtures, place)} for name, place in self.nodes.items()],
                'interpolate': '' if self.interpolate is None else 'on' if self.interpolate else 'off',
                'cpu': [{'role': role, 'node': _cell(fixtures, place) if place else named[role]} for role, place in self.cpu.items()],
                'gpu': [{'role': role, 'capacity': size, 'node': named.get(role, '')} for role, size in self.gpu.items()]}


def _knots(spline: tuple) -> list[dict]:
    """(place, handle) or (place, handle before it, handle after it), the handles from the place on."""
    return [{'point': list(knot[0]), 'before': [-value for value in knot[1]] if len(knot) == 2 else list(knot[1]), 'after': list(knot[-1])} for knot in spline]


def _names(file: Path) -> dict[str, str]:
    lines = [line.split() for line in file.read_text(encoding='utf-8').splitlines()] if file.is_file() else []
    return {('node' if len(words) == 1 else words[0]): words[-1] for words in lines if len(words) in (1, 2)}


def _cell(fixtures: Path, place: str) -> str:
    if '|' not in place:
        return (fixtures / place).read_text(encoding='utf-8')
    file, row, column = place.split('|')
    if file.endswith('.json'):
        return json.loads((fixtures / file).read_text(encoding='utf-8'))[row]
    return (fixtures / file).read_text(encoding='utf-8').splitlines()[int(row)].split()[int(column)]


@dataclasses.dataclass(frozen=True)
class View:
    """The camera of the pictures of a scene: a square of so many metres around at, seen without perspective unless there is a fov, black where nothing is, under a white sun
    that shines straight down, or along sun; (): there is none. ground: a black floor at y = 0, which decals fall on; white: a floor that light falls on, a
    matte white that a light of 1 shows as white. fog: the scene has a fog of the light (.5, 0, 0) that lets exp(-fog x metres) through.
    shadows: the sun throws them."""
    metres: float
    eye: tuple = (0, 10, 0)
    at: tuple = (0, 0, 0)
    up: tuple = (0, 0, 1)   # what is up in the picture
    ground: bool = False
    size: int = 320   # pixels
    sun: tuple = (0, -1, 0)
    white: bool = False
    shows: str = ''   # the Render View that the camera is tagged with; '': Game
    fov: float = 0   # degrees from the lowest to the highest pixel; 0: without perspective. What is more than 4 times metres in front of at may not be seen
    fog: float = 0
    shadows: bool = False

    def as_json(self) -> dict:
        return {name: list(value) if isinstance(value, tuple) else value for name, value in dataclasses.asdict(self).items()}


ENGINES = ('godot', 'unity', 'unreal')
RENDERERS = (
    'godot.forward_plus', 'godot.mobile', 'godot.gl_compatibility',
    'unity.builtin', 'unity.urp',
    'unreal.deferred', 'unreal.forward', 'unreal.mobile',
)
# Renderers without GPU particles and moving textures. They play only the scenes that name them in also.
LIMITED = ('godot.gl_compatibility', 'unreal.mobile')


def asks(scene: 'Scene', column: str) -> bool:
    return scene.only in ('', column.split('.')[0]) and (column not in LIMITED or column in scene.also) and (column != 'unity.urp' or scene.view is not None)


class Scene:
    """One effect (the arguments are those of Effect), or several that share a world: Scene(Effect(..), Effect(..)). In a step, of says which
    of them is meant."""
    def __init__(self, *effects, view: View | None = None, beside: View | None = None, also: tuple = (), only: str = '', **arguments):
        """view: for picture(). beside: a second camera that looks at the same world, as in a split screen; both draw each rendered step, and sun and
        ground are those of view. also: which of LIMITED must play it too. only: the engine whose Feature Levels the effect has."""
        self.view, self.beside, self.also, self.only = view, beside, also, only
        if beside and not view:
            raise ValueError('beside is the second camera, and there is no first one')
        if unknown := set(also) - set(LIMITED):
            raise ValueError(f'{unknown} is not in {LIMITED}')
        self.effects: list[Effect] = list(effects) if isinstance(effects[0], Effect) else [Effect(*effects, **arguments)]
        self.facts: dict[str, str] = {}
        roles = [role for effect in self.effects for role in (*effect.cpu, *effect.gpu)]
        if len(set(roles)) != len(roles):
            raise ValueError(f'a role stands twice in {roles}')
        self.shared: list[str] = []
        self.steps: list[dict] = []

    def _add(self, what: str, **values) -> 'Scene':
        if what == 'picture' and not self.view:
            raise ValueError('a picture needs the view of the scene')
        self.steps.append({'what': what, **values})
        return self

    def fact(self, name: str, place: str) -> 'Scene':
        """A word of the fixtures' text files that check needs (Record.facts[name]), such as what Core computed: place is a cell(), or a file for all of it."""
        self.facts[name] = place
        return self

    def step(self, frames: int = 1, move: tuple | None = None, turn: float = 0, about: tuple = (1, 1, 1), seconds: float = 1 / 60,
             rendered: bool = False, of: int = 0) -> 'Scene':
        """Frames of so many seconds; 0: the game stands still. Before each the owner goes move (in its own axes) and turns by so many degrees.
        rendered: the engine also gets a frame of its own for each, for what comes back from the GPU later."""
        owner = {'move': list(move or (0, 0, 0)), 'turn': turn, 'about': list(about)} if move or turn else {}
        return self._add('step', frames=frames, seconds=seconds, rendered=rendered, of=of, **owner)

    def read(self, name: str, only_ids: bool = False) -> 'Scene':
        """Every living particle of the systems. only_ids: who lives, without a value, for a read in each of many frames."""
        return self._add('read', name=name, onlyIds=only_ids)

    def place(self, position: tuple, turn: float = 0, about: tuple = (0, 1, 0), of: int = 0, scale: tuple | None = None) -> 'Scene':
        """The owner stands there from the next step on. scale: as it is, if None."""
        return self._add('place', position=list(position), turn=turn, about=list(about), of=of, scale=list(scale or ()))

    def report_jump(self, kind: int, of: int = 0) -> 'Scene':
        """The game says that what the owner does before the next step is a jump of this kind."""
        return self._add('reportJump', kind=kind, of=of)

    def report_discontinuity(self, before: tuple, after: tuple, kind: int, of: int = 0) -> 'Scene':
        """The game says from where to where the owner has jumped: (position, degrees, about) each."""
        ends = [{'position': list(position), 'turn': turn, 'about': list(about)} for position, turn, about in (before, after)]
        return self._add('reportDiscontinuity', ends=ends, kind=kind, of=of)

    def new_parent(self, position: tuple, turn: float = 0, about: tuple = (0, 1, 0), of: int = 0) -> 'Scene':
        """The effect hangs on another object, which stands there, and lies in its origin."""
        return self._add('newParent', position=list(position), turn=turn, about=list(about), of=of)

    def carry(self, of: int = 0) -> 'Scene':
        """What the effect hangs on is hung on yet another object, and everything stays where it is."""
        return self._add('carry', of=of)

    def publish(self, source: str, shared: str, points: list[tuple], how: str = 'local', position: tuple = (0, 0, 0),
                attributes: dict[str, list[tuple]] | None = None) -> 'Scene':
        """A Point Source of the engine at position publishes points (of the world) under a shared name. how: as 'local' points, as 'children'
        (an object for each), or as 'world' points. attributes: numbers for each point, in the axes and metres of the effect; the kind says
        how an engine turns them: Velocity, Normal, Rotation (degrees, then the axis), Radius, or a number as it is."""
        if shared not in self.shared:
            self.shared.append(shared)
        return self._add('publish', source=source, shared=shared, points=[{'numbers': list(point)} for point in points], how=how, position=list(position),
                         attributes=[{'name': name, 'rows': [{'numbers': list(row)} for row in rows]} for name, rows in (attributes or {}).items()])

    def move_source(self, source: str, position: tuple) -> 'Scene':
        return self._add('moveSource', source=source, position=list(position))

    def remove_source(self, source: str) -> 'Scene':
        return self._add('removeSource', source=source)

    def field_source(self, source: str, tags: tuple, position: tuple, radius: float, strength: float = 1, channels: tuple = (0, 0, 0, 0)) -> 'Scene':
        """A Sphere of the engine that effects collect as an external shape. move_source and remove_source take it too."""
        return self._add('fieldSource', source=source, tags=list(tags), position=list(position), radius=radius, strength=strength, channels=list(channels))

    def change_field(self, source: str, enabled: bool = True, ignored: int = -1, bone: tuple | None = None, lost: bool = False) -> 'Scene':
        """ignored: the effect that does not see it, or -1. bone: it is posed by a bone (Unreal: a socket) at this place, not by itself; lost: by one
        that does not exist."""
        return self._add('changeField', source=source, on=enabled, index=ignored, position=list(bone or (0, 0, 0)), kind=2 if lost else 1 if bone else 0)

    def receiver(self, name: str, tags: tuple, asks: list[tuple]) -> 'Scene':
        """An object of the engine that feels the published Fields. Read.felt[name] has what it feels at each of these places."""
        return self._add('receiver', source=name, tags=list(tags), points=[{'numbers': list(point)} for point in asks])

    def body(self, name: str, position: tuple, middle: tuple = (0, 0, 0), feels: tuple = ()) -> 'Scene':
        """A rigid body of the engine: a ball of 0.25 m and 5 kg that nothing slows down or pulls. Read.bodies[name] is its speed. Only steps that are
        rendered move it. middle: its centre of mass, from its position. feels: the tags of a Field Receiver on it, which pushes nothing;
        Read.felt[name] has the one thing that it felt last."""
        return self._add('body', source=name, position=list(position), scale=list(middle), tags=list(feels))

    def box(self, middle: tuple, size: tuple) -> 'Scene':
        """A solid box of the engine, which a camera sees."""
        return self._add('box', position=list(middle), scale=list(size))

    def physics_rate(self, steps: int) -> 'Scene':
        """The physics of the engine takes so many steps in a second, however many pictures there are. An engine whose physics goes with the pictures
        keeps its own."""
        return self._add('physicsRate', frames=steps)

    def hide(self, what: str = '', of: int = 0) -> 'Scene':
        """The game hides the 'owner' of the effect, or the component or node of the 'effect' itself; '': both are shown again."""
        return self._add('hide', how=what, of=of)

    def picture(self, name: str) -> 'Scene':
        """What the engine draws of this moment: Record.pictures[name], and Record.beside[name] of the second camera."""
        return self._add('picture', name=name)

    def look(self, view: View, beside: bool = False) -> 'Scene':
        """The camera, or the second one, looks from there from here on. Only eye, at, up and metres count."""
        return self._add('look', view=view.as_json(), on=beside)

    def change_scene(self) -> 'Scene':
        """The game goes to another scene. What the test holds goes with it, as what a game keeps."""
        return self._add('changeScene')

    def effect_camera(self, view: View, of: int = 0) -> 'Scene':
        """The game gives the effect a camera of its own, which draws nothing."""
        return self._add('effectCamera', view=view.as_json(), of=of)

    def other_camera(self, view: View) -> 'Scene':
        """The game shows another camera, which looks from there. The first one stays where it is. There are no pictures after it."""
        return self._add('otherCamera', view=view.as_json())

    def spline(self, knots: tuple, closed: bool = True, of: int = 0) -> 'Scene':
        """The spline of the engine on the owner gets these knots; if it has none yet, it gets one."""
        return self._add('spline', knots=_knots(knots), on=closed, of=of)

    def turn_sun(self, along: tuple) -> 'Scene':
        """The sun of the view shines along this direction from here on."""
        return self._add('sun', position=list(along))

    def water(self, name: str, kind: str) -> 'Scene':
        """The cells of the only fluid of this kind, 'Fluid 2D' or 'Fluid 3D': Record.water[name]."""
        return self._add('water', name=name, kind=kind, of=0)

    def camera(self, on: bool) -> 'Scene':
        """Whether the game has a camera; at first it has one, 20 m in front."""
        return self._add('camera', on=on)

    def finish(self, seconds: float = -1, of: int = 0) -> 'Scene':
        """Without a time it waits for the longest life."""
        return self._add('finish', seconds=seconds, of=of)

    def stop(self, of: int = 0) -> 'Scene':
        return self._add('stop', of=of)

    def restart(self, of: int = 0, answer: str = '') -> 'Scene':
        return self._add('restart', of=of, answer=answer)

    def pause(self, on: bool = True, of: int = 0) -> 'Scene':
        return self._add('pause', on=on, of=of)

    def time_scale(self, scale: float, of: int = 0) -> 'Scene':
        """How fast the time of the effect runs from here on; 0: it stands still, while the frames go on."""
        return self._add('timeScale', seconds=scale, of=of)

    def interpolate(self, on: bool, of: int = 0) -> 'Scene':
        """Render Interpolation from here on. Without it a read has the particles of the last step."""
        return self._add('interpolate', on=on, of=of)

    def play(self, of: int = 0, answer: str = '') -> 'Scene':
        return self._add('play', of=of, answer=answer)

    def give_meshes(self, meshes: dict[str, str], of: int = 0) -> 'Scene':
        """The game binds these meshes only now, while the effect plays: identity -> shape, as the meshes of Effect."""
        return self._add('giveMeshes', meshes=[{'identity': identity, 'shape': shape} for identity, shape in meshes.items()], of=of)

    def profile(self, text: str, of: int = 0) -> 'Scene':
        """The component or node brings this platform profile from the next start on, or none."""
        return self._add('profile', source=text, of=of)

    def take_out(self, out: bool = True, of: int = 0) -> 'Scene':
        """The game takes the component or node out of the scene, or puts it back: an object that is switched off, a component that is not
        registered, a node outside the tree."""
        return self._add('takeOut', on=out, of=of)

    def prepare(self, hosts: int, of: int = 0, answer: str = '') -> 'Scene':
        """The game prepares so many playbacks of the effect, as while it loads."""
        return self._add('prepare', frames=hosts, of=of, answer=answer)

    def unload(self, of: int = 0) -> 'Scene':
        """The game lets the effect's asset go: no component or node has it any more, and the engine frees it."""
        return self._add('unload', of=of)

    def count_pools(self, answer: str) -> 'Scene':
        """How many pools of prepared playbacks the game has; also those that an engine prepares by itself."""
        return self._add('countPools', answer=answer)

    def lose_package(self, of: int = 0) -> 'Scene':
        """The component or node has no package from here on."""
        return self._add('losePackage', of=of)

    def lose(self, count: int) -> 'Scene':
        """The graphics card loses the next so many grids of fluids that the CPU has asked for."""
        return self._add('lose', frames=count)

    # A call with an answer may be refused: Record.answers[answer] has OK, NOT_FOUND or another number of Core. Without one it must succeed.
    def signal(self, name: str, *numbers: float, of: int = 0, answer: str = '') -> 'Scene':
        """The game sends an Input Signal to the effect; numbers: its value."""
        return self._add('signal', name=name, numbers=list(numbers), of=of, answer=answer)

    def signal_at(self, name: str, place: tuple, of: int = 0, answer: str = '') -> 'Scene':
        """A Signal whose value is a place of the world, sent as a game does: with the vector of the engine, in its axes and units."""
        return self._add('signalAt', name=name, position=list(place), of=of, answer=answer)

    def set(self, name: str, *numbers: float, of: int = 0, answer: str = '') -> 'Scene':
        """The game sets a Property."""
        return self._add('set', name=name, numbers=list(numbers), of=of, answer=answer)

    def set_place(self, name: str, place: tuple, kind: str = '', of: int = 0) -> 'Scene':
        """The game sets a Property with the vector of the engine, in its axes and units. Without a kind it is a World Position, which says itself
        what it is; 'place' and 'direction' say it for a plain Vector3."""
        return self._add('setPlace', name=name, position=list(place), how=kind, of=of)

    def clear(self, name: str = '', of: int = 0, answer: str = '') -> 'Scene':
        """The Property has the value of the effect again; without a name all of them have."""
        return self._add('clear', name=name, of=of, answer=answer)

    def set_initial(self, name: str, *numbers: float, of: int = 0, answer: str = '') -> 'Scene':
        """What the component or node gives the Property to start with."""
        return self._add('setInitial', name=name, numbers=list(numbers), of=of, answer=answer)

    def clear_initial(self, name: str, of: int = 0, answer: str = '') -> 'Scene':
        return self._add('clearInitial', name=name, of=of, answer=answer)

    def set_instance(self, role: str, index: int, name: str, *numbers: float, answer: str = '') -> 'Scene':
        """The Property of one living instance, in the order of their ids; index -1: an instance that is not there."""
        return self._add('setInstance', role=role, index=index, name=name, numbers=list(numbers), answer=answer)

    def tier(self, tier: int) -> 'Scene':
        """The quality tier of the game, 0 (Low) and up. The scene that comes next has the engine's own again."""
        return self._add('tier', tier=tier)

    def until_finished(self, name: str, most: int) -> 'Scene':
        """Steps until the effect is over; Record.frames[name] has the number."""
        return self._add('untilFinished', name=name, frames=most, of=0)

    def _without_profiles(self) -> list[dict]:
        """The profile that an effect brings is the one of the game, also after the effect is gone: each takes its own away, and the next scene has none."""
        brought = {index for index, effect in enumerate(self.effects) if effect.profile} | {step['of'] for step in self.steps if step['what'] == 'profile'}
        return [{'what': what, 'of': of, 'source': '', 'answer': ''} for of in sorted(brought) for what in ('stop', 'profile', 'play')]

    def as_json(self, name: str, fixtures: Path) -> dict:
        try:
            return {'name': name, 'also': self.also, 'only': self.only, 'view': (self.view or View(0)).as_json(), 'beside': (self.beside or View(0)).as_json(), 'shared': self.shared, 'effects': [effect.as_json(fixtures) for effect in self.effects], 'steps': self.steps + self._without_profiles(),
                    'facts': {fact: _cell(fixtures, place) for fact, place in self.facts.items()}}
        except (ValueError, OSError, IndexError) as error:
            return {'name': name, 'wrong': str(error), 'effects': [], 'steps': []}   # the record of this scene has it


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


OK, NOT_FOUND, WRONG_TYPE = 0, 8, 11   # the numbers of Core's results


@dataclasses.dataclass(frozen=True)
class Signal:
    name: str
    values: tuple[float, ...]


class Published:
    """The points that a GPU system has published in one frame, or the lines that join them, beside what Core makes of the same particles. Every
    point is a list of columns: Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4, then 4 for each attribute."""
    def __init__(self, raw: dict):
        self.events: int = raw['events']
        self.capacity: int = raw['points']
        self.queued: int = raw['queued']   # how often the CPU has asked for them, and got them
        self.handed_over: int = raw['handedOver']
        self.joined: bool = raw['joined']   # lines
        words, reference = (base64.b64decode(raw[side]) for side in ('region', 'reference'))
        what = f'events {self.events}, {"lines" if self.joined else "points"}'
        must(len(words) == len(reference), f'{what}: the region has {len(words) // 4} words, that of Core {len(reference) // 4}')
        header, core = (struct.unpack_from('<2If5I', side) for side in (words, reference))
        must(header[:2] + header[3:] == core[:2] + core[3:] and abs(header[2] - core[2]) <= 1e-5 * max(1, abs(core[2])), f'{what}: the header is {header}, that of Core {core}')
        self.lines: int = header[1]
        self.length: float = header[2]
        self.points, wanted = self._points(words), self._points(reference)
        for index, (mine, other) in enumerate(zip(self.points, wanted)):
            for column, (a, b) in enumerate(zip(sum(mine, ()), sum(other, ()))):
                must(abs(a - b) <= 1e-5 * max(1, abs(b)), f'{what}: number {column} of point {index} is {a}, that of Core {b}')
        if self.joined and len(words) > 32:   # behind the points: the ends of each line, then where along the whole it lies
            start = (8 + 18 * self.capacity) * 4
            middle = start + 3 * raw['primitives'] * 4
            must(words[start:middle] == reference[start:middle], f'{what}: the lines join the points that Core joins')
            for index, (a, b) in enumerate(zip(struct.iter_unpack('<f', words[middle:]), struct.iter_unpack('<f', reference[middle:]))):
                must(abs(a[0] - b[0]) <= 1e-5 * max(1, abs(b[0])), f'{what}: number {index} of the table is {a[0]}, that of Core {b[0]}')

    def _points(self, words: bytes) -> list[list[tuple[float, ...]]]:
        written = struct.unpack_from('<I', words)[0]
        if not written:
            return []
        widths = [3, 3, 4, 2, 2, 4]
        if not self.joined:
            widths += [4] * (((len(words) // 4 - 8) // self.capacity - sum(widths)) // 4)
        points, start = [[] for _ in range(written)], 8
        for width in widths:
            for index, point in enumerate(points):
                point.append(struct.unpack_from(f'<{width}f', words, (start + index * width) * 4))
            start += width * self.capacity
        return points


@dataclasses.dataclass(frozen=True)
class Fluid:
    """A fluid, or a Flow Map, that Fields read."""
    kind: str   # Fluid 2D or Fluid 3D
    grids: int   # made on the GPU
    deliveries: int   # come back to the CPU
    speed: float   # of the fastest cell of the last one, m/s
    texture: int   # of a Flow Map: the same number for the same picture on the graphics card


class Water:
    """The cells of a fluid."""
    def __init__(self, words: bytes):
        self.width, self.height, self.depth = struct.unpack_from('<3i', words)
        self.cells = list(struct.iter_unpack('<3f', words[12:]))   # which part of it is water, and its speed along x and y
        must(len(self.cells) == self.width * self.height * self.depth, f'{len(self.cells)} cells, not {self.width} x {self.height} x {self.depth}')


class Topology:
    """The line that a GPU system joins its particles to."""
    def __init__(self, raw: dict):
        self.points, self.segments, self.vertices, self.instances = (raw['counters'][index] for index in (0, 1, 4, 5))
        self.drawn: bool = raw['drawn'] == raw['counters']   # the drawing gets the same numbers
        rows = list(struct.iter_unpack('<4f4f2f2I', base64.b64decode(raw['points'])))
        self.places = [row[:3] for row in rows]   # in the world of the effect
        self.widths = [row[3] for row in rows]
        self.along = [row[8] for row in rows]
        self.spares = [row[9] for row in rows]   # a side direction that is packed into 2 to 4, or 0
        self.firsts = [row[10] & 0x7fffffff for row in rows]
        self.closed = [bool(row[10] >> 31) for row in rows]
        self.lasts = [row[11] for row in rows]


@dataclasses.dataclass(frozen=True)
class State:
    playing: bool   # an effect that is over has no particles to read
    error: str   # what the plugin tells the game
    time: float   # of the effect, in seconds
    blend: float   # how far the picture is from the step before the last (0) to the last one (1)
    together: int   # so many effects were stepped in one go
    values: dict[str, list[float]]
    nodes: dict[str, list[float]]
    particles: int   # on the CPU, as the statistics count them
    drawn: int   # how much the CPU has given to the engine to draw; each engine counts in its own unit
    draws: int   # of its CPU particles, now: a draw that several share is one
    unborn: int   # GPU particles that an event asked for and that had no room, as the statistics tell the game
    fluids: list[Fluid]
    points: list[int]   # with fluids=True: how often each system whose particles or cells World Fields collect has sent them to the CPU
    gathers: list[int]   # the same of each Particle Field
    simulated: list[float]   # the seconds that each fluid has simulated
    ribbons: tuple[float, ...]   # with compute: the numbers of all vertices of the ribbons that a topology joins
    joined: tuple[int, int]   # with compute: how often a topology was made on the graphics card, and on the CPU


@dataclasses.dataclass(frozen=True)
class Felt:
    """What a receiver of the engine feels of the published Fields."""
    count: int
    influence: float
    force: tuple[float, float, float]


@dataclasses.dataclass(frozen=True)
class Shared:
    """What the world knows of a shared name."""
    publishers: int
    points: int
    readers: int


class Read:
    def __init__(self, raw: dict):
        self.effects = [State(**{**effect, 'fluids': [Fluid(**fluid) for fluid in effect['fluids']], 'joined': tuple(effect['joined']),
                                 'ribbons': struct.unpack(f'<{len(words) // 4}f', words)}) for effect in raw['effects'] for words in [base64.b64decode(effect['ribbons'])]]
        self.playing: bool = self.effects[0].playing
        self.shared = {name: Shared(*numbers) for name, numbers in raw['shared'].items()}
        self.dangling: list[str] = raw['dangling']   # shared names that an effect reads and nobody publishes
        self.heard: list[str] = raw['heard']   # the names of the Signals that the effect itself has sent to the game so far
        self.signals = [Signal(name, tuple(values)) for name, *values in raw['signals']]   # the same with their values
        self.instances: dict[str, list[dict[str, list[float]]]] = raw['instances']
        self.published = {role: [Published(item) for item in items] for role, items in raw['published'].items()}
        self.topologies = {role: [Topology(item) for item in items] for role, items in raw['topologies'].items()}
        self.blended = {role: [tuple(place) for place in places] for role, places in raw['blended'].items()}   # with Render Interpolation: where the particles are drawn
        self.felt = {name: [Felt(count, influence, tuple(force)) for count, influence, *force in rows] for name, rows in raw['felt'].items()}
        self.pushes: int = raw['pushes']   # so many forces the published Fields gave to the physics of the engine in the last frame
        self.bodies: dict[str, tuple[float, float, float]] = {name: tuple(speed) for name, speed in raw.get('bodies', {}).items()}   # metres in a second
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


class Picture:
    """What an engine has drawn, as a screen shows it. Places are those of the scene, in metres; a colour is (red, green, blue), 0 to 1."""
    def __init__(self, view: View, texels: bytes):
        must(len(texels) == view.size * view.size * 3, f'a picture of {view.size} x {view.size} pixels has {len(texels)} bytes')
        self.view, self.texels, self.size = view, texels, view.size
        ahead = [a - b for a, b in zip(view.at, view.eye)]
        self.ahead = _unit(ahead)
        self.right = _unit(_cross(view.up, ahead))
        self.up = _unit(_cross(ahead, self.right))

    def pixel(self, x: int, y: int) -> tuple[float, float, float]:
        """From the left and from the top; outside it is that of the edge."""
        first = (min(max(y, 0), self.size - 1) * self.size + min(max(x, 0), self.size - 1)) * 3
        return tuple(value / 255 for value in self.texels[first:first + 3])

    def where(self, place: tuple) -> tuple[float, float]:
        """The pixels from the left and from the top of a place."""
        off = [a - b for a, b in zip(place, self.view.eye if self.view.fov else self.view.at)]
        scale = self.size / (2 * math.tan(math.radians(self.view.fov / 2)) * _dot(off, self.ahead) if self.view.fov else self.view.metres)
        return self.size / 2 + scale * _dot(off, self.right), self.size / 2 - scale * _dot(off, self.up)

    def ray(self, x: float, y: float) -> tuple[list[float], list[float]]:
        """Where the light of a pixel (its middle is .5) comes along: a place, and the way from the camera, 1 m long."""
        side, height = x - self.size / 2, self.size / 2 - y
        if not self.view.fov:
            scale = self.view.metres / self.size
            return [a + scale * (side * r + height * u) for a, r, u in zip(self.view.eye, self.right, self.up)], self.ahead
        scale = 2 * math.tan(math.radians(self.view.fov / 2)) / self.size
        return list(self.view.eye), _unit([a + scale * (side * r + height * u) for a, r, u in zip(self.ahead, self.right, self.up)])

    def at(self, place: tuple) -> tuple[float, float, float]:
        x, y = self.where(place)
        return self.pixel(int(x), int(y))

    def name(self, place: tuple) -> str:
        """black, red, green, blue or mixed."""
        color = self.at(place)
        top = max(color)
        if top < .1:
            return 'black'
        return 'mixed' if sum(color) - top > .5 * top else ('red', 'green', 'blue')[color.index(top)]

    def drawn(self, place: tuple, metres: float) -> float:
        """Which part of the square of so many metres around a place is not black."""
        x, y = (int(value) for value in self.where(place))
        half = int(metres / 2 * self.size / self.view.metres)
        lit = sum(max(self.pixel(u, v)) > .1 for v in range(y - half, y + half) for u in range(x - half, x + half))
        return lit / (4 * half * half)

    def bright(self) -> list[float]:
        """The largest channel of every pixel, row by row."""
        return [max(self.texels[first:first + 3]) / 255 for first in range(0, len(self.texels), 3)]


def _cross(a, b) -> list[float]:
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def _dot(a, b) -> float:
    return sum(x * y for x, y in zip(a, b))


def _unit(a) -> list[float]:
    return [value / math.hypot(*a) for value in a]


class Record:
    def __init__(self, raw: dict, column: str = ''):
        self.engine = column.split('.')[0]   # godot, unity or unreal: only for when something reaches the CPU, which each decides itself
        self.column = column   # with the renderer: only for a limit of that renderer that the docs name
        self.gpu_parts = column not in LIMITED
        self.pictures: dict[str, Picture] = {}
        self.beside: dict[str, Picture] = {}   # of the second camera
        self.water: dict[str, Water] = {}
        self.told: list[str] = raw.get('told', [])   # the warnings and errors of the plugin in the log of the engine
        self.errors: list[str] = raw.get('errors', [])   # what the error event of the effects has said
        self.error: str = raw.get('error', '')
        self.reads = {name: Read(read) for name, read in raw.get('reads', {}).items()}
        self.frames: dict[str, int] = raw.get('frames', {})
        self.answers: dict[str, int] = raw.get('answers', {})
        self.facts: dict[str, str] = {}

    def __getitem__(self, name: str) -> Read:
        must(name in self.reads, f"the engine did not read '{name}'")
        return self.reads[name]


def distance(a: tuple, b: tuple) -> float:
    return math.dist(a[:3], b[:3])


def turned(v: tuple, degrees: float, about: tuple) -> tuple:
    """v, turned about an axis as the owner of a scene is."""
    size = math.hypot(*about)
    k = [value / size for value in about]
    cos, sin = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    cross = (k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0])
    along = sum(a * b for a, b in zip(k, v)) * (1 - cos)
    return tuple(v[i] * cos + cross[i] * sin + k[i] * along for i in range(3))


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
    """All of them, or only those that LIBERAFX_ENGINE_TESTS names, with commas between them, while one is written."""
    found, only = [], os.environ.get('LIBERAFX_ENGINE_TESTS', '')
    names = only.split(',') if only else [file.stem for file in folder.glob('*.py')]
    for file in sorted(folder / f'{name}.py' for name in names):
        spec = importlib.util.spec_from_file_location(f'engine_test_{file.stem}', file)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        question = (module.__doc__ or '').strip().split('\n')[0]
        if not question or not module.SCENES:
            raise ValueError(f'{file.name}: a test needs its question in the first line of its text, and SCENES')
        for name, scene in module.SCENES.items():
            for word in (name, *(step['name'] for step in scene.steps if step['what'] in ('picture', 'water'))):
                if set(word) & set('<>:"/\\|?*'):
                    raise ValueError(f'{file.name}: the scene or picture {word!r} gives its name to a file')
        found.append(Test(file.stem, question, module.SCENES, module.check, getattr(module, 'WITHOUT', {}), getattr(module, 'APART', APART)))
    return found


def write_scenes(tests: list[Test], file: Path, fixtures: Path) -> None:
    file.parent.mkdir(parents=True, exist_ok=True)
    scenes = [scene.as_json(f'{test.name}.{name}', fixtures) for test in tests for name, scene in test.scenes.items()]
    file.write_text(json.dumps({'version': VERSION, 'scenes': scenes}, indent=1), encoding='utf-8')


def engines_apart(test: Test, folder: Path, columns: list[str]) -> list[str]:
    """Where a renderer read something else than the first one: another particle, or a value more than APART (or the test's APART) away.
    Only of the renderers whose own answer is right."""
    wrong = []
    for name, scene in test.scenes.items():
        asked = [column for column in columns if asks(scene, column)]
        first = asked[0] if asked else ''
        reads = {column: json.loads((folder / column / f'{test.name}.{name}.json').read_text(encoding='utf-8'))['reads'] for column in asked}
        for column in asked[1:]:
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


def _elsewhere(test: Test, column: str) -> str:
    """Unity takes pictures in both pipelines, and plays everything else in the built-in one."""
    if column == 'unity.urp' and not any(asks(scene, column) for scene in test.scenes.values()):
        return 'nothing is drawn: asked in the other pipeline'
    if not any(asks(scene, column) for scene in test.scenes.values()):
        return 'every scene needs the GPU particles or textures that this renderer has not'
    return ''


def not_asked(tests: list[Test], column: str) -> str:
    """Why none of these tests has a scene for this renderer, so that its player rightly writes no record; '' when one has."""
    reasons = [_elsewhere(test, column) for test in tests]
    return reasons[0] if reasons and all(reasons) else ''


def judge(test: Test, column: str, folder: Path) -> tuple[str, str]:
    """PASS; FAIL and what is wrong; OK: the engine has no such feature, and why; NONE: this renderer is not asked, and why."""
    if why := _elsewhere(test, column):
        return 'NONE', why
    result, wrong = _answer(test, column, folder)
    if why := test.without.get(column) or test.without.get(column.split('.')[0]):
        # The test says that the feature is missing, never the engine: a broken feature would excuse itself.
        return ('FAIL', f'the answer is right, but WITHOUT says "{why}": take that line out') if result == 'PASS' else ('OK', why)
    return result, wrong


def _answer(test: Test, column: str, folder: Path) -> tuple[str, str]:
    """PASS or FAIL by the records of the engine, and what is wrong."""
    records = {}
    try:
        facts = {}
        if any(scene.facts for scene in test.scenes.values()):
            must((folder.parent / SCENES).is_file(), f'{SCENES} is not beside the records')
            facts = {scene['name']: scene.get('facts', {}) for scene in json.loads((folder.parent / SCENES).read_text(encoding='utf-8'))['scenes']}
        for name, scene in test.scenes.items():
            if not asks(scene, column):
                continue
            file = folder / f'{test.name}.{name}.json'
            must(file.is_file(), f'scene {name}: the engine wrote no record')
            records[name] = Record(json.loads(file.read_text(encoding='utf-8')), folder.name)
            records[name].facts = facts.get(f'{test.name}.{name}', {})
            must(not records[name].error, f'scene {name}: {records[name].error}')
            views = {'': scene.view, ' beside': scene.beside}
            for step in scene.steps:
                if step['what'] == 'look':
                    to = {key: tuple(value) if isinstance(value, list) else value for key, value in step['view'].items()}
                    place = ' beside' if step['on'] else ''
                    views[place] = dataclasses.replace(views[place], **{key: to[key] for key in ('metres', 'eye', 'at', 'up')})
                if step['what'] == 'water':
                    file = folder / f"{test.name}.{name}.{step['name']}.water"
                    must(file.is_file(), f"scene {name}: the engine read no water '{step['name']}'")
                    records[name].water[step['name']] = Water(file.read_bytes())
                if step['what'] == 'picture':
                    for (place, view), pictures in zip(views.items(), (records[name].pictures, records[name].beside)):
                        if view:
                            file = folder / f"{test.name}.{name}.{step['name']}{place}.rgb"
                            must(file.is_file(), f"scene {name}: the engine took no picture '{step['name']}{place}'")
                            pictures[step['name']] = Picture(view, file.read_bytes())
            for when, read in records[name].reads.items():
                for state in read.effects:
                    must(not state.error or bool(records[name].answers), f'scene {name}, {when}: the plugin tells an error: {state.error}')
        test.check(records)
    except Wrong as error:
        return 'FAIL', str(error)
    except Exception:   # a record without a value that check asks for, or a mistake in check
        return 'FAIL', traceback.format_exc(limit=-2).strip()
    return 'PASS', ''


# --- For the runners of the engines ---------------------------------------------------------------------------------------
SCENES = 'scenes.json'


def parse_expect(text: str | None) -> list[str] | None:
    """Comma-separated renderer folder names from --expect, or None when omitted."""
    if text is None:
        return None
    return list(dict.fromkeys(name.strip() for name in text.split(',') if name.strip()))


def _folder_columns(output: Path, expect: list[str] | tuple[str, ...] | None = None,
                    require_all_engines: bool = True, tests: list[Test] | None = None) -> tuple[list[str], list[str]]:
    """Checks renderer folders in output and returns (valid columns, problem lines). An empty folder is right where no one of tests has a scene."""
    existing = sorted(folder.name for folder in output.iterdir() if folder.is_dir()) if output.is_dir() else []
    columns, problems = [], []
    expected = list(dict.fromkeys(expect)) if expect is not None else None
    if expected is not None:
        if not expected:
            problems.append('--expect needs at least one renderer')
        for name in expected:
            if name not in RENDERERS:
                problems.append(f'unknown expected renderer {name}')
    for name in existing:
        if name not in RENDERERS:
            problems.append(f'unknown renderer folder {name}')
        elif expected is not None and name not in expected:
            problems.append(f'unexpected renderer folder {name}')
        elif not any((output / name).iterdir()) and not not_asked(tests or [], name):
            problems.append(f'empty renderer folder {name}')
        else:
            columns.append(name)
    if expected is not None:
        for name in expected:
            if name in RENDERERS and name not in existing:
                problems.append(f'missing expected renderer folder {name}')
    elif require_all_engines:
        for engine in ENGINES:
            if not any(name.startswith(f'{engine}.') for name in columns):
                if any(name.startswith(f'{engine}.') for name in existing):
                    problems.append(f'missing answered renderer for engine {engine}')
                else:
                    problems.append(f'missing engine {engine}')
    return columns, problems


def check_records(tests: list[Test], records: Path, expect: list[str] | tuple[str, ...] | None = None) -> int:
    """Judges the records in records/<engine>.<renderer>/, prints the table and summary, and returns 0 or 1."""
    columns, folder_problems = _folder_columns(records, expect, tests=tests)
    folder_fails = [f'FAIL {problem}' for problem in folder_problems]
    wrong, apart = [], []
    if columns:
        wide = max((len(test.name) for test in tests), default=0)
        print(' ' * wide, *columns, sep='  ')
        for test in tests:
            results = [judge(test, column, records / column) for column in columns]
            print(test.name.ljust(wide), *(result.ljust(len(column)) for (result, _), column in zip(results, columns)), sep='  ')
            right = [column for (result, _), column in zip(results, columns) if result == 'PASS']
            apart += [f'FAIL {text}' for text in engines_apart(test, records, right)]
            wrong += [f'FAIL {test.name} in {column}: {text}' for (result, text), column in zip(results, columns) if result == 'FAIL']
    if folder_fails or wrong or apart:
        print(*folder_fails, *wrong, *apart, sep='\n')
    asked = len(tests) * len(columns)
    failed = bool(folder_fails or wrong or apart)
    print(f"{'FAIL' if failed else 'OK'}: {asked - len(wrong)} of {asked} answers are right ({len(tests)} questions, {len(columns)} renderers); {len(apart)} differ between engines.")
    return 1 if failed else 0


def prepare(repository: Path, output: Path, fixtures: Path) -> None:
    """The scenes for a player, in the folder that it writes its records into (<engine>.<renderer>/ below it)."""
    write_scenes(load(repository / 'Tests/Engines'), output / SCENES, Path(fixtures))


def wrong_answers(repository: Path, output: Path, expect: list[str] | tuple[str, ...] | None = None) -> list[str]:
    """What is wrong with the records of one player's run."""
    if not output.is_dir() or not any(folder.is_dir() for folder in output.iterdir()):
        return [f'the player of the shared tests wrote nothing into {output}']
    tests = load(repository / 'Tests/Engines')
    columns, problems = _folder_columns(output, expect=expect, require_all_engines=False, tests=tests)
    judged = [(test.name, column, *judge(test, column, output / column)) for test in tests for column in columns]
    return problems + [f'{name} in {column}: {text}' for name, column, result, text in judged if result == 'FAIL']

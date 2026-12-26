"""Two effects read each other's World Field in the same frame, on the CPU and on the GPU (#82, docs/design/world-layers.md).

The Aura, 3 m beside the Crystal, publishes Ki and pulls; the Crystal's GPU particle reads the same Ki: Color = Ki, Size = (x of the
nearest, x of a chain of every kind of Field, as Core computes it).

A CPU and a GPU particle at the centre of a Field, 0.1 m from the emitter, are not pushed, also far from the World's origin (#562)."""
from liberatools.engine_tests import Effect, Particle, Record, Scene, cell, must

SCENES = {'pair': Scene(Effect('wf/crystal.lfxp', manual_root=True, cpu={'crystal': cell('wf/world-field.txt', 0, 2)}, gpu={'reader': 0}),
                        Effect('wf/aura.lfxp', manual_root=True, position=(3, 0, 0), cpu={'aura': cell('wf/world-field.txt', 1, 2)}))
          .fact('kinds', cell('wf/world-field-kinds.txt', 0, 0)).step(4).read('end')}
CENTRES = {'centre': 0, 'centre far away': 1000.3}
SCENES |= {name: Scene(Effect('wf/field-centre.lfxp', manual_root=True, position=(x, 0, 0), cpu={'cpu': cell('wf/field-centre.txt', 0, 0)}, gpu={'gpu': 0}))
           .step(4).read('end') for name, x in CENTRES.items()}


def reads(particle: Particle, what: str, *wanted: float | None) -> None:
    must(all(want is None or abs(value - want) < 1e-6 for value, want in zip(particle.color, wanted)), f'{what}: {particle.color}, not {wanted}')


def check(records: dict[str, Record]) -> None:
    read = records['pair']['end']
    must([effect.together for effect in read.effects] == [2, 2], f'the effects are stepped {[effect.together for effect in read.effects]} at a time')
    ki = read.cpu['crystal'][1]
    reads(ki, 'the Crystal sees the nearest particle of the Aura 4 m away', 1 - 4 / 4.5, 1, 4, 1)
    reads(read.cpu['aura'][1], 'the near particle is pulled', -1.2, 0, None, .6)
    reads(read.cpu['aura'][2], 'the far particle is pulled', -1, None, None, .5)
    must(len(read.gpu['reader']) > 0, 'no GPU particle lives')
    gpu = next(iter(read.gpu['reader'].values()))
    must(all(abs(a - b) < 1e-4 for a, b in zip(gpu.color, ki.color)) and abs(gpu.size[0] - 4) < 1e-4, f'the GPU reads {gpu.color}, {gpu.size[0]}, the CPU {ki.color}, 4')
    kinds = float(records['pair'].facts['kinds'])
    must(abs(gpu.size[1] - kinds) < 1e-3, f'the kinds of Field give {gpu.size[1]} on the GPU, {kinds} in Core')
    for name in CENTRES:
        read = records[name]['end']
        for side, particles in (('CPU', read.cpu['cpu']), ('GPU', read.gpu['gpu'])):
            must(len(particles) == 1, f'{name}: {len(particles)} particles live on the {side}, not 1')
            for particle in particles.values():
                must(all(abs(value - want) < 1e-6 for value, want in zip(particle.color, (0, 0, 0, 1))), f'{name}: the push and the influence on the {side} are {particle.color}, not (0, 0, 0, 1)')

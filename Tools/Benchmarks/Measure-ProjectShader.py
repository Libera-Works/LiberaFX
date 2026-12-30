"""#326 (docs/design/shared-contracts.md 8.7): what a project's own GPU particle interpreter costs.

  python Tools/Benchmarks/Measure-ProjectShader.py --work <new folder> --test-bin <CommentImageSmokeTests folder> --converter <LiberaFxConverter>
      --fixtures <regen-fixtures output> --godot-exe <console exe> --godot-build <build dir, with LIBERAFX_GODOT_TEST_HOOKS>
      [--dxc <dxc>] [--fxc <fxc>] [--repeats 5] [--runs 4] [--only compile|run] [--prepare-only]

Three interpreters: the shipped one, one with 1 project function ("one") and one with 32 ("many", the effect calls the last).
- compile: Godot's time for each, from text to pipeline, with a text that no driver has seen; dxc on the same shader as Unity
  gets it; with --fxc that too (minutes each).
- run: ms per frame of 1 million particles with measure-gpu-live.py. "curve" is the project's function against the built-in Smoothstep
  on the shipped interpreter; "curl" and "math" are effects without project operators, the larger interpreter against the shipped one;
  "formula" is the curve as a pack's formula and "builtin" the built-in one, on both.

Files are made first; the timings run under the measure lock. Build everything before."""
import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'Tools'))
from liberatools import benchmarks, engine_lock, engine_run, files, processes  # noqa: E402

SHIPPED = 'Plugins/Godot/src/Gpu/Shaders/LiberaGpuParticle.cpp'
VARIANTS = ('shipped', 'one', 'many')


def shader_list(block: bytes) -> tuple[str, bytes]:
    """The hash of the shipped shader and the project's shader text in the block LFSH (Editor/Assets/Package/Blocks.json, ShaderList)."""
    if block[:4] != b'LFSH' or struct.unpack_from('<I', block, 4) != (1,):
        raise engine_run.RunError('The project\'s shader list is no LFSH block of version 1.')
    names, record = struct.unpack_from('<I', block, 16)[0], struct.unpack_from('<I', block, 32 + 12)[0]  # the first table is ShaderList
    shipped, _, simulate, count = struct.unpack_from('<4I', block, record)
    return block[names + shipped:block.index(b'\0', names + shipped)].decode(), block[simulate:simulate + count]


def prepare(options: argparse.Namespace) -> None:
    made, work = options.work / 'made', options.work
    benchmarks.run('The package writer', [options.test_bin / processes.program_name('CommentImageSmokeTests'), '--project-shader-timing-fixtures', made], work / 'packages.log',
        {'LIBERAFX_DATA_ROOT': str(work / 'data')})
    # measure-gpu-live.py tells the cases apart by their file names.
    (made / 'curve-builtin.lfxp').write_bytes((made / 'builtin.lfxp').read_bytes())
    source = (ROOT / SHIPPED).read_text(encoding='utf-8')
    start = source.index('kLbGpuParticleSimulate')
    shipped = ''.join(re.findall(r'R"LFX\((.*?)\)LFX"', source[start:source.index('const char*', start)], re.DOTALL))
    (work / 'shipped.glsl').write_text(shipped, encoding='utf-8', newline='\n')
    (work / 'shipped.compute').write_bytes((ROOT / 'Plugins/Unity/Runtime/Resources/LiberaGpuParticle.compute').read_bytes())
    for name in VARIANTS[1:]:
        for engine in ('godot', 'unity'):
            benchmarks.run(f'shaders --project ({name}, {engine})', [options.converter, 'shaders', '--root', ROOT, '--project', made / name / 'project.lfxsettings',
                '--nodes', made / name, '--engine', engine, '--outdir', work / f'{name}-{engine}' / ('Resources' if engine == 'unity' else '')], work / f'{name}-{engine}.log')
        own, simulate = shader_list((work / f'{name}-godot/libera-interpreter.lfxshaders').read_bytes())
        if own != hashlib.sha256(shipped.encode()).hexdigest():
            raise engine_run.RunError(f'{SHIPPED} and the interpreter "{name}" are not of the same source.')
        (work / f'{name}.glsl').write_bytes(simulate)
        (work / f'{name}.compute').write_bytes((work / f'{name}-unity/Resources/LiberaProjectGpuParticle.compute').read_bytes())
    project = work / 'compile-project'
    project.mkdir(exist_ok=True)
    (project / 'project.godot').write_text('config_version=5\n\n[application]\nconfig/name="project shader compile"\n\n[libera_fx]\nruntime/keep_compute_shaders=false\n', encoding='utf-8')
    (project / 'compile.gd').write_bytes((ROOT / 'Tools/Benchmarks/Godot/project_shader_compile.gd').read_bytes())


def compile_times(options: argparse.Namespace) -> None:
    work, rows = options.work, {}
    text = benchmarks.run('The compile times in Godot', [options.godot_exe, '--path', work / 'compile-project', '--rendering-method', 'forward_plus', '--script', 'res://compile.gd', '--',
        options.repeats, *(f'{name}={(work / f"{name}.glsl").as_posix()}' for name in VARIANTS)], work / 'compile-godot.log')
    for line in text.splitlines():
        if line.startswith('COMPILE|'):
            _, name, _, *values = line.split('|')
            rows.setdefault(name, []).append([float(value) for value in values])
    if set(rows) != set(VARIANTS) or any(len(found) != options.repeats for found in rows.values()):
        raise engine_run.RunError(f'Rounds are missing; see {work / "compile-godot.log"}.')
    print('\nGodot, ms (median, least to most)\n| Interpreter | Text to SPIR-V | Shader | Pipeline, unseen | Pipeline again | SPIR-V bytes |\n|---|---|---|---|---|---|')
    for name in VARIANTS:
        print(f'| {name} | ' + ' | '.join(spread(values) for values in list(zip(*rows[name]))[:4]) + f' | {rows[name][0][4]:.0f} |')
    for label, program, profile, repeats in (('dxc', options.dxc, 'cs_6_0', options.repeats), ('fxc', options.fxc, 'cs_5_0', 1)):
        if not program:
            continue
        print(f'\n{label}, seconds (median, least to most)\n| Interpreter | Time | Bytes |\n|---|---|---|')
        for name in VARIANTS:
            output, found = work / f'{name}.{label}', []
            for _ in range(repeats):
                started = time.perf_counter()
                benchmarks.run(f'{label} on {name}', [program, '-nologo', '-T', profile, '-E', 'Simulate', '-Fo', output, work / f'{name}.compute'], work / f'{name}-{label}.log')
                found.append(time.perf_counter() - started)
            print(f'| {name} | {spread(found)} | {output.stat().st_size} |', flush=True)


def spread(values) -> str:
    ordered = sorted(values)
    return f'{ordered[len(ordered) // 2]:.1f} ({ordered[0]:.1f} to {ordered[-1]:.1f})'


def run_times(options: argparse.Namespace) -> None:
    made = options.work / 'made'
    others = f'builtin={made / "builtin.lfxp"}:10,formula={made / "formula.lfxp"}:10,curl=gpu-live-100000-100-curl.lfxp:10,math=gpu-live-100000-100-math.lfxp:10'
    for name in VARIANTS[1:]:
        print(f'\n== Interpreter "{name}" against the shipped one', flush=True)
        ended = subprocess.run([sys.executable, str(ROOT / 'Tools/Benchmarks/measure-gpu-live.py'), '--work', str(options.work / f'run-{name}'), '--engines', 'godot', '--runs', str(options.runs),
            '--test-bin', str(options.test_bin), '--fixtures', str(options.fixtures), '--godot-exe', str(options.godot_exe), '--godot-build', str(options.godot_build),
            '--packages', f'curve={made / f"{name}.lfxp"}:10,{others}', '--interpreter', str(options.work / f'{name}-godot/libera-interpreter.lfxshaders'),
            '--base', str(ROOT), '--base-test-bin', str(options.test_bin), '--base-fixtures', str(options.fixtures), '--base-godot-build', str(options.godot_build),
            '--base-packages', f'curve={made / "curve-builtin.lfxp"}'], env=dict(os.environ, LIBERAFX_GPU_LIVE_LOCKED='1'))
        if ended.returncode:
            raise engine_run.RunError(f'measure-gpu-live.py ended with {ended.returncode}.')


def main(locks: engine_lock.EngineLocks) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('--work', '--test-bin', '--converter', '--fixtures', '--godot-exe', '--godot-build'):
        parser.add_argument(name, type=files.full_path, required=True)
    parser.add_argument('--dxc', type=files.full_path)
    parser.add_argument('--fxc', type=files.full_path)
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--runs', type=int, default=4)
    parser.add_argument('--only', choices=('compile', 'run'))
    parser.add_argument('--prepare-only', action='store_true', help='make the files and stop: no engine, no timing')
    options = parser.parse_args()
    options.work.mkdir(parents=True)  # an old one is refused, not emptied
    prepare(options)
    if options.prepare_only:
        return 0
    with locks.held('measure', 'Measure-ProjectShader (#326)'):
        if options.only != 'run':
            compile_times(options)
        if options.only != 'compile':
            run_times(options)
    return 0


if __name__ == '__main__':
    sys.exit(benchmarks.measure(main))

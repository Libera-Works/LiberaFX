"""Makes a synthetic Ribbon package from a compiled adapter package (the test program's --spawnable-adapter-fixtures): the root
scope's render configuration gets a Ribbon between two points.

  python CreateRibbonSmokeFixture.py --base-package C:/LiberaBuild/adapter.lfxp --output-package C:/LiberaBuild/ribbon.lfxp

Since #155 a ribbon is read with the other renderers in cpuParticles[] (Core rejects one in nodes[])."""
import argparse
import json
import struct
import sys
from pathlib import Path

CONFIGURATION = b'{"type":"render_config"'
HEADER = 24            # 'LFXP', versions, the length of the whole package at 8, ...
LENGTH_AT = 8


class NoFixture(Exception):
    """The message says why."""


def absolute(text: str) -> Path:
    path = Path(text)
    if not path.is_absolute():
        raise ValueError
    return path.resolve()


def ribbon_node(camera_facing: bool) -> dict:
    def value(name: str, defaults: list[int]) -> dict:
        return {'id': name, 'width': len(defaults), 'sourceComponent': 0, 'defaults': defaults, 'sourceNodeId': None, 'materialParameter': None}
    return {
        'nodeId': '0e438f2e-41c5-4321-9e03-29e7b895b93d', 'kind': 'ribbon', 'assetPath': '/Game/FX/T_Ribbon', 'billboard': False,
        'materials': [], 'textures': [],
        'ribbon': {
            'version': 1, 'capacity': 0, 'sourceKind': 'list', 'sourceNodeId': '81beac2d-d75a-43d2-8e02-4f032c2e83a6',
            'facing': 'camera' if camera_facing else 'fixedUp', 'uvMode': 'stretch', 'maxAge': 0, 'repeatLength': 1, 'headLength': 0, 'tailLength': 0,
            'headRatio': 0, 'tailRatio': 0, 'headU': 0, 'tailU': 0, 'up': [0, 0, 1],
            'points': [{'position': [0, 0, 0], 'width': 0.5, 'color': [1, 0, 0, 1]}, {'position': [2, 0, 0], 'width': 0.5, 'color': [0, 1, 0, 1]}]},
        'inputs': [value('width', [1]), value('tint', [1, 1, 1, 1]), value('position0', [0, 0, 0]), value('position1', [2, 0, 0])]}


def with_ribbon(package: bytes, camera_facing: bool, include_model: bool) -> bytes:
    """The package with the Ribbon in its root render configuration, next to the Direct Draw model that is there or in its place."""
    if len(package) < HEADER or package[:4] != b'LFXP':
        raise NoFixture('The base package is not an LFXP package.')
    start = package.rfind(CONFIGURATION, HEADER)   # the template's comes first, the root's last
    if start < HEADER or package.count(CONFIGURATION, HEADER) != 2:
        raise NoFixture('The base package must hold one template and one root render configuration.')
    size, = struct.unpack_from('<i', package, start - 4)
    end = start + size
    if size <= 0 or end > len(package):
        raise NoFixture('The root render configuration has an invalid length.')
    configuration = json.loads(package[start:end])
    models = configuration.get('cpuParticles') or [] if include_model else []
    configuration |= {'nodes': [], 'cpuParticleVersion': 1, 'cpuParticles': [*models, ribbon_node(camera_facing)]}
    text = json.dumps(configuration, separators=(',', ':'), ensure_ascii=False).encode()
    result = bytearray(package[:start - 4] + struct.pack('<i', len(text)) + text + package[end:])
    struct.pack_into('<Q', result, LENGTH_AT, len(result))
    return bytes(result)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--base-package', type=absolute, required=True, help='an absolute path')
    parser.add_argument('--output-package', type=absolute, required=True, help='an absolute path where nothing is yet')
    parser.add_argument('--camera-facing', action='store_true', help='the ribbon turns to the camera (default: a fixed up axis)')
    parser.add_argument('--include-model', action='store_true', help="keep the root scope's Direct Draw model next to the ribbon")
    options = parser.parse_args()
    try:
        if not options.base_package.is_file():
            raise NoFixture(f'There is no base package {options.base_package}.')
        package = with_ribbon(options.base_package.read_bytes(), options.camera_facing, options.include_model)
        options.output_package.parent.mkdir(parents=True, exist_ok=True)
        with open(options.output_package, 'xb') as output:
            output.write(package)
    except FileExistsError:
        print(f'{options.output_package} already exists.', file=sys.stderr)
        return 1
    except NoFixture as error:
        print(error, file=sys.stderr)
        return 1
    print(f'Created the synthetic Ribbon package {options.output_package}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

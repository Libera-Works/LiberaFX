#!/usr/bin/env python3
"""Writes the C# declarations of Core's C interface from its headers (#607, docs/design/generated-csharp.md).

One C# file for each native library, without anything of an engine, and a C++ file in which the compiler checks what this
tool has read: every size, every offset and the type of every function. Run it after a change of Core/include/liberafx;
--check fails when a file is out of date. A form that the rules do not have is refused with file and line."""
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from liberatools import c_headers, csharp_calls
from liberatools.c_headers import Enum, Function, HeaderError, Record, Type
from liberatools.csharp_calls import Calls

ROOT = Path(__file__).resolve().parent.parent
INCLUDE = ROOT / 'Core' / 'include'
BANNER = '// Generated from Core/include/liberafx by Tools/Write-CSharpDeclarations.py. DO NOT EDIT.'
CHECKS = ROOT / 'Core' / 'tests' / 'Interop' / 'CSharpDeclarationsTests.generated.cpp'


@dataclass
class Library:
    target: Path
    name: str           # the native library
    owner: str          # the C# class of its functions and constants
    apis: tuple         # the export macros of its functions
    headers: tuple = () # its own headers; the first library has all others


LIBRARIES = (
    Library(ROOT / 'Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs', 'liberafx_native', 'LiberaNative',
            ('LIBERA_INTEROP_API',)),
    # For editors only: no game has it.
    Library(ROOT / 'Plugins/Unity/Editor/Preview/LiberaLivePreviewNative.generated.cs', 'liberafx_live_preview', 'LiberaLivePreviewNative',
            ('LIBERA_LIVE_PREVIEW_API',), ('liberafx/LivePreview.h',)),
)

# The checked calls of the Unity package, one type for each handle.
CALLS = ROOT / 'Plugins/Unity/Runtime/Interop/LiberaCalls.generated.cs'
CALL_GROUPS = (
    Calls('libera_spawnable_host_', ('LiberaSpawnableHostHandle', 'uint64_t'), 'internal readonly unsafe partial struct NativeHostCalls', 'Host',
          leave=('release', 'set_debug_hook', 'system_statistics', 'gpu_payload', 'render_description', 'vertex_animation', 'point_set_freeze')),
    Calls('libera_gpu_payload_', ('LiberaGpuPayloadHandle',), 'internal sealed unsafe partial class NativeGpuPayload', 'Handle', True, ('info', 'destroy')),
    Calls('libera_render_description_', ('LiberaRenderDescriptionHandle',), 'internal sealed unsafe partial class NativeRenderDescription', 'Handle', True,
          ('info', 'destroy', 'lod_bands'), ('draw_render_graph',)),
)

# C: (C#, bytes). Texts are bytes: UTF-8
NUMBERS = {'char': ('byte', 1), 'uint8_t': ('byte', 1), 'int8_t': ('sbyte', 1), 'uint16_t': ('ushort', 2), 'int16_t': ('short', 2), 'uint32_t': ('uint', 4),
           'int32_t': ('int', 4), 'uint64_t': ('ulong', 8), 'int64_t': ('long', 8), 'float': ('float', 4), 'double': ('double', 8)}
KEYWORDS = {'abstract', 'as', 'base', 'bool', 'break', 'byte', 'case', 'catch', 'checked', 'class', 'const', 'continue', 'decimal', 'default',
            'delegate', 'do', 'double', 'else', 'enum', 'event', 'explicit', 'extern', 'false', 'finally', 'fixed', 'float', 'for', 'foreach',
            'goto', 'if', 'implicit', 'in', 'int', 'interface', 'internal', 'is', 'lock', 'long', 'namespace', 'new', 'null', 'object',
            'operator', 'out', 'override', 'params', 'private', 'protected', 'public', 'readonly', 'ref', 'return', 'sbyte', 'sealed',
            'short', 'sizeof', 'stackalloc', 'static', 'string', 'struct', 'switch', 'this', 'throw', 'true', 'try', 'typeof', 'uint',
            'ulong', 'unchecked', 'unsafe', 'ushort', 'using', 'virtual', 'void', 'volatile', 'while'}


def safe(name: str) -> str:
    return '@' + name if name in KEYWORDS else name


def managed(name: str) -> str:
    """LiberaPlayerState -> NativePlayerState."""
    return re.sub('^Libera', 'Native', name)


def product(extents: list) -> int:
    count = 1
    for extent in extents:
        count *= extent
    return count


class Rules:
    def __init__(self, headers):
        self.headers = headers

    def plain(self, name: str, where: str) -> str:
        """The C# type of a value."""
        headers = self.headers
        name = headers.aliases.get(name, name)
        if name in NUMBERS:
            return NUMBERS[name][0]
        if name in headers.enums or name in headers.records:
            return managed(name)
        if name in headers.pointers or name in headers.callbacks:
            return 'IntPtr'
        raise HeaderError(f'{where}: the type {name} has no form in C#. Use a number of a fixed size (uint32_t, double, ...), a record, '
                          'an enum or a handle of these headers')

    def pointer(self, kind: Type, stars: int, where: str) -> str:
        """The C# type of a pointer: of what it points to, or IntPtr where only the library knows that."""
        if kind.name == 'void' or kind.name in self.headers.opaque and kind.name not in self.headers.records:
            return 'IntPtr' + '*' * (stars - 1)
        return self.plain(kind.name, where) + '*' * stars

    def result(self, function) -> str:
        kind = function.result
        if kind.stars:
            return self.pointer(kind, kind.stars, function.where)
        return 'void' if kind.name == 'void' else self.plain(kind.name, function.where)

    def has_size(self, name: str) -> bool:
        record = self.headers.records.get(name)
        return bool(record and record.members and record.members[0].name == 'structSize')

    def parameter(self, variable) -> str:
        kind, name, where = variable.type, safe(variable.name), variable.where
        if kind.extents:
            return f'{self.pointer(kind, kind.stars + 1, where)} {name}'
        if not kind.stars:
            return f'{self.plain(kind.name, where)} {name}'
        target = self.pointer(kind, kind.stars, where)
        if kind.read_only or kind.stars == 1 and (kind.name in ('void', 'char') or target == 'IntPtr'):
            return f'{target} {name}'
        value = target[:-1]
        if re.match(r'inOut[A-Z]', variable.name):
            return f'ref {value} {name}'
        if re.match(r'out([A-Z]|$)', variable.name):
            return ('ref' if kind.stars == 1 and self.has_size(kind.name) else 'out') + f' {value} {name}'
        capital = variable.name[0].upper() + variable.name[1:]
        raise HeaderError(f'{where}: what is {variable.name}? The library writes to it, so its form must say what it is: "{variable.name}[]" '
                          f'or "{variable.name}[16]" for an array, "*out{capital}" for one value that comes out, "*inOut{capital}" for one that '
                          'is read too, "const" when it is only read')

    def parameters(self, function) -> str:
        for one, after in zip(function.parameters, function.parameters[1:]):
            if re.match(r'out([A-Z]|$)', one.name) and one.type.stars and not one.type.extents and re.search(r'(^c|C)apacity$', after.name):
                raise HeaderError(f'{one.where}: {after.name} says how many {one.name} takes, so it is an array: "{one.name}[]"')
        return ', '.join(map(self.parameter, function.parameters))

    # Layouts, as a C compiler and as .NET make them, for pointers of 8 and of 4 bytes.
    def _leaf(self, member, bits: int):
        """(size, alignment in C, alignment in C#) of one element."""
        if member.type.stars or member.callback:
            return bits // 8, bits // 8, bits // 8
        name = self.headers.aliases.get(member.type.name, member.type.name)
        if name in NUMBERS:
            return (NUMBERS[name][1],) * 3
        if name in self.headers.enums:
            return 4, 4, 4
        if name in self.headers.pointers or name in self.headers.callbacks:
            return bits // 8, bits // 8, bits // 8
        if name in self.headers.records:
            size, align, sharp, _ = self.layout(self.headers.records[name], bits)
            return size, align, sharp
        raise HeaderError(f'{member.where}: the type {name} of {member.name} has no form in C#')

    def layout(self, record: Record, bits: int):
        """(size, alignment in C, alignment in C#, offsets). Refuses a record that .NET would lay out in another way."""
        size = align = 0
        sharp_size = sharp_align = 0
        offsets = []
        for member in record.members:
            if None in member.type.extents:
                raise HeaderError(f'{member.where}: the array {record.name}.{member.name} has no length')
            one, native, sharp = self._leaf(member, bits)
            native, sharp, count = min(native, 8), min(sharp, 8), product(member.type.extents)
            size, sharp_size = -(-size // native) * native, -(-sharp_size // sharp) * sharp
            if size != sharp_size:
                raise HeaderError(f'{member.where}: {record.name}.{member.name} is at {size} in C and at {sharp_size} in C#, which knows no '
                                  'LIBERA_INTEROP_ALIGN. Put a reserved uint32_t before it')
            offsets.append(size)
            size, sharp_size = size + one * count, sharp_size + one * count
            align, sharp_align = max(align, native), max(sharp_align, sharp)
        align = max(align, record.align)
        if not record.members:
            raise HeaderError(f'{record.where}: {record.name} has no members')
        size, sharp_size = -(-size // align) * align, -(-sharp_size // sharp_align) * sharp_align
        if size != sharp_size:
            raise HeaderError(f'{record.where}: {record.name} has {size} bytes in C and {sharp_size} in C# where a pointer has '
                              f'{bits // 8}, as C# knows no LIBERA_INTEROP_ALIGN. ' + ('Put a reserved uint32_t at its end' if bits == 64 else
                              'Take it away: the members bring the alignment that they need'))
        return size, align, sharp_align, offsets

    def record(self, record: Record) -> list:
        for bits in (64, 32):
            self.layout(record, bits)
        lines = ['    [StructLayout(LayoutKind.Sequential, Pack = 8)]', f'    internal unsafe partial struct {managed(record.name)}', '    {']
        for member in record.members:
            kind = self.pointer(member.type, member.type.stars, member.where) if member.type.stars else self.plain(member.type.name, member.where)
            name = safe(member.name)
            if member.callback:
                lines.append(f'        internal IntPtr {name}; // {self.callback_name(record, member)}')
            elif member.type.extents and kind in [number[0] for number in NUMBERS.values()]:
                lines.append(f'        internal fixed {kind} {name}[{product(member.type.extents)}];')
            elif member.type.extents:
                lines.append(f'        internal {kind} {", ".join(f"{member.name}{index}" for index in range(product(member.type.extents)))};')
            else:
                lines.append(f'        internal {kind} {name};' + (f' // {managed(member.type.name)}' if member.type.name in self.headers.callbacks else ''))
        lines = self._joined(lines) + ['    }']
        for member in record.members:
            if member.callback:
                lines += [''] + self.callback(member.callback, self.callback_name(record, member))
        return lines

    @staticmethod
    def _joined(lines: list) -> list:
        """Neighbours of one type on one line."""
        joined = []
        for line in lines:
            before, now = (re.match(r'(        internal (?!fixed)\S+) ([^;]+);$', text) for text in (joined[-1] if joined else '', line))
            if before and now and before[1] == now[1] and len(joined[-1]) + len(now[2]) < 138:
                joined[-1] = joined[-1][:-1] + f', {now[2]};'
            else:
                joined.append(line)
        return joined

    @staticmethod
    def callback_name(record: Record, member) -> str:
        return managed(record.name) + member.name[0].upper() + member.name[1:]

    def callback(self, function: Function, name: str) -> list:
        return ['    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]',
                f'    internal unsafe delegate {self.result(function)} {name}({self.parameters(function)});']

    def enum(self, item: Enum) -> list:
        """Its members without the words that all of them begin with: LIBERA_INVALID_HANDLE of LiberaResult -> InvalidHandle."""
        words = [name.split('_') for name, _ in item.members]
        shared = 0
        while all(len(word) > shared + 1 and word[shared] == words[0][shared] and not word[shared + 1][0].isdigit() for word in words):
            shared += 1
        kind = 'uint' if any(value > 0x7FFFFFFF for _, value in item.members) else 'int'
        lines = [f'    public enum {managed(item.name)} : {kind}', '    {']
        for (_, value), word in zip(item.members, words):
            lines.append(f'        {safe("".join(part.capitalize() for part in word[shared:]))} = {value},')
        return lines + ['    }']

    def function(self, item: Function) -> list:
        return ['        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]',
                f'        internal static extern {self.result(item)} {item.name}({self.parameters(item)});']


def load(folder: Path = INCLUDE) -> dict:
    return {path.relative_to(folder).as_posix(): path.read_text(encoding='utf-8')
            for path in [*folder.glob('liberafx/*.h'), *folder.glob('liberafx/renderer/*.h')]}


def render(headers, library: Library) -> str:
    rules = Rules(headers)
    enums, types, constants, functions = [], [], [], []

    def add(lines: list, header: str, indent: str, new: list, apart: bool):
        if header not in seen[id(lines)]:
            seen[id(lines)].add(header)
            lines += ['', f'{indent}// {header}']
        elif apart:
            lines.append('')
        lines += new
    seen = {id(lines): set() for lines in (enums, types, constants, functions)}
    for header, item in headers.order:
        if header not in library.headers if library.headers else any(header in other.headers for other in LIBRARIES):
            continue
        if isinstance(item, Record):
            add(types, header, '    ', rules.record(item), True)
        elif isinstance(item, Enum) and item.name:
            add(enums, header, '    ', rules.enum(item), True)
        elif isinstance(item, Enum):
            add(constants, header, '        ', [f'        internal const {"int" if value < 2**31 else "uint"} {name} = {value};'
                                                for name, value in item.members], False)
        elif not item.api:
            add(types, header, '    ', rules.callback(item, managed(item.name)), True)
        elif item.api in library.apis:
            add(functions, header, '        ', rules.function(item), False)
        else:
            raise HeaderError(f'{item.where}: {item.api} is not the export macro of {library.name}')
    lines = [BANNER,
             '// The C headers say what each function does. Nothing here belongs to an engine: an own engine in C# takes the file as it is.',
             '// It needs AllowUnsafeBlocks and C# 9.' + ('' if library.headers else ' LIBERA_NATIVE_INTERNAL: the library is linked into the program (iOS).'),
             *([] if library.headers else ['#if UNITY_IOS && !UNITY_EDITOR', '#define LIBERA_NATIVE_INTERNAL', '#endif']),
             '#pragma warning disable CS0169, CS0649 // members that only the library reads or writes', 'using System;', 'using System.Runtime.InteropServices;',
             '#if UNITY_5_3_OR_NEWER', 'using LiberaFx.Unity;', *([] if enums else ['#endif']), '',
             *(['// The enums are public: an engine hands them on to its game, and the scripts of Unity games know them by this namespace.',
                'namespace LiberaFx.Unity', '#else', '', 'namespace LiberaFx', '#endif', '{', *enums[1:], '}', ''] if enums else []),
             'namespace LiberaFx', '{']
    lines += types[1:] + ['', f'    internal static unsafe class {library.owner}', '    {']
    constant = f'        internal const string Library = "{library.name}";'
    lines += [constant] if library.headers else ['#if LIBERA_NATIVE_INTERNAL', '        internal const string Library = "__Internal";', '#else', constant, '#endif']
    return '\n'.join(lines + constants + functions + ['    }', '}', ''])


def native_type(kind: Type, headers, parameter=True) -> str:
    text = ('const ' if kind.const else '') + ('struct ' if kind.name in headers.opaque else '') + kind.name + ''.join(
        '*' + (' const' if star in kind.inner else '') for star in range(1, kind.stars + 1))
    return text + ('*' if kind.extents and parameter else '')


def render_checks(headers) -> str:
    """The C++ compiler refuses this file when the tool has misread a header. Tests/CSharpDeclarationsTests.cs reads its numbers."""
    rules = Rules(headers)
    lines = [BANNER, '// It compiles only when the tool has read the headers as the compiler does (docs/design/generated-csharp.md).',
             '#include <liberafx/LiberaFX.h>', '#include <liberafx/LivePreview.h>', '#include <liberafx/Renderer.h>', '', '#include <cstddef>', '#include <type_traits>', '',
             '#define FUNCTION(name, result, ...) static_assert(std::is_same<decltype(name), result LIBERA_INTEROP_CALL(__VA_ARGS__)>::value, #name)', '']
    for _, item in headers.order:
        if isinstance(item, Record):
            size, _, _, offsets = rules.layout(item, 64)
            size32, _, _, offsets32 = rules.layout(item, 32)
            def number(wide, narrow):
                return str(wide) if wide == narrow else f'(sizeof(void*) == 8 ? {wide} : {narrow})'
            lines.append(f'static_assert(sizeof({item.name}) == {number(size, size32)}, "{item.name}");')
            lines += [f'static_assert(offsetof({item.name}, {member.name}) == {number(wide, narrow)}, "{item.name}.{member.name}");'
                      for member, wide, narrow in zip(item.members, offsets, offsets32)]
        elif isinstance(item, Function) and item.api:
            lines.append(f'FUNCTION({", ".join([item.name, native_type(item.result, headers), *(native_type(p.type, headers) for p in item.parameters)])});')
    return '\n'.join(lines + ['', 'int main() { return 0; }', ''])


def parse(sources: dict):
    return c_headers.read(c_headers.in_include_order(sources))


def outputs() -> dict:
    headers = parse(load())
    return {**{library.target: render(headers, library) for library in LIBRARIES}, CHECKS: render_checks(headers),
            CALLS: csharp_calls.Writer(Rules(headers), safe).render(headers, BANNER, CALL_GROUPS, [item for _, item in headers.order if isinstance(item, Function)])}


def reads() -> list:
    """What the generated files depend on (Tools/test-impact.json)."""
    return ['Tools/Write-CSharpDeclarations.py', 'Tools/liberatools/c_headers.py', 'Tools/liberatools/csharp_calls.py', 'Core/include/liberafx/*.h', 'Core/include/liberafx/renderer/*.h',
            *(target.relative_to(ROOT).as_posix() for target in (*(library.target for library in LIBRARIES), CHECKS, CALLS))]


def main() -> int:
    try:
        files = outputs()
    except HeaderError as error:
        print(error, file=sys.stderr)
        return 1
    stale = 0
    for path, text in files.items():
        name = path.relative_to(ROOT).as_posix()
        if path.is_file() and path.read_text(encoding='utf-8') == text:
            continue
        if '--check' in sys.argv[1:]:
            print(f'{name} is out of date: run python Tools/Write-CSharpDeclarations.py', file=sys.stderr)
            stale = 1
        else:
            path.write_text(text, encoding='utf-8', newline='\n')
            print(f'wrote {name}')
    return stale


if __name__ == '__main__':
    sys.exit(main())

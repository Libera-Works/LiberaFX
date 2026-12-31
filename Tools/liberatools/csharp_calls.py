"""The checked C# calls of Tools/Write-CSharpDeclarations.py (#574, G3): one method for each function of a handle, which pins its arrays, turns
its texts into UTF-8, refuses an array of a wrong length and copies what Core copies. The types come from the headers:

  const T x[16]                      T[] x: null, or exactly 16 long, else InvalidArgument
  const T* x, T x[]                  T[] x; "uint32_t width" behind it is its length. Any other number is handed over: one of it may be several T
  const char* x                      string x, or byte[] x where "xBytes" behind it is its length
  uint8_t/char x[], capacity, *out   out byte[]: asks for the size, then copies
  T* outX                            out T x (its structSize is filled in)
  any other pointer                  as it is: the caller has the room

A handle whose class throws (NativeCalls.throws) returns the first value that comes out and throws when the call fails."""
import re
from dataclasses import dataclass

RESULT = 'LiberaResult'


@dataclass
class Calls:
    prefix: str             # of the functions
    handle: tuple           # the types of the first parameter
    kind: str               # the C# declaration of the partial type
    name: str               # what a call hands over as the handle
    throws: bool = False
    leave: tuple = ()       # functions that make or free the handle, or that are not a plain read
    raw: tuple = ()         # copies that stay bytes, where the class gives texts


def camel(name: str) -> str:
    return re.sub(r'(?<=\d)d(?=[A-Z]|$)', 'D', ''.join(part[:1].upper() + part[1:] for part in name.split('_')))


def lower(name: str) -> str:
    return name[:1].lower() + name[1:]


class Writer:
    def __init__(self, rules, safe):
        self.rules, self.safe = rules, safe

    def method(self, calls: Calls, function) -> list:
        rules, parameters = self.rules, function.parameters[1:]
        taken, given, pins, checks, before, outs = [], [calls.name], [], [], [], []
        copy = None
        index = 0
        optional = False
        while index < len(parameters):
            item = parameters[index]
            after = parameters[index + 1] if index + 1 < len(parameters) else None
            kind, name = item.type, 'values' if item.name == 'out' and item.type.extents else item.name
            index += 1
            if not kind.stars and not kind.extents:
                taken.append(f'{rules.plain(kind.name, item.where)} {self.safe(name)}' + (' = 0' if optional else ''))
                optional = optional or calls.throws and name == 'which'
                given.append(self.safe(name))
                continue
            single = not kind.extents and kind.stars == 1
            open_array = kind.extents == [None]
            counted = after is not None and re.search(r'^capacity$|Capacity$', after.name) and not after.type.stars
            if (open_array or single and not kind.const) and counted and kind.name in ('uint8_t', 'char', 'void') and index + 1 < len(parameters) and \
                    parameters[index + 1].type.stars and not copy:
                size = rules.plain(after.type.name, after.where)
                count = parameters[index + 1]
                copy = (kind.name, size, rules.plain(count.type.name, count.where))
                given += ['@copy', '@capacity', 'out size']
                index += 2
                continue
            if single and kind.name == 'char' and kind.const:
                if after is not None and after.name in (name + 'Bytes', 'length'):
                    taken.append(f'byte[] {name}')
                    pins.append(f'fixed (byte* {name}At = {name})')
                    given += [f'{name}At', f'({rules.plain(after.type.name, after.where)})({name}?.Length ?? 0)']
                    index += 1
                else:
                    taken.append(f'string {name}')
                    pins.append(f'fixed (byte* {name}At = Text({name}, stackalloc byte[LiberaFxPackageNames.TextRoom]))')
                    given.append(f'{name}At')
                continue
            if kind.extents and None not in kind.extents and kind.const and not kind.stars:
                length = 1
                for extent in kind.extents:
                    length *= extent
                taken.append(f'{rules.plain(kind.name, item.where)}[] {name}')
                checks.append(f'{name} != null && {name}.Length != {length}')
                pins.append(f'fixed ({rules.plain(kind.name, item.where)}* {name}At = {name})')
                given.append(f'{name}At')
                continue
            if kind.name != 'void' and (single and kind.const or open_array and not kind.stars) and \
                    not (kind.const and kind.name in rules.headers.records and not (after and re.search('[cC](ount|apacity)$', after.name))):
                element = rules.plain(kind.name, item.where)
                taken.append(f'{element}[] {name}')
                pins.append(f'fixed ({element}* {name}At = {name})')
                given.append(f'{name}At')
                if after is not None and after.name == 'width' and not after.type.stars:
                    size = rules.plain(after.type.name, after.where)
                    given.append(f'({size})({name}?.Length ?? 0)')
                    index += 1
                continue
            if single and not kind.const and re.match(r'out([A-Z]|$)', name) and kind.name != 'void':
                value = rules.plain(kind.name, item.where)
                if value == 'NativeValue':
                    value = 'LiberaFx.NativeValue'  # LiberaFx.Unity has a public one of its own
                called = lower(name[3:]) or 'value'
                called = self.safe('answer' if called in [other.name for other in parameters] else called)
                outs.append((value, called))
                if rules.has_size(kind.name):
                    before.append(f'{called} = new {value} {{ structSize = (uint)sizeof({value}) }};')
                    given.append(f'ref {called}')
                else:
                    given.append(f'out {called}')
                continue
            text = rules.parameter(item)
            taken.insert(self._required(taken), text)
            given.append((re.match(r'(out|ref) ', text) or [''])[0] + self.safe(name))
        return self._text(calls, function, taken, given, pins, checks, before, outs, copy)

    def _text(self, calls, function, taken, given, pins, checks, before, outs, copy) -> list:
        name = camel(function.name[len(calls.prefix):])
        call = f'LiberaNative.{function.name}'
        generic = ''
        first, rest = None, list(outs)
        if copy:
            generic = '<T>' if copy[0] == 'void' else ''
            element = 'T' if generic else 'byte'
            wanted = ('string', 'text') if calls.throws and not generic and function.name[len(calls.prefix):] not in calls.raw else (f'{element}[]', 'values')
            rest.insert(0, wanted)
        if calls.throws and rest:
            first = rest.pop(0)
        signature = ', '.join(taken[:self._required(taken)] + [f'out {kind} {called}' for kind, called in rest] + taken[self._required(taken):])
        result = (first[0] if first else 'void') if calls.throws else 'NativeResult'
        lines = [f'        internal {result} {name}{generic}({signature})' + (' where T : unmanaged' if generic else ''), '        {']
        refuse = 'throw new ArgumentException("Wrong length", ' + '"{0}");' if calls.throws else 'return NativeResult.InvalidArgument;'
        early = bool(checks) or bool(copy)
        sized = [text.split(' = ', 1)[0] for text in before]
        if first and first[1] in sized:
            before = [f'var {text}' if text.startswith(first[1] + ' = ') else text for text in before]
        elif first and not copy:
            lines.append(f'            {first[0]} {first[1]};')
        for kind, called in rest:
            if called not in sized and early:
                lines.append(f'            {called} = ' + ('""' if kind == 'string' else f'Array.Empty<{kind[:-2]}>()' if kind.endswith('[]') else 'default') + ';')
        lines += ['            ' + text for text in before]
        if checks:
            lines += [f'            if ({" || ".join(checks)}) ' + refuse.format(checks[0].split(' ')[0])]
        indent = '            '
        for pin in pins:
            lines.append(indent + pin)
        body = indent + ('    ' if pins else '')
        required = f'"{function.name}"'
        if not copy:
            text = f'{call}({", ".join(given)})'
            lines.append(body + (f'NativeDescriptions.Require({text}, {required});' if calls.throws else f'return {text};'))
            if first:
                lines.append(f'            return {first[1]};')
            return lines + ['        }', '']
        kind, size, count = copy
        made = {'uint8_t': 'byte', 'char': 'byte', 'void': 'T'}[kind]
        fill = lambda target, capacity: ', '.join({'@copy': target, '@capacity': capacity}.get(text, text) for text in given)
        inside = indent + '    ' if pins else indent
        if pins:
            lines.append(indent + '{')
        lines.append(f'{inside}var result = {call}({fill("null" if kind != "void" else "IntPtr.Zero", "0").replace("out size", "out var size")});')
        failed = f'throw NativeDescriptions.Failed(result, {required});' if calls.throws else 'return result;'
        lines.append(f'{inside}if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) {failed}')
        done = 'return NativeResult.Ok;'
        if calls.throws:
            done = 'return "";' if first[0] == 'string' else f'return Array.Empty<{first[0][:-2]}>();'
        lines.append(f'{inside}if (size == 0) {done}')
        if count == 'ulong':
            lines.append(f'{inside}if (size > int.MaxValue) ' + ('throw new OutOfMemoryException();' if calls.throws else 'return NativeResult.OutOfMemory;'))
        lines += [f'{inside}var room = new {made}[(int)size];', f'{inside}fixed ({made}* roomAt = room)',
                  f'{inside}    result = {call}({fill("roomAt" if kind != "void" else "(IntPtr)roomAt", "size")});']
        value = 'Encoding.UTF8.GetString(room, 0, (int)size)' if (first or [''])[0] == 'string' else 'room'
        if calls.throws:
            lines += [f'{inside}if (result != NativeResult.Ok) {failed}', f'{inside}return {value};']
        else:
            lines += [f'{inside}if (result == NativeResult.Ok) values = room;', f'{inside}return result;']
        if pins:
            lines.append(indent + '}')
        return lines + ['        }', '']

    @staticmethod
    def _required(taken) -> int:
        """Values with a default stand behind the values that come out."""
        return next((index for index, text in enumerate(taken) if text.endswith(' = 0')), len(taken))

    def render(self, headers, banner: str, groups, functions) -> str:
        lines = [banner, '// The checked calls of Tools/liberatools/csharp_calls.py, for the Unity package: arrays and texts instead of pointers. A call that is',
                 '// asked for in every frame takes nothing from the managed heap.', 'using System;', 'using System.Text;', '', 'namespace LiberaFx.Unity', '{']
        for calls in groups:
            lines += [f'    {calls.kind}', '    {']
            body = []
            for function in functions:
                short = function.name[len(calls.prefix):]
                if function.name.startswith(calls.prefix) and short not in calls.leave and function.parameters and function.parameters[0].type.name in calls.handle \
                        and not function.parameters[0].type.stars and function.parameters[0].name != 'pool':
                    body += self.method(calls, function)
            if any(' = Text(' in line for line in body):
                lines += ['        private static Span<byte> Text(string text, Span<byte> room) => text == null ? default : LiberaFxPackageNames.Text(text, room, Encoding.UTF8);', '']
            lines += body
            lines[-1:] = ['    }', '']
        lines[-1:] = ['}', '']
        return '\n'.join(lines)

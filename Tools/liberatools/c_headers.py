"""Reads the public C headers of Core (Core/include/liberafx) for the generator of the C# declarations (#607).

It knows only the C that these headers use, and refuses everything else with file and line: a declaration that is skipped
would be missing in C#, and one that is misread would corrupt memory. docs/design/generated-csharp.md has the rules."""
import re
from dataclasses import dataclass, field


class HeaderError(Exception):
    """A form that the rules do not have."""


@dataclass
class Type:
    name: str               # as in C: uint32_t, LiberaValue, void
    stars: int = 0
    const: bool = False     # const T
    extents: list = field(default_factory=list)  # of arrays; None: [] without a number
    inner: tuple = ()       # the stars that have a const behind them: 1 for T* const*

    @property
    def read_only(self) -> bool:
        """The pointer is only read through."""
        return self.const if self.stars == 1 else self.stars - 1 in self.inner


@dataclass
class Variable:
    name: str
    type: Type
    where: str
    callback: object = None  # a Function: the member is a pointer to such a function


@dataclass
class Function:
    name: str
    result: Type
    parameters: list
    where: str
    api: str = ''


@dataclass
class Record:
    name: str
    members: list
    align: int
    where: str


@dataclass
class Enum:
    name: str               # '' without a name: only constants
    members: list           # (name, value)
    where: str


@dataclass
class Headers:
    order: list = field(default_factory=list)      # (header, item) as they stand
    records: dict = field(default_factory=dict)
    enums: dict = field(default_factory=dict)
    callbacks: dict = field(default_factory=dict)
    aliases: dict = field(default_factory=dict)    # typedef uint64_t LiberaProgram
    opaque: set = field(default_factory=set)       # struct X that only the library knows
    pointers: set = field(default_factory=set)     # typedef struct X* XHandle
    constants: dict = field(default_factory=dict)


# The macros around the declarations; they are no constants.
PLUMBING = re.compile(r'LIBERA(FX_\w+_H|_INTEROP_\w+|_LIVE_PREVIEW_API)$')
API = re.compile(r'LIBERA_\w+_API$')
TOKEN = re.compile(r'\s+|(?P<name>[A-Za-z_]\w*)|(?P<number>0[xX][0-9a-fA-F]+[uUlL]*|\d+[uUlL]*)|(?P<sign><<|>>|[-+*(){}\[\];:,=|&~])')
NUMBERS = {'UINT32_MAX': 0xFFFFFFFF}


def _without_comments(text: str) -> str:
    """The text with spaces for comments, so that every line keeps its number."""
    return re.sub(r'/\*.*?\*/|//[^\n]*', lambda match: re.sub(r'[^\n]', ' ', match[0]), text, flags=re.S)


class _Reader:
    def __init__(self, headers: Headers, header: str, text: str):
        self.headers, self.header = headers, header
        self.tokens, self.at = [], 0
        lines, code = _without_comments(text).split('\n'), []
        checks, joined = 0, False    # checks: depth inside #ifdef LIBERA_INTEROP_ASSERT / #ifdef __cplusplus
        for number, line in enumerate(lines, 1):
            if joined or line.lstrip().startswith('#'):
                if not joined:
                    checks = self._preprocess(line.strip(), number, checks)
                joined = line.endswith('\\')
                code.append('')
            else:
                code.append('' if checks else line)
        for number, line in enumerate(code, 1):
            place = 0
            while place < len(line):
                match = TOKEN.match(line, place)
                if not match:
                    raise HeaderError(f'{header}:{number}: cannot read "{line[place:].strip()}"')
                if match.lastgroup:
                    self.tokens.append((match[0], number))
                place = match.end()

    def _preprocess(self, line: str, number: int, checks: int) -> int:
        word = re.match(r'#\s*(\w+)\s*(.*)', line)
        kind, rest = word[1], word[2].strip()
        if checks:
            return checks + (kind in ('if', 'ifdef', 'ifndef')) - (kind == 'endif')
        if kind in ('ifdef', 'ifndef', 'if'):
            return 1 if rest in ('LIBERA_INTEROP_ASSERT', '__cplusplus') else 0
        if kind == 'define':
            define = re.match(r'(\w+)(\(?)\s*(.*)', rest)
            if PLUMBING.match(define[1]):
                return 0
            try:
                if define[2]:
                    raise HeaderError('')
                self._constant(define[1], self._number(re.findall(r'\w+|<<|\S', define[3]), number), number)
            except HeaderError:
                raise HeaderError(f'{self.header}:{number}: #define {define[1]} is no whole number. A constant is a number; '
                                  'other macros do not belong in the public headers') from None
            self.headers.order.append((self.header, Enum('', [(define[1], self.headers.constants[define[1]])], self._where(number))))
        elif kind not in ('include', 'endif', 'else', 'elif', 'error', 'pragma'):
            raise HeaderError(f'{self.header}:{number}: cannot read "{line}"')
        elif kind == 'pragma' and rest not in ('pack(push, 8)', 'pack(pop)'):
            raise HeaderError(f'{self.header}:{number}: records have pack(push, 8), not "{rest}"')
        return 0

    def _where(self, number=None) -> str:
        return f'{self.header}:{number or self.tokens[min(self.at, len(self.tokens) - 1)][1]}'

    def _constant(self, name: str, value: int, number=None):
        if name in self.headers.constants:
            raise HeaderError(f'{self._where(number)}: {name} is there twice')
        if not -2**31 <= value < 2**32:
            raise HeaderError(f'{self._where(number)}: {name} does not fit 32 bits')
        self.headers.constants[name] = value

    def _number(self, tokens: list, number=None) -> int:
        words = []
        for token in tokens:
            if re.match(r'\d', token):
                words.append(str(int(token.rstrip('uUlL'), 0)))
            elif token in NUMBERS or token in self.headers.constants:
                words.append(str({**NUMBERS, **self.headers.constants}[token]))
            elif token in ('-', '+', '*', '<<', '|', '(', ')'):
                words.append(token)
            else:
                raise HeaderError(f'{self._where(number)}: "{" ".join(tokens)}" is no whole number that can be known here')
        try:
            return int(eval(' '.join(words), {'__builtins__': {}}))  # only numbers and the signs above
        except (SyntaxError, TypeError):
            raise HeaderError(f'{self._where(number)}: "{" ".join(tokens)}" is no number') from None

    def peek(self, ahead=0) -> str:
        return self.tokens[self.at + ahead][0] if self.at + ahead < len(self.tokens) else ''

    def take(self, expected=None) -> str:
        token = self.peek()
        if not token or (expected is not None and token != expected):
            raise HeaderError(f'{self._where()}: "{token or "the end"}" where {expected or "more"} should be')
        self.at += 1
        return token

    def name(self) -> str:
        if not re.match(r'[A-Za-z_]', self.peek()):
            raise HeaderError(f'{self._where()}: "{self.peek()}" where a name should be')
        return self.take()

    def read(self):
        while self.peek():
            begin = self._where()
            if self.peek() == 'typedef':
                self.take()
                item = self._typedef(begin)
            elif self.peek() == 'enum':
                item = self._enum(begin)
                self.take(';')
            elif self.peek() == 'struct' and self.peek(2) == ';':    # struct X; before a use: the record comes later
                item = None
                self.at += 3
            elif self.peek() == 'struct':
                item = self._record(begin)
                self.take(';')
            elif API.match(self.peek()):
                api = self.take()
                item = self._function(begin, api)
            else:
                raise HeaderError(f'{begin}: "{self.peek()}" begins no declaration that is known. A function begins with its export macro')
            if item:
                self.headers.order.append((self.header, item))

    def _typedef(self, begin):
        headers = self.headers
        if self.peek() == 'enum':
            item = self._enum(begin)
            alias = self.name()
            if alias != item.name:
                raise HeaderError(f'{begin}: typedef enum {item.name} has another name, {alias}')
            self.take(';')
            return item
        if self.peek() == 'struct':
            if self.peek(2) == '*' or self.peek(3) == ';':    # typedef struct X* XHandle;  typedef struct X X;
                self.take()
                opaque = self.name()
                headers.opaque.add(opaque)
                if self.peek() == '*':
                    self.take()
                    headers.pointers.add(self.name())
                elif self.name() != opaque:
                    raise HeaderError(f'{begin}: struct {opaque} has another name')
                self.take(';')
                return None
            item = self._record(begin)
            alias = self.name()
            if alias != item.name:
                raise HeaderError(f'{begin}: typedef struct {item.name} has another name, {alias}')
            self.take(';')
            return item
        result = self._type()
        if self.peek() == '(':
            item = self._callback(result, begin)
            self.take(';')
            headers.callbacks[item.name] = item
            return item
        alias = self.name()
        self.take(';')
        if result.stars or result.name not in ('uint64_t', 'uint32_t', 'int32_t'):
            raise HeaderError(f'{begin}: {alias} is another name for something that is no whole number')
        # A result code: typedef int32_t X; and directly after it the enum without a name that has its values.
        if self.peek() == 'enum' and self.peek(1) == '{' and result.name == 'int32_t':
            item = self._enum(begin)
            self.take(';')
            item.name = alias
            headers.enums[alias] = item
            return item
        headers.aliases[alias] = result.name
        return None

    def _enum(self, begin) -> Enum:
        self.take('enum')
        name = self.name() if self.peek() != '{' else ''
        self.take('{')
        members, value = [], -1
        while self.peek() != '}':
            member = self.name()
            if self.peek() == '=':
                self.take()
                words, depth = [], 0
                while depth or self.peek() not in (',', '}'):
                    depth += {'(': 1, ')': -1}.get(self.peek(), 0)
                    words.append(self.take())
                value = self._number(words)
            else:
                value += 1
            self._constant(member, value)
            members.append((member, value))
            if self.peek() != '}':
                self.take(',')
        self.take('}')
        item = Enum(name, members, begin)
        if name:
            self.headers.enums[name] = item
        return item

    def _record(self, begin) -> Record:
        self.take('struct')
        align = 0
        if self.peek() == 'LIBERA_INTEROP_ALIGN':
            self.take()
            self.take('(')
            align = int(self.take())
            self.take(')')
        name = self.name()
        self.take('{')
        members = []
        while self.peek() != '}':
            where, base = self._where(), self._type()
            if self.peek() == '(' and self.peek(1).startswith('LIBERA'):
                callback = self._callback(base, where)
                members.append(Variable(callback.name, Type('void', 1), where, callback))
            else:
                while True:
                    members.append(self._declarator(Type(base.name, base.stars, base.const, [], base.inner), where))
                    if self.peek() != ',':
                        break
                    self.take()
                    base = Type(base.name, 0, base.const)
            self.take(';')
        self.take('}')
        item = Record(name, members, align, begin)
        self.headers.records[name] = item
        return item

    def _type(self) -> Type:
        const = False
        while self.peek() in ('const', 'struct', 'enum'):
            const |= self.take() == 'const'
        result = Type(self.name(), 0, const)
        while self.peek() in ('*', 'const'):
            if self.take() == '*':
                result.stars += 1
            else:
                result.inner += (result.stars,)
        return result

    def _declarator(self, kind: Type, where: str) -> Variable:
        while self.peek() == '*':
            self.take()
            kind.stars += 1
        if self.peek() == '(':    # const uint8_t (*name)[16]: a pointer to rows
            self.take()
            self.take('*')
            name = self.name()
            self.take(')')
            self._extents()
            kind.stars += 1
            return Variable(name, kind, where)
        name = self.name()
        kind.extents = self._extents()
        return Variable(name, kind, where)

    def _extents(self) -> list:
        extents = []
        while self.peek() == '[':
            self.take()
            words = []
            while self.peek() != ']':
                words.append(self.take())
            self.take(']')
            extents.append(self._number(words) if words else None)
        return extents

    def _callback(self, result: Type, begin) -> Function:
        self.take('(')
        self.take('LIBERA_INTEROP_CALL')
        self.take('*')
        name = self.name()
        self.take(')')
        return Function(name, result, self._parameters(), begin)

    def _function(self, begin, api) -> Function:
        result = self._type()
        self.take('LIBERA_INTEROP_CALL')
        name = self.name()
        item = Function(name, result, self._parameters(), begin, api)
        self.take(';')
        return item

    def _parameters(self) -> list:
        self.take('(')
        parameters = []
        if self.peek() == 'void' and self.peek(1) == ')':
            self.take()
        while self.peek() != ')':
            where, base = self._where(), self._type()
            if self.peek() == '(' and self.peek(1) == 'LIBERA_INTEROP_CALL':
                raise HeaderError(f'{where}: a parameter that is a function needs a typedef: typedef ... (LIBERA_INTEROP_CALL* LiberaName)(...)')
            parameters.append(self._declarator(base, where))
            if self.peek() != ')':
                self.take(',')
        self.take(')')
        return parameters


def read(sources: list) -> Headers:
    """sources: (name for messages, text), each after the headers that it includes."""
    headers = Headers()
    for name, text in sources:
        _Reader(headers, name, text).read()
    return headers


def in_include_order(sources: dict) -> list:
    """sources: 'liberafx/Base.h' -> text."""
    ordered = []

    def visit(name):
        if name in ordered or name not in sources:
            return
        for include in re.findall(r'^\s*#\s*include\s*["<](liberafx/[^">]+)[">]', sources[name], re.M):
            visit(include)
        ordered.append(name)
    for name in sorted(sources):
        visit(name)
    return [(name, sources[name]) for name in ordered]

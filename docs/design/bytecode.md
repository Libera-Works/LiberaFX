# LIBERA FX bytecode

## Distribution format

Production exports and Live Preview use the unified `.lfxp` package with the
versioned `LFXP` envelope. The embedded instruction stream documented below
retains its internal `LFXB` signature; it is not an external file, importer or
preview format. Engine integrations load the package through the package host,
not as a standalone program file. The 24-byte package header and existing field
endianness remain unchanged; see [Spawnable Group](spawnable-group.md).
Use matching editor, converter and engine SDK revisions.

## Version 1 (typed values, #144)

The instruction stream has a single layout, version `1`; the loader accepts no other version and has no reader for the
earlier 256-byte record layout (prerelease policy, [format versions](format-versions.md)). Every value
takes exactly its type's width in 4-byte words; the design is
[docs/design/vm-typed-values.md](vm-typed-values.md). All numbers are little endian. Node GUIDs are RFC 4122
bytes (`Guid.TryWriteBytes(bigEndian: true)`).

### Types

| Id | Type | Words | Layout |
| ---: | --- | ---: | --- |
| 1 | Float | 1 | f32. Bool is Float 0/1. |
| 2 | Float2 | 2 | x y |
| 3 | Float3 | 3 | x y z |
| 4 | Float4 | 4 | x y z w. Color (flag) and Quaternion and Location are Float4. |
| 5 | Int32 | 1 | i32 two's complement bits. Enum values are Int32 (flag). |
| 6 | Matrix3x3 | 9 | row-major |
| 7 | Matrix3x4 | 12 | row-major, translation in column 3, implied row (0, 0, 0, 1) |
| 8 | Matrix4x4 | 16 | row-major |

The ids are `LbVmType` / `VmType` in the generated operation tables and `LiberaVmType` in the custom node C ABI (`LiberaValueType` in `LiberaFX.h` is the public parameter type).
Values in the work area and in the constant pool are aligned: Float3, Float4 and matrices to 4 words, Float2 to 2.

### Header (32 bytes)

| Offset | Size | Meaning |
| --- | ---: | --- |
| 0 | 4 | `LFXB` |
| 4 | 2 | Version (`1`) |
| 6 | 2 | Header bytes (`32`) |
| 8 | 4 | Node count, 0 to 10,000 (an empty graph has no nodes) |
| 12 | 4 | Value words: the size of the value area at the start of the work buffer |
| 16 | 4 | Constant words (the `CNST` pool) |
| 20 | 4 | Flags: bit 0 values share space (liveness allocation); other bits zero |
| 24 | 8 | Reserved, zero |

### Blocks

Blocks follow the header in this order. `NODE` through `CLUT` are always present (possibly empty), each as a 4-byte
tag, a u32 payload byte count (a multiple of 4) and the payload. `LFEB`, the optional `LFIO` and `LFLE` follow with
their own headers, unchanged from the earlier layout; the stream ends exactly after `LFLE`.

| Block | Payload |
| --- | --- |
| `NODE` | node count × 16 bytes: nonzero, unique node GUIDs. Authored nodes keep their ids, including matrix nodes. |
| `SMAP` | node count × 16-byte node records (below). |
| `CODE` | The instruction stream (below). |
| `CNST` | constant words × 4 bytes: f32 or i32 bits. It holds every input default; nothing is inline. |
| `VALS` | value records, 12 bytes each (below). |
| `PMAP` | parameter records, 12 bytes each (below). |
| `TYPE` | custom and logical node types, 56 bytes each (below). |
| `CURV` | F-Curve keys, 40 bytes each: four binary64 (time, value, in slope, out slope), interpolation byte (0 step, 1 linear, 2 cubic), seven zero bytes. Times increase strictly per curve; at most 10,000 keys per curve and 100,000 per program. |
| `CLUT` | #270 F-Curve tables: empty, or u32 table count, u32 pool words, 32-byte records (f32 time min, f32 steps per second, f32 unit (a normal power of two), f32 bias, u32 samples (2-8192), u32 bits (8, 16 or 24), u32 first pool word, u32 flags (0, or 1: one step marker bit per sample follows the levels)), then the pool: samples packed low bits first into u32 words. The lookup is in docs/design/vm-speed.md, "F-Curve tables". |
| `LFEB` | Enum branches, as before: enum value, Enum Select and guard records; sources are node indices. |
| `LFIO` | Optional Game I/O ports, as before (a matrix port still names four Float4 row nodes in this stage). Flags byte 66 of a port record: bit 0 Color, bit 1 World (#144 stage 5: a World Position Float3, or a world transform Matrix such as the reserved camera and discontinuity matrices; the runtime subtracts the instance origin on input and adds it on output). |
| `LFLE` | Logical events and every Signal route (custom Signal and logical nodes), sorted by source node and branch. |

**Node record (`SMAP`)**

| Offset | Size | Meaning |
| --- | ---: | --- |
| 0 | 4 | Byte offset of the node's instruction in `CODE`, or `0xffffffff` (no instruction: an alias node) |
| 4 | 4 | Index of the node's first `VALS` record, or `0xffffffff` |
| 8 | 1 | Value count (the node's numeric output ports) |
| 9 | 1 | Kind: 0 operation, 1 alias, 2 custom parameter, 3 custom Signal, 4 logical, 5 F-Curve, 6 enum value, 7 Enum Select, 8 Branch Time, 9 Current Phase, 10 Phase Time, 11 Time |
| 10 | 1 | Flags: bit 0 the first output is a Color |
| 11 | 1 | Signal branch count (custom Signal and logical nodes) |
| 12 | 2 | Enum branch guard id, or `0xffff` |
| 14 | 2 | Reserved, zero |

Instructions appear in `CODE` in node order (offsets increase strictly), so a node only reads values of earlier nodes.
An alias node (Break Vector, Break Matrix of a 3x4 or 4x4) has no instruction: its values point into its source's
value or into the constant pool.

**Value record (`VALS`)**: u32 node index, u8 output port index, u8 type, u8 flags (bit 0 Color, bit 1 Enum), u8 zero,
u32 word offset (bit 31 set: an offset into the constant pool). Records are ordered by node and port; a node's records
are contiguous. A multi-output operation writes one result record and its ports point at the fields
(`LbVmOperations.generated.h` gives the offsets). A custom node's outputs are packed at 4-word steps (output `i`
starts at the sum of the earlier outputs' word counts, each rounded up to 4).

**Parameter record (`PMAP`)**: u32 node index, u8 input slot, u8 type, u8 flags, u8 zero, u32 constant word offset.
Flags: bit 0 Color (RGB ≥ 0, alpha in 0..1), bit 1 connected (the input has a producer, so the constant is masked), bit
2 Enum, bit 3 channel index (each component an integer 0..3). Records are sorted by node, then slot. Slots keep the
numbering of the parameter API: 0 for a constant node's value, 0 and 1 for the A and B inputs of arithmetic, the fill of
a dimension extension and the channels of a mask, and the declared input port index for custom, logical and matrix
nodes. Live parameter edits and `Instance::setParameter` write through this map into the instance's constant copy.

**Type record (`TYPE`)**: 16-byte type GUID, u32 ABI version, u8 kind (2 parameter, 3 Signal, 4 logical), u8 input
count (≤ 16), u8 output count (≤ 8, zero for Signal), u8 branch count (≤ 8), 16 input type ids, 8 output type ids, u16
input Color mask, u8 output Color mask, u8 zero, u32 zero. The loader matches each record against the registered
descriptor (types, widths, colour flags, branch count) once.

### Instructions

Each instruction starts with a u32: `op` (bits 0-15, `LbVmOp`), flags (bits 16-23), operand count (bits 24-31).
Flag bit 0 (#359) is allowed on a table operation, `Curve` and `CallParameter`: only a Select reads the result as one of
its two values, directly or through other instructions with the bit. A wrong result (a division by zero) is then
told only if a Select chooses it ([value-logic.md](value-logic.md)). All other
flags are zero; the loader refuses them.
Operands follow as u32. A **destination** is a work word offset. A **source** is a work word offset, or a constant pool
offset with bit 31 set. A binary operation is 16 bytes.

Table operations (`Editor/Assets/Vm/Operations.json`, ids 1 to `kLbVmOpCount - 1`) take `dst, source...` with exactly one
source per declared input. Their types are fixed by the opcode, so the interpreter needs no width byte. The system
instructions follow the table:

| Op | Operands | Meaning |
| --- | --- | --- |
| `Time` | dst | Float: the evaluation time |
| `PhaseTime` | dst | Float: time since the current phase began |
| `CurrentPhase` | dst | Int32: the current phase index |
| `BranchTime` | dst, guard | Float: the local clock of an enum branch guard |
| `Curve` | dst, time, node, first key, key count, table | Scalar F-Curve sample; time is a source or `0xffffffff` for the evaluation time; node indexes curve overrides; table is a `CLUT` table (then key count is 0) or `0xffffffff` to evaluate the keys (#270) |
| `EnumSelect` | dst, node | Copies the selected case (record in `LFEB`; case sources are nodes, read at their first value) |
| `CallParameter` | node, type, dst, input sources... | A custom parameter node; `dst` receives its packed outputs |
| `CallSignal` | node, type, input sources... | A custom Signal node; its inputs are read when the Signal is dispatched |
| `Logical` | node, type, dst, input sources... | A logical event node (Core descriptors) |

Arithmetic is IEEE binary32 in the order the design states, with no contraction. A division by zero gives 0, Int32
overflow the nearest number, and a non-finite result stays until it leaves the program, where it is 0; the author is told (#581,
[one-vm-source.md](one-vm-source.md), decision B). Matrix, quaternion and
transcendental operations use `LbTypedMath` and `LbDeterministicMath`; a singular inverse or failed decompose writes
zeros and `valid = 0`.

### Work and constants

`Program::workBytes()` covers the value area (`valueWords × 4`), a copy of the constant pool, custom node state, the
logical queue, Signal payloads, branch clocks, event masks and dirty flags. `Program::workAlignment()` is at least 16.
`Program::parameterValueCount()` is the optional caller-owned defaults buffer in doubles (it holds the constant pool,
`ceil(constantWords / 2)` doubles); with it, the instance's constants live there, as before. Without it the
instance reads the constants from the bytecode (copied into the work buffer only when the bytecode is not 4-byte
aligned) and parameter writes are rejected.

### Custom nodes (ABI v2)

A custom node declares up to 16 typed inputs and up to 8 typed outputs (`CustomNodeDescriptor::inputTypes`,
`outputTypes`; Quaternion is Float4; Int32 is allowed). `CustomNodeInvocation` carries `inputSlots` / `outputSlots`
(type, Color flag, words, word offset) and float `inputs` / `outputs`. Each input starts on a 4-word boundary and a
matrix arrives as one row-major value. `constants` holds the input defaults in the same layout. An optional
`functionBatch` entry receives one column pointer per input and output word. The C ABI mirrors this in
`CustomNodes.h`. `abiVersion` stays the node's own version; `structSize` identifies the layout. There is no
v1 shim.

Load programs that contain custom nodes with `Program::load(bytes, size, registry, registryCount, bindings,
bindingCount, out)`. The registry and the per-node bindings array are caller-owned and must outlive the Program. A
parameter callback runs once per node per `updateAsync` on the scheduler worker and must be pure, thread-safe for its
`context`, allocation-free, and write finite outputs. Signal callbacks run only from `dispatchSignal` on the owning
thread; the callback chooses `selectedBranch` and the runtime follows the routes in `LFLE` depth-first, with a shared
instruction budget. Callback state is per Instance in the work buffer, aligned to the descriptor's `stateAlignment`
(16 to 64).

### JSON node metadata

Project node definitions opt in with `runtime: { "kind": "custom", "abiVersion": 1, "execution": "parameter" }` or
`"signal"`. Data ports use Float/FloatX2/FloatX3/FloatX4/Color/Int32/Matrix3x3/Matrix3x4/Matrix4x4 and Signal ports use
type `Signal`. Ordinary project-defined nodes without runtime declarations remain editor-only.

# The C# declarations are generated from the C headers (#607)

Core's C interface (`Core/include/liberafx/*.h`, `renderer/*.h`) is the one definition. `Tools/Write-CSharpDeclarations.py` reads it
and writes `Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs`: every record, enum, constant, callback and function; the
functions and constants stand in one class, `LiberaFx.LiberaNative`. The file uses nothing of Unity, so an own engine in C# takes it as it is (AllowUnsafeBlocks, C# 9).
What an engine adds, such as conversions from its own vectors, stands in files of its own: the records are `partial`.

## Rules

| C | C# |
|---|---|
| `uint32_t`, `double`, ... ; `char` | `uint`, `double`, ... ; `byte` (texts are UTF-8 bytes) |
| `typedef uint64_t LiberaXHandle` | `ulong` |
| `typedef struct X* LiberaXHandle`, `void*`, a callback | `IntPtr` |
| record, enum `LiberaX` | `NativeX`; the members keep their names |
| members of an enum with a name | without the words that all begin with: `LIBERA_VALUE_TYPE_COLOR` is `NativeValueType.Color` |
| enum without a name, `#define` of a number | constants of `LiberaNative`, with the C name |
| `typedef int32_t LiberaResult;` directly followed by its enum | an enum, `NativeResult` |
| array of numbers in a record; of records | `fixed double x[3]`; `x0, x1, ...` |
| `typedef R (LIBERA_INTEROP_CALL* LiberaX)(...)`; a callback in a record | also a delegate type, `NativeX`; `Native<Record><Member>` |

A pointer parameter says by its form what it is, and C# follows:

| C | meaning | C# |
|---|---|---|
| `const T* x`, `const T x[16]` | only read; one or many; NULL where the comment allows it | `T* x` |
| `T x[]`, `T x[16]` | an array that the library writes, or reads and writes; NULL where the comment allows it | `T* x` |
| `T* outX` | one value that comes out | `out T outX` |
| `T* outX`, and `T` begins with `structSize` | one record that comes out; the caller sets its size | `ref T outX` |
| `T* inOutX` | one value that is read and written | `ref T inOutX` |
| `char* x`, `void* x` | a text buffer, a pointer that only one side knows | `byte*`, `IntPtr` |

There is no list of exceptions. **Every other form is refused**, with file, line and what to write instead: a plain `T* x` that is not
`const`, an `int`, a parameter without a name, a callback without a typedef, a function without an export macro, a `T* outX` with a `capacity` behind it.

Whoever does not want an `out` value writes `out _`; NULL needs no form of its own. All parameters and records are blittable: numbers,
pointers and references to them. A call copies nothing, converts nothing and allocates nothing.

## The checked calls of the Unity package

The same tool writes `Plugins/Unity/Runtime/Interop/LiberaCalls.generated.cs` (rules: `Tools/liberatools/csharp_calls.py`): every function
of a host, of a GPU payload and of a render description with arrays and texts instead of pointers. It is for the Unity package alone.

| C | C# |
|---|---|
| the handle in front | left out: `Host`, `Handle` |
| `const uint8_t id[16]` | `byte[] id`; another length is refused before the handle is asked for; null goes through |
| `const T* x, uint32_t width`; `const char* x, uint64_t length` | `T[] x`; `byte[] x` |
| `const T* x` and any other number | both, as they are: one of the number may be several `T` |
| `const char* x` | `string x`, on the stack |
| `T* outX` | `out T x` |
| `uint8_t* bytes, capacity, outSize` | `out byte[] values`: asked for its size first, then copied |

A call of a host returns the `NativeResult`; one of a description throws and names the function. What a game sees (`LiberaFxNative.cs`)
stands on them and keeps by hand only what the header cannot say: a null that is refused, `instance` 0, a cache of names.
`Plugins/Unity/Tests/InteropAnswers.txt` holds what every one of those methods answers to wrong arguments and on a disposed host.

## What the header changes for its readers

The forms are for people first: the declaration alone says whether `values` takes one number or many. Only names of parameters changed,
and `T* x` became `T x[]`; to a C compiler these are the same functions. `LIBERA_INTEROP_ALIGN` stands only where the
members bring that alignment anyway, because .NET has no such word for a struct. The generator computes both layouts, for pointers of
8 and of 4 bytes, and refuses a record in which they differ.

## Why a wrong declaration does not get through

A wrong one corrupts memory and says nothing, so five checks stand behind each other.

1. The reader knows only the C that these headers use. It skips nothing: what it does not know is an error.
2. It writes `Core/tests/Interop/CSharpDeclarationsTests.generated.cpp` too: every size, every offset and the type of every function as
   `static_assert`. The C++ compiler refuses the file when the tool has read something else than the compiler.
3. The .NET test `--csharp-declarations` compares the C# file, as .NET lays it out, with those same numbers and types, and asks the
   library for every function.
4. `Tools/Test-CSharpDeclarations.py` reads the functions in `Core/Source`: one that indexes a parameter which the header calls a
   single value fails.
5. Our own .NET tests hand Core a particle as the generated `NativeRenderParticle` (`Tests/RenderParticles.cs`), never as bytes of a size
   that somebody wrote down. `--csharp-declarations` refuses another call, and holds the editor's `CoreLibrary.RenderParticleDoubles`.

The suite `generated-code` refuses a file that is out of date, and an import of a `libera_` function that somebody writes by hand in
`Plugins/Unity`.

## Library name

`LiberaNative.Library` is `liberafx_native`. With `LIBERA_NATIVE_INTERNAL` it is `__Internal`, for a library linked into the program;
Unity on iOS sets it in the file by itself. `LivePreview.h` belongs to another library, `liberafx_live_preview`, for editors only. Its declarations are
`Plugins/Unity/Editor/Preview/LiberaLivePreviewNative.generated.cs`, so no game has them.

## In Unity

Everything is `internal` in the namespace `LiberaFx`, except the enums: Unity's own API hands `NativeResult` to games. Under
`UNITY_5_3_OR_NEWER` they are therefore in `LiberaFx.Unity`, where they have always been, and nothing changes for users.

A few small records are public in Unity under names of its own (`NativeValue`, `EffectTimeSnapshot`, `FixedStepInfo`, `AtlasFrame`,
`SpriteVertex`, `CoordinateBasis`, `LiberaFxTopologyStatus`). They stay by hand and are cast at the call, `(NativeAtlasFrame*)`; their
sizes and offsets are compared with the generated ones by a test.

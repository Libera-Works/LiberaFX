#!/usr/bin/env python3
"""Tests Tools/Write-CSharpDeclarations.py (#607): what it makes of a header, that other forms are refused with a clear message,
and that no header calls one value what the library writes as an array."""
import importlib.util
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("write_csharp_declarations", ROOT / "Tools" / "Write-CSharpDeclarations.py")
tool = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = tool
spec.loader.exec_module(tool)

BEGIN = """typedef uint64_t LiberaPlayerHandle;
typedef int32_t LiberaResult;
enum { LIBERA_OK = 0, LIBERA_NOT_READY = 7 };
typedef struct LiberaState { uint32_t structSize; uint32_t state; } LiberaState;
typedef struct LiberaPair { double a, b; } LiberaPair;
typedef struct LiberaCard* LiberaCardHandle;
"""


def made(text: str) -> str:
    return tool.render(tool.parse({"liberafx/Test.h": BEGIN + text}), tool.LIBRARIES[0])


def function(parameters: str, result="LiberaResult") -> str:
    text = made(f"LIBERA_INTEROP_API {result} LIBERA_INTEROP_CALL libera_test({parameters});")
    return re.search(r"static extern (.*);\n", text[text.index("libera_test") - 60:])[1]


def call(parameters: str, name="libera_spawnable_host_test", handle="LiberaSpawnableHostHandle host") -> str:
    """The checked call for the Unity package (Tools/liberatools/csharp_calls.py) of one function."""
    headers = tool.parse({"liberafx/Test.h": BEGIN + "typedef uint64_t LiberaSpawnableHostHandle;\ntypedef struct LiberaGpuPayload* LiberaGpuPayloadHandle;\n" +
                          f"LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL {name}({handle}{', ' if parameters else ''}{parameters});"})
    functions = [item for _, item in headers.order if isinstance(item, tool.Function)]
    return tool.csharp_calls.Writer(tool.Rules(headers), tool.safe).render(headers, "", tool.CALL_GROUPS, functions)


class Calls(unittest.TestCase):
    def has(self, text, *parts):
        for part in parts:
            self.assertIn(part, text)

    def test_an_array_with_its_length(self):
        text = call("const uint8_t containerId[16], uint64_t instance, const double* values, uint32_t width")
        self.has(text, "internal NativeResult Test(byte[] containerId, ulong instance, double[] values)",
                 "if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;",
                 "libera_spawnable_host_test(Host, containerIdAt, instance, valuesAt, (uint)(values?.Length ?? 0))")
        self.assertLess(text.index("InvalidArgument"), text.index("(Host,"), "a wrong length is refused before the host is asked for")

    def test_bytes_keep_the_type_of_their_length(self):
        self.has(call("const char* json, uint64_t length"), "Test(byte[] json)", "(ulong)(json?.Length ?? 0)")

    def test_a_number_that_may_be_no_length_is_handed_over(self):
        self.has(call("const float* rows, uint32_t rowCount"), "Test(float[] rows, uint rowCount)", "rowsAt, rowCount)")

    def test_what_comes_out(self):
        self.has(call("uint64_t* outCount"), "Test(out ulong count)", "(Host, out count)")
        self.has(call("LiberaState* outState"), "Test(out NativeState state)", "structSize = (uint)sizeof(NativeState)", "ref state")

    def test_a_copied_text_asks_for_its_size_first(self):
        text = call("uint32_t index, uint8_t* bytes, uint32_t capacity, uint32_t* outSize")
        self.has(text, "Test(uint index, out byte[] values)", "null, 0, out var size)", "if (size == 0) return NativeResult.Ok;", "new byte[(int)size]")
        self.assertLess(text.index("null, 0, out var size"), text.index("new byte["))

    def test_a_description_throws_with_the_name_of_the_function(self):
        text = call("uint32_t index, uint32_t* outCount", "libera_gpu_payload_test", "LiberaGpuPayloadHandle payload")
        self.has(text, "internal uint Test(uint index)", '"libera_gpu_payload_test"', "return count;")

    def test_only_who_takes_a_text_gets_the_helper(self):
        self.assertNotIn("Span<byte> Text(", call("uint32_t index"))
        self.has(call("const char* name"), "Span<byte> Text(", "Test(string name)")

    def test_names(self):
        self.assertEqual([tool.csharp_calls.camel(name) for name in ("fluid2d_settings", "game_property_by_id")], ["Fluid2DSettings", "GamePropertyById"])


class Declarations(unittest.TestCase):
    def test_parameters(self):
        for c, sharp in {
                "LiberaPlayerHandle player, uint32_t on, double x": "ulong player, uint on, double x",
                "const char* name, const LiberaPair* pairs, uint32_t count": "byte* name, NativePair* pairs, uint count",
                "const double matrix[16], float values[]": "double* matrix, float* values",
                "char* destination, uint64_t* outByteCount": "byte* destination, out ulong outByteCount",
                "LiberaPair* out, LiberaPair* inOutPair": "out NativePair @out, ref NativePair inOutPair",
                "LiberaState* outState": "ref NativeState outState",    # structSize is read
                "const LiberaPair** outPairs, const char* const* tags": "out NativePair* outPairs, byte** tags",
                "LiberaCardHandle card, LiberaCardHandle* outCard, void* user": "IntPtr card, out IntPtr outCard, IntPtr user",
                "LiberaResult why": "NativeResult why", "void": ""}.items():
            self.assertEqual(function(c), f"NativeResult libera_test({sharp})")
        self.assertEqual(function("void", "const char*"), "byte* libera_test()")
        self.assertEqual(function("void", "void"), "void libera_test()")

    def test_types(self):
        text = made("""#define LIBERA_NONE 0xFFFFFFFFu
enum { LIBERA_KIND_A = -1, LIBERA_KIND_B };
typedef enum LiberaShape { LIBERA_SHAPE_RING = 1, LIBERA_SHAPE_EVEN_SPHERE } LiberaShape;
typedef struct LiberaAll { LiberaShape shape; float m[2][3]; LiberaPair pairs[2]; const char* text; LiberaPlayerHandle event;
    void(LIBERA_INTEROP_CALL* ended)(void* user, uint32_t* outWhy); } LiberaAll;""")
        for line in ("NotReady = 7,", "const uint LIBERA_NONE = 4294967295;", "const int LIBERA_KIND_A = -1;", "const int LIBERA_KIND_B = 0;",
                     "enum NativeShape : int", "EvenSphere = 2,", "internal NativeShape shape;", "internal fixed float m[6];",
                     "internal NativePair pairs0, pairs1;", "internal byte* text;", "internal ulong @event;", "internal IntPtr ended; // NativeAllEnded",
                     "internal unsafe delegate void NativeAllEnded(IntPtr user, out uint outWhy);"):
            self.assertIn(line, text)
        self.assertNotIn("UnityEngine", text)

    def test_refused(self):
        call = "LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_test({});"
        for text, message in {
                call.format("float* values"): r'Test.h:7: what is values\?.*"values\[\]".*"\*outValues".*"\*inOutValues"',
                call.format("uint32_t* output"): r"what is output\?",
                call.format("uint32_t* outRows, uint64_t capacity"): r'capacity says how many outRows takes, so it is an array: "outRows\[\]"',
                call.format("int count"): r"the type int has no form in C#",
                call.format("uint32_t"): r'"\)" where a name should be',
                call.format("void(LIBERA_INTEROP_CALL* done)(void* user)"): r"needs a typedef",
                call.format("LiberaUnknown* outX"): r"the type LiberaUnknown has no form",
                "LiberaResult LIBERA_INTEROP_CALL libera_test(void);": r"begins with its export macro",
                "LIBERA_OTHER_API void LIBERA_INTEROP_CALL libera_test(void);": r"LIBERA_OTHER_API is not the export macro of liberafx_native",
                "#define LIBERA_NAME \"x\"": r"LIBERA_NAME is no whole number",
                "enum { LIBERA_OK = 1 };": r"LIBERA_OK is there twice",
                "#pragma pack(push, 4)": r"records have pack\(push, 8\)",
                "typedef struct LiberaBad { uint32_t n; double values[]; } LiberaBad;": r"LiberaBad.values has no length",
                "typedef union LiberaBad { uint32_t n; } LiberaBad;": r"liberafx/Test.h:7",
                # .NET knows no alignment of a struct:
                "typedef struct LIBERA_INTEROP_ALIGN(8) LiberaBad { uint32_t n; } LiberaBad;": r"8 bytes in C and 4 in C#.*reserved uint32_t at its end",
                "typedef struct LIBERA_INTEROP_ALIGN(8) LiberaBad { const char* a; uint32_t b, c, d; uint32_t e; } LiberaBad;": r"where a pointer has 4.*Take it away",
        }.items():
            with self.subTest(text), self.assertRaisesRegex(tool.HeaderError, message):
                made(text)

    def test_one_value_is_no_array(self):
        """A parameter that is one value in the header (*outX) is never indexed by the function: C# gives it the room of one."""
        singles, checked = {}, 0
        for _, item in tool.parse(tool.load()).order:
            if isinstance(item, tool.Function) and item.api:
                singles[item.name] = [(index, p.name) for index, p in enumerate(item.parameters) if re.match(r"(out|inOut)([A-Z]|$)", p.name) and not p.type.extents]
        for path in (ROOT / "Core" / "Source").rglob("*.cpp"):
            text = path.read_text(encoding="utf-8")
            for match in re.finditer(r"LIBERA_INTEROP_CALL\s+(libera_\w+)\(([^{};]*)\)\s*\{", text):
                names = [re.sub(r"\[.*", "", part).split()[-1].lstrip("*&") for part in match[2].split(",") if part.strip()]
                body = text[match.end():text.index("\n}", match.end())]
                for index, name in singles.get(match[1], []):
                    checked += 1
                    self.assertIsNone(re.search(rf"(?<![\w.>])({names[index]}\[|{names[index]} \+ )", body),
                                      f"{path.name}: {match[1]} writes {name} as an array: say {name}[] or {name}[3] in the header")
        self.assertGreater(checked, 400)

    def test_unity_declares_nothing_by_hand(self):
        written = {library.target for library in tool.LIBRARIES}
        for path in (ROOT / "Plugins" / "Unity").rglob("*.cs"):
            if path not in written:
                self.assertIsNone(re.search(r"\bextern\b[^;(]*\blibera_\w+\s*\(", path.read_text(encoding="utf-8-sig")),
                                  f"{path.name} declares a function of Core by hand: call LiberaNative.libera_... "
                                  "(python Tools/Write-CSharpDeclarations.py)")


if __name__ == "__main__":
    unittest.main()

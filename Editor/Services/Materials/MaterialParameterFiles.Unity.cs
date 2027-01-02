using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

// Unity: <owner>.hlsl (the names, the reader and the sub graph's function) and <owner>Parameter.shadersubgraph, a Shader Graph
// node with a pick list. LIBERA FX's own are LiberaParams/Parameters.hlsl and LiberaParameter.shadersubgraph. Both come with
// their .meta: the sub graph names the .hlsl by GUID, and graphs name the sub graph by GUID, so these must be the same in
// every checkout. An .hlsl stands alone (the reader is in each, once per shader): the plugin's folder differs by project.
public static partial class MaterialParameterFiles
{
    // The UV channel (TexCoord) an expanded CPU model's copies carry their row in: LiberaFxMaterialParameters.RowChannel.
    private const int UnityRowChannel = 6;
    /// <summary>The sub graph's first entry. Shader Graph falls back to it when a graph names an entry the list lacks.</summary>
    public const string UnityNoParameter = "(no parameter)";

    private const string UnityReader = """
        // In a text shader: give the vertex input `float4 liberaRow : TEXCOORD6;` and, in the vertex function (after
        // UNITY_SETUP_INSTANCE_ID when the shader draws sprites or GPU models),
        //     float4 value = LIBERA_PARAMETER(<owner>, <Name>, v.liberaRow);
        // and pass the value on to the fragment function. Include this file after LiberaSprite.hlsl or LiberaGpuModel.hlsl.
        // A shader that draws sprites with LiberaSprite.hlsl needs this line in its Properties; without it the sprites are plain:
        //     [HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1
        // A model's libera.params/Color in an effect that passes no parameter needs the property
        //     [HideInInspector] _LiberaReadsParameters("", Float) = 1
        // It needs #pragma target 4.5. A parameter the effect does not pass, and a mesh LIBERA FX does not draw, give the default.
        #ifndef LIBERA_PARAMETER_READER
        #define LIBERA_PARAMETER_READER
        // Bound by LIBERA FX for each draw. Layout: x first channel, y float4 per instance, z 1 when the mesh holds one copy per
        // particle (each with its row in TEXCOORD6), w the row of a draw that shows one particle.
        StructuredBuffer<float4> _LiberaParameters;
        float4 _LiberaParameterLayout;

        float4 LiberaParameterRead(float4 row, uint channel, float4 other)
        {
            uint first = (uint)_LiberaParameterLayout.x;
            uint blocks = (uint)_LiberaParameterLayout.y;
        #if defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
        #if defined(LIBERA_SPRITE_INCLUDED)
            if (channel < 20u) return float4(LiberaChannel(channel), LiberaChannel(channel + 1u), LiberaChannel(channel + 2u), LiberaChannel(channel + 3u));
        #elif defined(LIBERA_GPU_MODEL_INCLUDED)
            if (channel < 4u) return LiberaGpuModelCustomData();
        #endif
            uint instance = unity_InstanceID;
            uint block = 0u;
        #else
            uint instance = _LiberaParameterLayout.z > 0.5 ? (uint)(row.x + 0.5) : (uint)_LiberaParameterLayout.w;
            // A model's colour is its first block.
            if (channel < 4u) return blocks > 0u ? _LiberaParameters[instance * blocks] : other;
            uint block = 1u;
        #endif
            if (channel < first) return other;
            block += (channel - first) / 4u;
            return block < blocks ? _LiberaParameters[instance * blocks + block] : other;
        }
        #define LIBERA_PARAMETER(owner, name, row) LiberaParameterRead(row, LIBERA_CHANNEL_##owner##_##name, LIBERA_DEFAULT_##owner##_##name)
        #endif

        """;

    private static IReadOnlyList<(string Name, string Text)> UnityFiles(MaterialParameterList list)
    {
        var entries = new List<(string Name, int Channel, MaterialParameter Parameter)>();
        void Add(MaterialParameterList source)
        {
            for (var index = 0; index < source.Parameters.Count; ++index)
                if (!source.Parameters[index].Retired)
                    entries.Add((source.FullName(source.Parameters[index]), Channel(source, index), source.Parameters[index]));
        }
        // One node offers both lists.
        Add(LiberaMaterialParameters.List);
        if (!Own(list)) Add(list);
        var include = BaseName(list) + ".hlsl";
        var graph = (Own(list) ? "Libera" : list.Owner) + "Parameter.shadersubgraph";
        return
        [
            (include, Names(list, hlsl: true, UnityReader.ReplaceLineEndings("\n"), UnityFunction(list, entries))),
            (include + ".meta", UnityMeta(UnityId(list, "include"), "ShaderIncludeImporter:\n  externalObjects: {}\n")),
            (graph, UnitySubGraph(list, entries)),
            (graph + ".meta", UnityMeta(UnityId(list, "graph"), "ScriptedImporter:\n  internalIDToNameTable: []\n  externalObjects: {}\n" +
                "  serializedVersion: 2\n", "  script: {fileID: 11500000, guid: 60072b568d64c40a485e0fc55012dc9f, type: 3}\n"))
        ];
    }

    private static string UnityMeta(string guid, string importer, string last = "") =>
        $"fileFormatVersion: 2\nguid: {guid}\n{importer}  userData: \n  assetBundleName: \n  assetBundleVariant: \n{last}";

    // The same for the same owner everywhere.
    private static string UnityId(MaterialParameterList list, string key) =>
        Convert.ToHexStringLower(MD5.HashData(Encoding.UTF8.GetBytes($"liberafx/material-parameters/{list.Owner}/{key}")));

    // The sub graph's Custom Function: the entry's channel picks the parameter; -1 is magenta, so a missing name is seen.
    private static string UnityFunction(MaterialParameterList list, IReadOnlyList<(string Name, int Channel, MaterialParameter Parameter)> entries)
    {
        var text = new StringBuilder();
        text.Append("// The sub graph's function: parameter is the entry's channel.\n");
        text.Append($"float4 LiberaParameterOf_{list.Owner}(float parameter, float4 row)\n{{\n");
        foreach (var (name, channel, parameter) in entries)
        {
            var value = string.Join(", ", Enumerable.Range(0, 4).Select(lane => Number(parameter.DefaultLane(lane))));
            text.Append($"    if (parameter == {channel}.0) // {name}\n");
            text.Append($"        return LiberaParameterRead(row, {channel}u, float4({value}));\n");
        }
        text.Append("    return float4(1.0, 0.0, 1.0, 1.0);\n}\n");
        foreach (var type in new[] { "float", "half" })
            text.Append($$"""

                void LiberaParameter_{{list.Owner}}_{{type}}({{type}} Parameter, {{type}}4 Row, out {{type}}4 Value, out {{type}} X, out {{type}} Y, out {{type}} Z, out {{type}} W)
                {
                    Value = LiberaParameterOf_{{list.Owner}}(Parameter, Row);
                    X = Value.x;
                    Y = Value.y;
                    Z = Value.z;
                    W = Value.w;
                }

                """.ReplaceLineEndings("\n"));
        return text.ToString();
    }

    private static string UnitySubGraph(MaterialParameterList list, IReadOnlyList<(string Name, int Channel, MaterialParameter Parameter)> entries)
    {
        const string types = "UnityEditor.ShaderGraph.";
        string Id(string key) => UnityId(list, key);
        JsonObject Ref(string key) => new() { ["m_Id"] = key.Length == 0 ? "" : Id(key) };
        JsonArray Refs(params IEnumerable<string> keys) => new(keys.Select(JsonNode (key) => Ref(key)).ToArray());
        JsonObject Of(string type, string key, int version = 0) => new() { ["m_SGVersion"] = version, ["m_Type"] = types + type, ["m_ObjectId"] = Id(key) };
        JsonObject Rect(double x, double y, double width = 200, double height = 120) =>
            new() { ["serializedVersion"] = "2", ["x"] = x, ["y"] = y, ["width"] = width, ["height"] = height };
        JsonObject With(JsonObject target, params (string Key, JsonNode? Value)[] values)
        {
            foreach (var (key, value) in values) target[key] = value;
            return target;
        }
        JsonObject Node(string type, string key, string name, double x, string[] slots, int version = 0) => With(Of(type, key, version),
            ("m_Group", Ref("")), ("m_Name", name), ("m_DrawState", new JsonObject { ["m_Expanded"] = true, ["m_Position"] = Rect(x, 0) }),
            ("m_Slots", Refs(slots)), ("synonyms", new JsonArray()), ("m_Precision", 0), ("m_PreviewExpanded", false), ("m_DismissedVersion", 0),
            ("m_PreviewMode", 0), ("m_CustomColors", new JsonObject { ["m_SerializableColors"] = new JsonArray() }));
        JsonObject Slot(string key, int id, string name, bool output, double? value = 0)
        {
            JsonNode Value() => value is { } number ? JsonValue.Create(number) : new JsonObject { ["x"] = 0.0, ["y"] = 0.0, ["z"] = 0.0, ["w"] = 0.0 };
            return With(Of(value is null ? "Vector4MaterialSlot" : "Vector1MaterialSlot", key), ("m_Id", id), ("m_DisplayName", name), ("m_SlotType", output ? 1 : 0),
                ("m_Hidden", false), ("m_ShaderOutputName", name), ("m_StageCapability", 3), ("m_Value", Value()), ("m_DefaultValue", Value()), ("m_Labels", new JsonArray()));
        }
        JsonObject Edge(string from, int output, string to, int input) => new()
        {
            ["m_OutputSlot"] = new JsonObject { ["m_Node"] = Ref(from), ["m_SlotId"] = output },
            ["m_InputSlot"] = new JsonObject { ["m_Node"] = Ref(to), ["m_SlotId"] = input }
        };
        // An entry's id is its channel, so ids stay when a parameter is retired; the first entry's id is 1 (0 is the output slot).
        var picks = new List<(int Id, string Name, int Value)> { (1, UnityNoParameter, -1) };
        picks.AddRange(entries.Select(item => (item.Channel + 2, item.Name, item.Channel)));
        string[] lanes = ["X", "Y", "Z", "W"];
        var context = new JsonObject { ["m_Position"] = new JsonObject { ["x"] = 0.0, ["y"] = 0.0 }, ["m_Blocks"] = new JsonArray() };
        var objects = new List<JsonObject>
        {
            With(new JsonObject { ["m_SGVersion"] = 3, ["m_Type"] = types + "GraphData", ["m_ObjectId"] = Id("data") },
                ("m_Properties", new JsonArray()), ("m_Keywords", new JsonArray()), ("m_Dropdowns", Refs("dropdown")), ("m_CategoryData", Refs("category")),
                ("m_Nodes", Refs("pick", "row", "read", "output")), ("m_GroupDatas", new JsonArray()), ("m_StickyNoteDatas", Refs("note")),
                ("m_Edges", new JsonArray([Edge("pick", 0, "read", 0), Edge("row", 0, "read", 1), .. Enumerable.Range(0, 5).Select(index => Edge("read", 2 + index, "output", 1 + index))])),
                ("m_VertexContext", context), ("m_FragmentContext", context.DeepClone()),
                ("m_PreviewData", new JsonObject { ["serializedMesh"] = new JsonObject { ["m_SerializedMesh"] = "{\"mesh\":{\"instanceID\":0}}", ["m_Guid"] = "" }, ["preventRotation"] = false }),
                ("m_Path", "LIBERA FX"), ("m_GraphPrecision", 1), ("m_PreviewMode", 2), ("m_OutputNode", Ref("output")), ("m_SubDatas", new JsonArray()), ("m_ActiveTargets", new JsonArray())),
            With(Of("CategoryData", "category"), ("m_Name", ""), ("m_ChildObjectList", Refs("dropdown"))),
            With(Of("StickyNoteData", "note"), ("m_Title", "Generated"), ("m_Content", Marker), ("m_TextSize", 0), ("m_Theme", 0), ("m_Position", Rect(-250, -160, 400, 120)),
                ("m_Group", Ref(""))),
            With(Of("ShaderDropdown", "dropdown"), ("m_Guid", new JsonObject { ["m_GuidSerialized"] = Guid.ParseExact(Id("dropdown-guid"), "N").ToString("D") }),
                ("m_Name", "Parameter"), ("m_DefaultRefNameVersion", 1), ("m_RefNameGeneratedByDisplayName", "Parameter"), ("m_DefaultReferenceName", "_Parameter"),
                ("m_OverrideReferenceName", ""), ("m_GeneratePropertyBlock", true), ("m_UseCustomSlotLabel", false), ("m_CustomSlotLabel", ""), ("m_DismissedVersion", 0),
                ("m_Entries", new JsonArray(picks.Select(JsonNode (item) => new JsonObject { ["id"] = item.Id, ["displayName"] = item.Name }).ToArray())), ("m_Value", 0)),
            With(Node("DropdownNode", "pick", "Parameter", -250, ["pick.out", .. picks.Select(item => "pick." + item.Id)]), ("m_Dropdown", Ref("dropdown"))),
            Slot("pick.out", 0, "Out", true)
        };
        objects.AddRange(picks.Select(item => Slot("pick." + item.Id, item.Id, item.Name, false, item.Value)));
        objects.Add(With(Node("UVNode", "row", "UV", -500, ["row.out"]), ("m_OutputChannel", UnityRowChannel)));
        objects.Add(Slot("row.out", 0, "Out", true, null));
        string[] slots = ["Parameter", "Row", "Value", .. lanes];
        var function = "LiberaParameter_" + list.Owner;
        objects.Add(With(Node("CustomFunctionNode", "read", function + " (Custom Function)", 0, [.. slots.Select(name => "read." + name)], 1), ("m_SourceType", 0),
            ("m_FunctionName", function), ("m_FunctionSource", Id("include")), ("m_FunctionSourceUsePragmas", false), ("m_FunctionBody", "")));
        objects.AddRange(slots.Select((name, index) => Slot("read." + name, index, name, index >= 2, name is "Row" or "Value" ? null : 0)));
        objects.Add(With(Node("SubGraphOutputNode", "output", "Output", 300, [.. slots.Skip(2).Select(name => "output." + name)]), ("IsFirstSlotValid", true)));
        objects.AddRange(slots.Skip(2).Select((name, index) => Slot("output." + name, index + 1, name, false, name == "Value" ? null : 0)));
        var options = new JsonSerializerOptions { WriteIndented = true, IndentSize = 4, NewLine = "\n", Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
        return string.Join("\n\n", objects.Select(item => item.ToJsonString(options))) + "\n";
    }
}

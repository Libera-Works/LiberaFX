using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #403 a material on a model can read the place in the model, whichever way the model is drawn. The effects are turned, moved and
    /// scaled by another amount along each axis. The material shows the place in the model as a colour. A pixel is right when that place,
    /// put into the world by the particle's own transform, is where the pixel is: so a value of the world, of another particle or of
    /// another effect is wrong. The same for the normal, and for a vertex that the material moves along the model's X axis.
    /// The effects pass no parameters: the shader's mark asks for the copies' rows. An effect that passes some needs no mark, and a
    /// shader that lacks it where it is needed is named in the Console.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private const float SpaceMove = .3f; // along the model's X axis, in mode 2
        private static readonly Quaternion spaceTurn = Quaternion.Euler(20, 35, 15);
        private static readonly Vector3 spaceScale = new Vector3(.5f, .7f, .4f);

        private static IEnumerable<Case> SpaceCases()
        {
            foreach (var renderer in new[] { "cpu", "direct" })
            {
                yield return new Case { name = "Model space, " + renderer + " model", package = "surface-" + renderer + "-model", shader = "Mesh", route = "expanded", space = true };
                yield return new Case { name = "Model space, " + renderer + " model, CPU path", package = "surface-" + renderer + "-model", shader = "Mesh", route = "cpu", gpuChain = false, space = true };
            }
            yield return new Case { name = "Model space, GPU model", package = "surface-gpu-model", shader = "Instances", space = true };
            yield return new Case { name = "Model space, a mesh that uses the row's UV channel", package = "surface-cpu-model", shader = "Mesh", route = "cpu", secondUv = true, space = true };
            yield return new Case { name = "Model space, no mark, the effect passes parameters", package = "glow-cpu-model", shader = "Bare", route = "expanded", space = true };
            yield return new Case { name = "Model space, no mark", package = "surface-cpu-model", shader = "Bare", route = "expanded", space = true, plain = true };
        }

        // Under URP, beside the other graphs: the cases after them go back to the built-in pipeline by themselves.
        private static IEnumerable<Case> SpaceGraphCases()
        {
            foreach (var graph in new[] { "Moved", "Normal" })
            {
                yield return new Case { name = "Model space, URP sub graphs, " + graph, package = "surface-cpu-model", shader = graph, route = "expanded", space = true, graph = true, urp = true };
                yield return new Case { name = "Model space, URP sub graphs, " + graph + ", CPU path", package = "surface-cpu-model", shader = graph, route = "cpu", gpuChain = false, space = true, graph = true, urp = true };
            }
        }

        private static string spaceWarning;

        private static void HearSpace(string message, string stack, LogType type)
        {
            if (type == LogType.Warning && message.Contains("_LiberaReadsParameters")) spaceWarning = message;
        }

        // Mode 0: the place in the model + 0.5. Mode 1: its normal / 2 + 0.5. Mode 2: as 0, on vertices that have moved.
        private static void WriteSpaceShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var name in new[] { "Mesh", "Instances", "Bare" })
            {
                var instances = name == "Instances";
                File.WriteAllText(Folder + "/Space" + name + ".shader", @"Shader ""Hidden/LiberaFxCheck/Space " + name + @""" {
" + (name != "Mesh" ? "" : "Properties { [HideInInspector] _LiberaReadsParameters(\"\", Float) = 1 }\n") + @"SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (instances ? "#pragma multi_compile_instancing\n#pragma instancing_options procedural:LiberaGpuModelSetup\n" : "") + @"#include ""UnityCG.cginc""
" + (instances ? "#include \"" + root + "/LiberaGpuModel.hlsl\"\n" : "") + "#include \"" + root + @"/LiberaParams/ModelSpace.hlsl""
float _LiberaCheckMode;
struct appdata { float4 vertex : POSITION; float3 normal : NORMAL; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float3 place : TEXCOORD0; float3 normal : TEXCOORD1; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.place = LiberaModelPosition(v.vertex.xyz, v.liberaRow);
    o.normal = LiberaModelNormal(v.normal, v.liberaRow);
    float3 moved = o.place + (_LiberaCheckMode > 1.5 ? float3(0.3, 0, 0) : 0);
    if (_LiberaCheckMode > 0.5 && _LiberaCheckMode < 1.5) // there and back
    {
        float3 back = LiberaModelToObjectNormal(o.normal, v.liberaRow);
        if (distance(back, normalize(v.normal)) > 0.001) o.normal = 0;
        o.position = mul(UNITY_MATRIX_VP, mul(LiberaModelToWorld(v.liberaRow), float4(o.place, 1)));
        return o;
    }
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(moved, v.liberaRow), 1));
    return o;
}
float4 frag(v2f i) : SV_Target
{
    return float4((_LiberaCheckMode > 0.5 && _LiberaCheckMode < 1.5 ? i.normal * 0.5 : i.place) + 0.5, 1);
}
ENDCG } } }
");
            }
        }

        // Two unlit graphs with the sub graphs LiberaModelSpace and LiberaModelToObject. Moved: the vertex Position is the place in the model
        // plus 0.3 along X, and the colour is the place + 0.5. Normal: the colour is the normal in the model / 2 + 0.5.
        private static void WriteSpaceGraphs()
        {
            var template = File.ReadAllText(Path.GetFullPath("Packages/com.unity.shadergraph/GraphTemplates/Cross Pipeline/Unlit Simple.shadergraph")).Replace("\r\n", "\n");
            string Block(string descriptor) => Regex.Match(template.Split(new[] { "\n\n" }, StringSplitOptions.None).First(part =>
                part.Contains("ShaderGraph.BlockNode\"") && part.Contains("\"" + descriptor + "\"")), "\"m_ObjectId\": \"([0-9a-f]+)\"").Groups[1].Value;
            string Asset(string name) => AssetDatabase.FindAssets(name).First(guid =>
                AssetDatabase.GUIDToAssetPath(guid).EndsWith("/LiberaParams/" + name + ".shadersubgraph", StringComparison.Ordinal));
            string baseColor = Block("SurfaceDescription.BaseColor"), position = Block("VertexDescription.Position");
            foreach (var moved in new[] { true, false })
            {
                List<string> nodes = new List<string>(), edges = new List<string>(), objects = new List<string>();
                string Id() => Guid.NewGuid().ToString("N");
                string Edge(string from, int output, string to, int input) => "{ \"m_OutputSlot\": { \"m_Node\": { \"m_Id\": \"" + from + "\" }, \"m_SlotId\": " + output +
                    " }, \"m_InputSlot\": { \"m_Node\": { \"m_Id\": \"" + to + "\" }, \"m_SlotId\": " + input + " } }";
                string Node(string type, int version, string name, string more, params (int id, string name, bool output)[] slots)
                {
                    var node = Id();
                    var ids = slots.Select(slot => Id()).ToArray();
                    nodes.Add("{ \"m_Id\": \"" + node + "\" }");
                    objects.Add("{ \"m_SGVersion\": " + version + ", \"m_Type\": \"UnityEditor.ShaderGraph." + type + "\", \"m_ObjectId\": \"" + node + "\", \"m_Group\": { \"m_Id\": \"\" }, " +
                        "\"m_Name\": \"" + name + "\", \"m_DrawState\": { \"m_Expanded\": true, \"m_Position\": { \"serializedVersion\": \"2\", \"x\": 0, \"y\": 0, \"width\": 200, \"height\": 100 } }, " +
                        "\"m_Slots\": [ " + string.Join(", ", ids.Select(id => "{ \"m_Id\": \"" + id + "\" }")) + " ], \"synonyms\": [], \"m_Precision\": 0, \"m_PreviewExpanded\": false, " +
                        "\"m_DismissedVersion\": 0, \"m_PreviewMode\": 0, \"m_CustomColors\": { \"m_SerializableColors\": [] }, " + more + " }");
                    const string zero = "{ \"x\": 0.0, \"y\": 0.0, \"z\": 0.0 }";
                    for (var index = 0; index < slots.Length; ++index)
                        objects.Add("{ \"m_SGVersion\": 0, \"m_Type\": \"UnityEditor.ShaderGraph.Vector3MaterialSlot\", \"m_ObjectId\": \"" + ids[index] + "\", \"m_Id\": " + slots[index].id +
                            ", \"m_DisplayName\": \"" + slots[index].name + "\", \"m_SlotType\": " + (slots[index].output ? 1 : 0) + ", \"m_Hidden\": false, \"m_ShaderOutputName\": \"" +
                            slots[index].name.Replace(" ", "") + "\", \"m_StageCapability\": 3, \"m_Value\": " + zero + ", \"m_DefaultValue\": " + zero + ", \"m_Labels\": [] }");
                    return node;
                }
                string Sub(string name, string guids, string ids, params (int, string, bool)[] slots) => Node("SubGraphNode", 0, name,
                    "\"m_SerializedSubGraph\": \"{\\\"subGraph\\\":{\\\"fileID\\\":-5475051401550479605,\\\"guid\\\":\\\"" + Asset(name) + "\\\",\\\"type\\\":3}}\", " +
                    "\"m_PropertyGuids\": [" + guids + "], \"m_PropertyIds\": [" + ids + "], \"m_Dropdowns\": [], \"m_DropdownSelectedEntries\": []", slots);
                string Step(string name, string body) => Node("CustomFunctionNode", 1, name + " (Custom Function)", "\"m_SourceType\": 1, \"m_FunctionName\": \"" + name +
                    "\", \"m_FunctionSource\": \"\", \"m_FunctionSourceUsePragmas\": false, \"m_FunctionBody\": \"" + body + "\"", (0, "In", false), (1, "Out", true));
                (int, string, bool) place = (1, "Model Position", true), normal = (2, "Model Normal", true);
                var space = Sub("LiberaModelSpace", "", "", place, normal);
                var shown = Step("SpaceShown", moved ? "Out = In + 0.5;" : "Out = In * 0.5 + 0.5;");
                edges.Add(Edge(space, moved ? 1 : 2, shown, 0));
                if (moved)
                {
                    var vertex = Sub("LiberaModelSpace", "", "", place, normal);
                    var move = Step("SpaceMoved", "Out = In + float3(0.3, 0, 0);");
                    // The two inputs of the sub graph file, by their GUIDs.
                    var inputs = Regex.Matches(File.ReadAllText(Path.GetFullPath(AssetDatabase.GUIDToAssetPath(Asset("LiberaModelToObject")))), "\"m_GuidSerialized\": \"([0-9a-f-]+)\"");
                    Require(inputs.Count == 2, "LiberaModelToObject has two inputs.");
                    var back = Sub("LiberaModelToObject", string.Join(", ", inputs.Cast<Match>().Select(input => "\"" + input.Groups[1].Value + "\"")), "1001, 1002",
                        (1001, "Model Position", false), (1, "Position", true));
                    edges.Add(Edge(vertex, 1, move, 0));
                    edges.Add(Edge(move, 1, back, 1001));
                    edges.Add(Edge(back, 1, position, 0));
                }
                var toColor = new Regex("\"m_Id\": \"[0-9a-f]+\"(\\s*\\},\\s*)\"m_SlotId\": \\d+(\\s*\\},\\s*\"m_InputSlot\": \\{\\s*\"m_Node\": \\{\\s*\"m_Id\": \"" + baseColor + "\")");
                Require(toColor.Matches(template).Count == 1, "The graph template has one edge to Base Color.");
                var text = toColor.Replace(template, "\"m_Id\": \"" + shown + "\"$1\"m_SlotId\": 1$2");
                // The mark: a Float property with this reference name, as the guide says.
                var mark = Id();
                objects.Add("{ \"m_SGVersion\": 1, \"m_Type\": \"UnityEditor.ShaderGraph.Internal.Vector1ShaderProperty\", \"m_ObjectId\": \"" + mark + "\", \"m_Guid\": { \"m_GuidSerialized\": \"" +
                    Guid.NewGuid().ToString("D") + "\" }, \"m_Name\": \"Reads LIBERA FX\", \"m_DefaultRefNameVersion\": 1, \"m_RefNameGeneratedByDisplayName\": \"Reads LIBERA FX\", " +
                    "\"m_DefaultReferenceName\": \"_Reads_LIBERA_FX\", \"m_OverrideReferenceName\": \"_LiberaReadsParameters\", \"m_GeneratePropertyBlock\": true, \"m_UseCustomSlotLabel\": false, " +
                    "\"m_CustomSlotLabel\": \"\", \"m_DismissedVersion\": 0, \"m_Precision\": 0, \"overrideHLSLDeclaration\": false, \"hlslDeclarationOverride\": 0, \"m_Hidden\": false, " +
                    "\"m_Value\": 1.0, \"m_FloatType\": 0, \"m_RangeValues\": { \"x\": 0.0, \"y\": 1.0 } }");
                text = new Regex("\"m_Properties\": \\[").Replace(text, "\"m_Properties\": [ { \"m_Id\": \"" + mark + "\" },", 1);
                text = new Regex("\"m_ChildObjectList\": \\[").Replace(text, "\"m_ChildObjectList\": [ { \"m_Id\": \"" + mark + "\" },", 1);
                text = new Regex("\"m_Nodes\": \\[").Replace(text, "\"m_Nodes\": [ " + string.Join(", ", nodes) + ",", 1);
                text = new Regex("\"m_Edges\": \\[").Replace(text, "\"m_Edges\": [ " + string.Join(", ", edges) + ",", 1);
                File.WriteAllText(Folder + "/Space" + (moved ? "Moved" : "Normal") + ".shadergraph", text.TrimEnd('\n') + "\n\n" + string.Join("\n\n", objects) + "\n");
            }
        }

        private static void VerifySpace(Case item, LiberaFxEffect[] components)
        {
            if (item.route != null)
                foreach (var component in components)
                {
                    var renderer = component.RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                    Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
                }
            Application.logMessageReceived -= HearSpace;
            var told = spaceWarning;
            spaceWarning = null;
            Check(told != null == item.plain, item.name + ": the Console " + (told != null ? "names the missing mark: " + told : "does not name a missing mark"));
            if (item.plain) return;
            if (item.graph)
            {
                // Its place is read in the pixel, where the vertex has moved already.
                Pixels(item, 0, (at, color) => item.shader == "Normal" ? Outward(color) : Placed(item, at, new Color(color.r - SpaceMove, color.g, color.b), SpaceMove));
                return;
            }
            Pixels(item, 0, (at, color) => Placed(item, at, color, 0));
            Pixels(item, 1, (at, color) => Outward(color));
            Pixels(item, 2, (at, color) => Placed(item, at, color, SpaceMove));
        }

        // The place in the model is on the cube, and the transform of a particle that lives now puts it at the pixel.
        private static bool Placed(Case item, Vector2 at, Color color, float move)
        {
            var place = new Vector3(color.r - .5f, color.g - .5f, color.b - .5f);
            var reach = Mathf.Max(Mathf.Abs(place.x), Mathf.Abs(place.y), Mathf.Abs(place.z));
            if (Mathf.Abs(reach - .5f) > .005f) return false;
            place.x += move;
            for (var index = 0; index < places.Length; ++index)
            {
                var effect = Matrix4x4.TRS(new Vector3(places[index], 0, 0), spaceTurn, spaceScale);
                var world = effect.MultiplyPoint3x4(place);
                var up = effect.MultiplyVector(Vector3.up); // the way of a particle in a second
                var height = (at.y - world.y) / up.y;
                if (Mathf.Abs(at.x - world.x - height * up.x) > .01f) continue;
                if (item.package.Contains("direct"))
                {
                    if (Mathf.Abs(height) < .02f) return true; // one model, at its effect
                    continue;
                }
                var played = (CheckFrame + 1.5f - index * Younger) / 60; // as in Height
                if (height > -.05f && height < 4 && Mathf.Abs(Mathf.DeltaAngle(0, (played - height) * 360)) < .06f * 360) return true;
            }
            return false;
        }

        // One of the cube's six normals, of a face that is turned to the camera.
        private static bool Outward(Color color)
        {
            var normal = new Vector3(color.r - .5f, color.g - .5f, color.b - .5f) * 2;
            var nearest = new Vector3(Mathf.Round(normal.x), Mathf.Round(normal.y), Mathf.Round(normal.z));
            return (normal - nearest).magnitude < .01f && Mathf.Abs(nearest.sqrMagnitude - 1) < .01f && (spaceTurn * nearest).z < 0;
        }
    }
}

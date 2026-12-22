using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #380 LIBERA FX's own box grows from one metre to three over its base in the first second, and the material's wired Color goes from
    /// red to green; its texture is blue (Tests/MaterialParameterFixtures.LiveShapes.cs). So every pixel is (0, 1, 1), and the lowest box
    /// stands on its place: a mesh, a pivot or a material that stayed as it was made shows.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private static IEnumerable<Case> LiveCases()
        {
            // World.Pair: the four effects start together, and the view is that of the pictures all three engines draw.
            foreach (var renderer in new[] { "cpu", "direct", "gpu" })
                yield return new Case { name = "shape-live-" + renderer, package = "shape-live-" + renderer, world = World.Pair, live = true,
                    shader = renderer == "gpu" ? "Instances" : "Mesh" };
        }

        private static void WriteLiveShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var instances in new[] { false, true })
                File.WriteAllText(Folder + "/Live" + (instances ? "Instances" : "Mesh") + ".shader", @"Shader ""Hidden/LiberaFxCheck/Live " + (instances ? "Instances" : "Mesh") + @""" {
Properties { _Shown("""", Vector) = (1, 0, 0, 1) _Albedo("""", 2D) = ""black"" {} }
SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (!instances ? "" : "#pragma multi_compile_instancing\n#pragma instancing_options procedural:LiberaGpuModelSetup\n") + @"#include ""UnityCG.cginc""
" + (!instances ? "" : "#include \"" + root + "/LiberaGpuModel.hlsl\"\n") + @"float4 _Shown;
sampler2D _Albedo;
struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    o.uv = v.uv;
    return o;
}
float4 frag(v2f i) : SV_Target { return float4(_Shown.rgb + tex2D(_Albedo, i.uv).rgb, 1); }
ENDCG } } }
");
        }

        private static void BeginLive(Case item)
        {
            var path = Folder + "/Live" + item.shader + ".shader";
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            Require(shader && shader.isSupported && !ShaderUtil.ShaderHasError(shader), path + " compiles");
            var material = new Material(shader);
            owned.Add(material);
            var blue = new Texture2D(4, 4, TextureFormat.RGBA32, false, true);
            blue.SetPixels(Enumerable.Repeat(Color.blue, 16).ToArray());
            blue.Apply();
            owned.Add(blue);
            var bindings = Bindings(item.package, Cube(false), material);
            FieldInfo Field(string name) => typeof(LiberaFxUnityBindingAsset).GetField(name, BindingFlags.NonPublic | BindingFlags.Instance);
            ((LiberaFxUnityMaterialBinding[])Field("materials").GetValue(bindings))[0].parameterMappings = new[]
            {
                new LiberaFxUnityMaterialPropertyBinding { authoredName = "Color", unityPropertyName = "_Shown" },
                new LiberaFxUnityMaterialPropertyBinding { authoredName = "Albedo", unityPropertyName = "_Albedo" }
            };
            Field("renderAssets").SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Game/LiberaTests/T_Blue", texture = blue } });
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
        }

        private static void VerifyLive(Case item)
        {
            var shown = WorldPicture(item.name);
            var other = shown.Count(color => color.a > .5f && (color.r > .05f || color.g < .95f || color.b < .95f));
            Check(other == 0, item.name + ": " + other + " pixels without the wired colour and the texture");
            var foot = item.package.EndsWith("direct", StringComparison.Ordinal) ? 0 : .75f; // the youngest particle's age: it rises one metre a second
            foreach (var place in places)
            {
                var column = Mathf.FloorToInt((place + 4) * 64);
                var rows = Enumerable.Range(0, Size).Where(y => shown[y * Size + column].a > .5f).ToArray(); // from the lowest, at -1 m
                Check(rows.Length > 0, item.name + ": drawn at " + place);
                if (rows.Length == 0) continue;
                float low = rows[0] / 64f - 1, high = (rows[rows.Length - 1] + 1) / 64f - 1;
                report += item.name + ": from " + low.ToString("F2") + " to " + high.ToString("F2") + " m\n";
                Check(Math.Abs(low - foot) < .1f, item.name + ": the box at " + place + " stands at " + foot + " m (" + low + ")");
                Check(high - low > 2.95f, item.name + ": the box at " + place + " is three metres high (" + low + " to " + high + ")");
            }
        }
    }
}

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #351 a movement in a texture, played by a material of the project on an Engine Model (docs/site/vertex-animation.md, "Textures that you have already"): a
    /// strip of 18 vertices and a texture of 18 x 8 texels, made here, on turned and smaller effects. The shaders are those of the guide, and show (U, V, place in
    /// the movement) as their colour. Each pixel must be where the texture puts that point of the strip, for a particle that lives now: so the movement turns
    /// and shrinks with its particle, however the model is drawn. Each particle has its own place: its age / lifetime, and once more with its random number added.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private const int StripColumns = 9, StripFrames = 8;
        private const float StripScale = .7f;

        private static IEnumerable<Case> StripCases()
        {
            foreach (var spread in new[] { false, true })
            {
                var how = spread ? ", an own start" : "";
                yield return new Case { name = "Vertex texture, CPU model" + how, package = "parameters-cpu-model", shader = "Mesh", route = "expanded", world = World.Pair, strip = true, spread = spread };
                yield return new Case { name = "Vertex texture, CPU model, CPU path" + how, package = "parameters-cpu-model", shader = "Mesh", route = "cpu", gpuChain = false, world = World.Pair, strip = true, spread = spread };
                yield return new Case { name = "Vertex texture, GPU model" + how, package = "parameters-gpu-model", shader = "Instances", world = World.Pair, strip = true, spread = spread };
            }
        }

        private static void WriteStripShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var name in new[] { "Mesh", "Instances" })
            {
                var instances = name == "Instances";
                File.WriteAllText(Folder + "/Strip" + name + ".shader", @"Shader ""Hidden/LiberaFxCheck/Strip " + name + @""" {
Properties { _Movement(""Movement"", 2D) = ""black"" {} _Frames(""Frames"", Float) = 8 _Spread(""Own start"", Float) = 0 }
SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (instances ? "#pragma multi_compile_instancing\n#pragma instancing_options procedural:LiberaGpuModelSetup\n" : "") + @"#include ""UnityCG.cginc""
" + (instances ? "#include \"" + root + "/LiberaGpuModel.hlsl\"\n" : "") + "#include \"" + root + "/LiberaParams/Parameters.hlsl\"\n#include \"" + root + @"/LiberaParams/ModelSpace.hlsl""
sampler2D _Movement;
float _Frames, _Spread;
struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 column : TEXCOORD1; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float2 uv : TEXCOORD0; nointerpolation float place : TEXCOORD1; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    float4 time = LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow); // age, age / lifetime, lifetime, random number
    o.place = frac(time.y + time.w * _Spread);
    float frame = o.place * _Frames, first = floor(frame);
    float3 a = tex2Dlod(_Movement, float4(v.column.x, (first + 0.5) / _Frames, 0, 0)).xyz;
    float3 b = tex2Dlod(_Movement, float4(v.column.x, (fmod(first + 1, _Frames) + 0.5) / _Frames, 0, 0)).xyz;
    float3 position = LiberaModelPosition(v.vertex.xyz, v.liberaRow) + lerp(a, b, frame - first);
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(position, v.liberaRow), 1));
    o.uv = v.uv;
    return o;
}
float4 frag(v2f i) : SV_Target { return float4(i.uv, i.place, 1); }
ENDCG } } }
");
            }
        }

        // Metres, in the model's space. The left edge rests.
        private static Vector3 StripOffset(int column, int frame)
        {
            var weight = column / (StripColumns - 1f);
            var turn = 2 * Mathf.PI * frame / StripFrames;
            var later = turn - 2 * Mathf.PI * weight;
            return new Vector3(.1f * Mathf.Cos(turn), .25f * Mathf.Sin(later), .3f * Mathf.Cos(later)) * weight;
        }

        // The offset that the texture gives between its columns and frames.
        private static Vector3 StripOffset(float u, float place)
        {
            var column = Mathf.Clamp((int)(u * (StripColumns - 1)), 0, StripColumns - 2);
            var part = u * (StripColumns - 1) - column;
            int frame = (int)(place * StripFrames) % StripFrames, next = (frame + 1) % StripFrames;
            return Vector3.Lerp(Vector3.Lerp(StripOffset(column, frame), StripOffset(column + 1, frame), part),
                Vector3.Lerp(StripOffset(column, next), StripOffset(column + 1, next), part), place * StripFrames - (int)(place * StripFrames));
        }

        private static void BeginStrip(Case item)
        {
            // One metre long and 0.4 m high. The second UV is the middle of the vertex's own column in the texture.
            var ids = Enumerable.Range(0, StripColumns * 2).ToArray();
            var mesh = new Mesh { name = "Strip" };
            mesh.vertices = ids.Select(id => new Vector3(id / 2 / (StripColumns - 1f) - .5f, id % 2 * .4f - .2f, 0)).ToArray();
            mesh.normals = ids.Select(id => Vector3.back).ToArray();
            mesh.uv = ids.Select(id => new Vector2(id / 2 / (StripColumns - 1f), id % 2)).ToArray();
            mesh.uv2 = ids.Select(id => new Vector2((id + .5f) / ids.Length, 0)).ToArray();
            mesh.triangles = Enumerable.Range(0, StripColumns - 1).SelectMany(column => new[] { 0, 1, 3, 0, 3, 2 }.Select(corner => column * 2 + corner)).ToArray();
            owned.Add(mesh);
            var texture = new Texture2D(ids.Length, StripFrames, TextureFormat.RGBAFloat, false, true) { filterMode = FilterMode.Point };
            for (var frame = 0; frame < StripFrames; ++frame)
                foreach (var id in ids)
                {
                    var moved = StripOffset(id / 2, frame);
                    texture.SetPixel(id, frame, new Color(moved.x, moved.y, moved.z));
                }
            texture.Apply();
            owned.Add(texture);
            var path = Folder + "/Strip" + item.shader + ".shader";
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            Require(shader && shader.isSupported && !ShaderUtil.ShaderHasError(shader), path + " compiles: " +
                (shader ? string.Join("; ", ShaderUtil.GetShaderMessages(shader).Select(message => message.message)) : "no shader"));
            var material = new Material(shader);
            owned.Add(material);
            material.SetTexture("_Movement", texture);
            material.SetFloat("_Spread", item.spread ? 1 : 0);
            var bindings = Bindings(item.package, mesh, material); // in place of the cube
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
        }

        private static void VerifyStrip(Case item, LiberaFxEffect[] components)
        {
            if (item.route != null)
                foreach (var component in components)
                {
                    var renderer = component.RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                    Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
                }
            var picture = WorldPicture(item.name);
            Vector2 up = spaceTurn * Vector3.up * StripScale; // the way of a particle in a second
            int drawn = 0, wrong = 0;
            var first = "";
            var starts = new Dictionary<(int effect, int particle), float>();
            for (var y = 0; y < Size; ++y)
                for (var x = 0; x < Size; ++x)
                {
                    var color = picture[y * Size + x];
                    if (color.a < .5f) continue;
                    ++drawn;
                    var point = spaceTurn * (new Vector3(color.r - .5f, color.g * .4f - .2f, 0) + StripOffset(color.r, color.b)) * StripScale;
                    var at = new Vector2((x + .5f) / 64 - 4, (y + .5f) / 64 - 1);
                    var found = false;
                    for (var index = 0; index < places.Length && !found; ++index)
                    {
                        var way = at - new Vector2(places[index] + point.x, point.y);
                        var age = Vector2.Dot(way, up) / up.sqrMagnitude;
                        var second = Mathf.RoundToInt(age - .75f);
                        if (second < 0 || second > 1 || Mathf.Abs(age - .75f - second) > .06f || (way - up * age).magnitude > .03f) continue;
                        var startPlace = Mathf.Repeat(color.b - (.75f + second) / 4, 1);
                        if (!item.spread && Mathf.Min(startPlace, 1 - startPlace) > .02f) continue;
                        starts[(index, second)] = startPlace;
                        found = true;
                    }
                    if (!found && wrong++ == 0) first = color + " at " + at.ToString("F3");
                }
            report += item.name + ": " + drawn + " pixels, " + wrong + " wrong " + first + ", starts " + string.Join(" ", starts.Values.Select(value => value.ToString("F3"))) + "\n";
            Check(drawn > 4000, item.name + ": the strips draw (" + drawn + " pixels)");
            Check(wrong < drawn * .002f, item.name + ": " + wrong + " of " + drawn + " pixels are not where the texture puts them, the first " + first);
            Check(starts.Count == 8, item.name + ": two particles of each effect (" + starts.Count + ")");
            if (item.spread) Check(starts.Values.Select(value => Mathf.RoundToInt(value * 50)).Distinct().Count() >= 2, item.name + ": the particles start at different places");
        }
    }
}

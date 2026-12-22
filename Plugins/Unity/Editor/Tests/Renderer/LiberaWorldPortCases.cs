using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #375 (docs/design/material-axes.md): the world ports. In the world-* packages World Offset and World Direction are both the
    /// way from the particle to one place, Marker, in effect axes and metres. The effects are turned, scaled and moved. The material
    /// adds each to the world position the engine gives it: it must arrive at the marker (green, else red). With the offset
    /// added to the vertices every particle stands at the marker, and a camera that sees the marker alone still draws it: the
    /// box of the draw holds the moved vertices. The shadow of a GPU Model moves with a ShadowCaster pass that adds the offset too.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private enum World { None, Ways, Bent, Shadow, Pair }
        private const float MarkerView = .9f; // half the height of the view that has the markers alone
        private static readonly Vector3 marker = new Vector3(-.5f, 3.5f, 1.5f); // Tests/MaterialParameterFixtures.cs, WorldMarker
        private static readonly int MarkersId = Shader.PropertyToID("_LiberaCheckMarkers"), BendId = Shader.PropertyToID("_LiberaCheckBend");
        // The picture all three engines draw (Tools/engine-capture-pairs.json, "world-ports"): a turn that is no engine's own, as (x, y, z, w)
        // in effect axes. The Unreal and Godot tests have it in their axes.
        private static readonly Quaternion pairTurn = new Quaternion(.2f, .3f, .1f, .92736185f);
        private static ShadowQuality savedShadows;
        private static float savedShadowDistance;

        private static IEnumerable<Case> WorldCases()
        {
            foreach (var world in new[] { World.Ways, World.Bent })
            {
                // Not "World ports": on Windows its pictures would have the file names of the pair's below.
                var what = world == World.Ways ? "Both ports, " : "World Offset moves the vertices, ";
                yield return new Case { name = what + "CPU sprite", package = "world-cpu-sprite", shader = "Sprite", world = world };
                yield return new Case { name = what + "CPU sprite, CPU path", package = "world-cpu-sprite", shader = "Sprite", world = world, gpuChain = false };
                yield return new Case { name = what + "CPU model", package = "world-cpu-model", shader = "Mesh", world = world, route = "expanded" };
                yield return new Case { name = what + "CPU model, CPU path", package = "world-cpu-model", shader = "Mesh", world = world, route = "cpu", gpuChain = false };
                yield return new Case { name = what + "GPU sprite", package = "world-gpu-sprite", shader = "Sprite", world = world };
                yield return new Case { name = what + "GPU model", package = "world-gpu-model", shader = "Instances", world = world };
            }
            foreach (var renderer in new[] { "cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model", "cpu-shape", "direct-shape", "gpu-shape" }) // the shapes: #380
                yield return new Case { name = "world-ports-" + renderer, package = "world-" + renderer, world = World.Pair,
                    shader = renderer.EndsWith("sprite", StringComparison.Ordinal) ? "Sprite" : renderer.StartsWith("gpu", StringComparison.Ordinal) ? "Instances" : "Mesh" };
            yield return new Case { name = "World Offset moves the shadow, GPU model", package = "world-gpu-model", shader = "Instances", world = World.Shadow };
        }

        private static void WriteWorldShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var (name, include, setup) in new[] { ("Sprite", "LiberaSprite.hlsl", "LiberaSpriteSetup"),
                ("Instances", "LiberaGpuModel.hlsl", "LiberaGpuModelSetup"), ("Mesh", null, null) })
            {
                var instancing = include == null ? "" : "#pragma multi_compile_instancing\n#pragma instancing_options procedural:" + setup + "\n";
                var common = @"#include ""UnityCG.cginc""
" + (include == null ? "" : "#include \"" + root + "/" + include + "\"\n") + "#include \"" + root + @"/LiberaParams/Parameters.hlsl""
float _LiberaCheckBend;
float4 _LiberaCheckMarkers[4];
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
";
                File.WriteAllText(Folder + "/World" + name + ".shader", @"Shader ""Hidden/LiberaFxCheck/World " + name + @""" {
" + (include != null ? "" : "Properties { [HideInInspector] _LiberaReadsParameters(\"\", Float) = 1 }\n") + @"SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + instancing + common + @"struct v2f { float4 position : SV_POSITION; float3 offset : TEXCOORD0; float3 direction : TEXCOORD1; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    float3 world = mul(unity_ObjectToWorld, float4(v.vertex.xyz, 1)).xyz;
    float3 offset = LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz;
    o.offset = world + offset;
    o.direction = world + LIBERA_PARAMETER(libera, WorldDirection, v.liberaRow).xyz;
    o.position = UnityWorldToClipPos(world + offset * _LiberaCheckBend);
    if (_LiberaCheckBend < 0) // the pair: half the way, a quarter by each port
    {
        o.direction = LIBERA_PARAMETER(libera, WorldDirection, v.liberaRow).xyz;
        o.position = UnityWorldToClipPos(world + (offset + o.direction) * 0.25);
    }
    return o;
}
bool arrives(float3 place)
{
    float nearest = 1e9;
    for (int index = 0; index < 4; ++index) nearest = min(nearest, distance(place, _LiberaCheckMarkers[index].xyz));
    return nearest < 0.5; // a cube of half a metre, corner to centre: 0.44
}
float4 frag(v2f i) : SV_Target
{
    if (_LiberaCheckBend < 0) return float4(0.5 + i.direction / 8, 1); // the pair: World Direction in effect axes
    return arrives(i.offset) && arrives(i.direction) ? float4(0, 1, 0, 1) : float4(1, 0, 0, 1);
}
ENDCG }
" + (name != "Instances" ? "" : @"Pass { Tags { ""LightMode""=""ShadowCaster"" } Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
#pragma multi_compile_shadowcaster
" + instancing + common + @"float4 vert(appdata v) : SV_POSITION
{
    UNITY_SETUP_INSTANCE_ID(v);
    float3 world = mul(unity_ObjectToWorld, float4(v.vertex.xyz, 1)).xyz;
    world += LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz * _LiberaCheckBend;
    return UnityApplyLinearShadowBias(UnityWorldToClipPos(world));
}
float4 frag() : SV_Target { return 0; }
ENDCG }
") + "} }\n");
            }
        }

        private static void BeginWorld(Case item)
        {
            Shader.SetGlobalVectorArray(MarkersId, places.Select(place => (Vector4)(marker + new Vector3(place, 0, 0))).ToArray());
            Shader.SetGlobalFloat(BendId, item.world == World.Ways ? 0 : item.world == World.Pair ? -1 : 1);
            if (item.world == World.Bent)
            {
                camera.transform.position = new Vector3(places[1] + marker.x, marker.y, -20);
                camera.orthographicSize = MarkerView;
            }
            if (item.world != World.Shadow) return;
            savedShadows = QualitySettings.shadows;
            savedShadowDistance = QualitySettings.shadowDistance;
            QualitySettings.shadows = ShadowQuality.All;
            QualitySettings.shadowDistance = 60;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = Color.black;
            var wall = new Material(Shader.Find("Legacy Shaders/Diffuse")) { color = Color.white };
            owned.Add(wall);
            Plane(5, wall);
            var light = new GameObject("World port light").AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.Hard;
            light.transform.rotation = Quaternion.LookRotation(new Vector3(0, -.3f, 1));
            effects.Add(light.gameObject);
        }

        private static void EndWorld()
        {
            camera.transform.position = new Vector3(0, 3, -20);
            camera.orthographicSize = 4;
            if (cases[step].world != World.Shadow) return;
            QualitySettings.shadows = savedShadows;
            QualitySettings.shadowDistance = savedShadowDistance;
        }

        private static void VerifyWorld(Case item, LiberaFxSpawnableComponent[] components)
        {
            if (item.route != null)
                foreach (var component in components)
                {
                    var renderer = component.RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                    Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
                }
            if (item.package == "world-cpu-sprite" && item.gpuChain)
            {
                LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                Check(batches == 1 && members == places.Length, item.name + ": one batch of four effects (" + batches + " batches, " + members + " members)");
            }
            var shown = WorldPicture(item.name);
            if (item.world == World.Shadow)
            {
                float At(Color[] picture, float x, float y) => picture[Mathf.FloorToInt((y + 1) * 64) * Size + Mathf.FloorToInt((x + 4) * 64)].g;
                Shader.SetGlobalFloat(BendId, 0);
                var still = WorldPicture(item.name + ", not moved");
                foreach (var place in places)
                {
                    // The marker is 3.5 m before the wall and the light falls 0.3 m a metre.
                    float x = place + marker.x, y = marker.y - .3f * (5 - marker.z), dark = At(shown, x, y), lit = At(still, x, y);
                    Check(lit > .2f && dark < lit * .5f, item.name + ": the shadow of the moved model at " + x.ToString("F1") + ", " + y.ToString("F2") + " (" + dark + " against " + lit + ")");
                }
                return;
            }
            if (item.world == World.Pair)
            {
                var drawn = shown.Count(color => color.a > .5f);
                report += item.name + ": " + drawn + " pixels\n";
                Check(drawn > 1000, item.name + ": drawn (" + drawn + " pixels)");
                return;
            }
            int green = 0, red = 0;
            foreach (var color in shown)
            {
                if (color.a < .5f) continue;
                if (color.g > .5f) ++green; else ++red;
            }
            report += item.name + ": " + green + " green, " + red + " red pixels\n";
            Check(red == 0, item.name + ": " + red + " pixels whose way does not end at the marker");
            Check(green > (item.world == World.Bent ? 1000 : 4 * 200), item.name + ": drawn (" + green + " pixels)");
            if (item.world != World.Bent) return;
            // The same view has none of the particles where they are: a box around those alone would have hidden the draw.
            Shader.SetGlobalFloat(BendId, 0);
            var outside = WorldPicture(item.name + ", not moved").Count(color => color.a > .5f);
            Check(outside == 0, item.name + ": the unmoved particles are outside this view (" + outside + " pixels)");
        }

        private static Color[] WorldPicture(string name)
        {
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            LiberaTestCapture.Save(image, name.Replace(", ", " ").Replace(' ', '-'));
            var pixels = image.GetPixels();
            UnityEngine.Object.DestroyImmediate(image);
            return pixels;
        }
    }
}

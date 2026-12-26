using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #342: only the material decides how a draw blends. Every renderer (CPU, GPU and Direct Draw; sprite, model, metaball
    /// and ribbon) draws green with an opaque, a masked, an alpha and an additive Engine Material, and with a Procedural Material of
    /// each blend (#343; #548: also with an opacity of 1.5 and -0.5, which stay as they are on this target with floats), between a blue backdrop and a red plane that adds its colour after everything else. Opaque and
    /// masked hide the plane (they write depth), the others show it through; a one-sided model is one layer, a two-sided two. A
    /// sprite lit from the camera's side is green, one lit from behind is black: its lit side faces the camera. The
    /// fixtures are the surface-* packages (Tests/MaterialParameterFixtures.Surfaces.cs). Under the built-in pipeline and URP.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private enum Surface { None, Opaque, OpaqueOneSided, Masked, Alpha, Additive, AlphaTwoSided, ProceduralAlpha, ProceduralAdditive, ProceduralOver, ProceduralUnder, ProceduralOveradd, ProceduralUnderadd, ProceduralBright, ProceduralPlain, ProceduralPlainunder, ProceduralPlainadd, ProceduralPlainaddover, ProceduralTint, ProceduralTintover, ProceduralTintunder, ProceduralOpaque, ProceduralMasked, ProceduralCut, ProceduralCorner, LitFront, LitBehind, MetaballDefault }
        private const int SurfaceFrame = 90;
        private static readonly Color backdrop = new Color(0, 0, .5f, 1), late = new Color(.25f, 0, 0, 1);

        private static IEnumerable<Case> SurfaceCases()
        {
            foreach (var urp in new[] { false, true })
                foreach (var renderer in new[] { "cpu-sprite", "cpu-model", "cpu-metaball", "gpu-sprite", "gpu-model", "gpu-metaball", "gpu-ribbon",
                    "direct-sprite", "direct-model", "direct-metaball", "direct-ribbon" })
                    foreach (Surface surface in Enum.GetValues(typeof(Surface)))
                    {
                        if (surface >= Surface.ProceduralOveradd && surface <= Surface.ProceduralBright && !(renderer is "cpu-sprite" or "cpu-model" or "gpu-model") ||
                            surface >= Surface.ProceduralPlain && surface <= Surface.ProceduralPlainaddover && !(renderer == "direct-sprite" || renderer == "direct-ribbon" && surface <= Surface.ProceduralPlainunder) ||
                            surface >= Surface.ProceduralTint && surface <= Surface.ProceduralTintunder && !(renderer is "cpu-metaball" or "gpu-metaball")) continue; // no fixture
                        if (surface == Surface.None || surface == Surface.MetaballDefault || surface >= Surface.ProceduralCut && !renderer.EndsWith("sprite", StringComparison.Ordinal) ||
                            surface == Surface.AlphaTwoSided && !renderer.EndsWith("model", StringComparison.Ordinal) ||
                            surface == Surface.OpaqueOneSided && (renderer.EndsWith("model", StringComparison.Ordinal) || renderer.EndsWith("metaball", StringComparison.Ordinal))) continue;
                        yield return new Case
                        {
                            name = (urp ? "URP, " : "") + renderer + ", " + surface, surface = surface, urp = urp,
                            package = "surface-" + renderer + (surface == Surface.ProceduralAlpha ? "-alpha" : surface >= Surface.ProceduralAdditive && surface <= Surface.ProceduralCorner ? "-" + surface.ToString().Substring(10).ToLowerInvariant() : ""),
                            shader = renderer.EndsWith("sprite", StringComparison.Ordinal) ? "Sprite" : renderer == "gpu-model" ? "Instances" : "Mesh"
                        };
                    }
            // URP Deferred draws an opaque material in a forward pass only if the pass is UniversalForwardOnly: with UniversalForward
            // LIBERA FX's own opaque materials would be missing.
            foreach (var package in new[] { "cpu-sprite-opaque", "cpu-sprite-masked", "gpu-sprite-opaque", "cpu-model-opaque", "gpu-model-opaque",
                "gpu-metaball-opaque", "cpu-metaball", "gpu-metaball" })
                yield return new Case
                {
                    name = "URP Deferred, " + package, urp = true, deferred = true, package = "surface-" + package, shader = "Mesh",
                    surface = package.EndsWith("metaball", StringComparison.Ordinal) ? Surface.MetaballDefault
                        : package.EndsWith("masked", StringComparison.Ordinal) ? Surface.ProceduralMasked : Surface.ProceduralOpaque
                };
        }

        private static string SurfaceShader(string name) => "Hidden/LiberaFxCheck/Surface " + name;

        private static void WriteSurfaceShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var (name, include, setup) in new[] { ("Sprite", "LiberaSprite.hlsl", "LiberaSpriteSetup"),
                ("Instances", "LiberaGpuModel.hlsl", "LiberaGpuModelSetup"), ("Mesh", null, null) })
                File.WriteAllText(Folder + "/Surface" + name + ".shader", @"Shader """ + SurfaceShader(name) + @""" {
Properties { _Shown("""", Vector) = (0, 0.5, 0, 0.5) _Source("""", Float) = 1 _Target("""", Float) = 0 _Write("""", Float) = 1 _Sides("""", Float) = 2 _Holes("""", Float) = 0 _Closed("""", Float) = 0 _Light("""", Vector) = (0, 0, 0, 0) }
SubShader { Pass { Blend [_Source] [_Target] ZWrite [_Write] Cull [_Sides] CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (include == null ? "" : "#pragma multi_compile_instancing\n#pragma instancing_options procedural:" + setup + "\n") + @"#include ""UnityCG.cginc""
" + (include == null ? "" : "#include \"" + root + "/" + include + "\"\n") + @"float4 _Shown;
float _Holes;
float _Closed;
float4 _Light;
struct appdata { float4 vertex : POSITION; float3 normal : NORMAL; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float away : TEXCOORD0; float light : TEXCOORD1; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    float3 normal = normalize(mul((float3x3)unity_ObjectToWorld, v.normal));
    o.away = dot(normal, -UNITY_MATRIX_V[2].xyz);
    o.light = _Light.w > 0.5 ? saturate(dot(normal, _Light.xyz)) : 1; // a one-sided lit material's diffuse light
    return o;
}
float4 frag(v2f i) : SV_Target
{
    float4 position = i.position;
    if (_Closed > 0.5 && i.away > 0.05) return 1; // the inside of a closed shape
    if (_Holes > 0.5) clip(frac(position.x / 16) - 0.5);
    return float4(_Shown.rgb * i.light, _Shown.a);
}
ENDCG } } }
");
        }

        private static Material SurfaceMaterial(string shader, Color color, BlendMode source, BlendMode destination, bool write, int queue, CullMode sides)
        {
            var material = new Material(Shader.Find(SurfaceShader(shader))) { renderQueue = queue };
            material.SetVector("_Shown", color);
            material.SetFloat("_Source", (float)source);
            material.SetFloat("_Target", (float)destination);
            material.SetFloat("_Write", write ? 1 : 0);
            material.SetFloat("_Sides", (float)sides);
            owned.Add(material);
            return material;
        }

        private static void Plane(float z, Material material)
        {
            var plane = GameObject.CreatePrimitive(PrimitiveType.Quad);
            plane.transform.position = new Vector3(0, 3, z);
            plane.transform.localScale = Vector3.one * 20;
            plane.GetComponent<MeshRenderer>().sharedMaterial = material;
            effects.Add(plane);
        }

        private static void BeginSurface(Case item)
        {
            Plane(5, SurfaceMaterial("Mesh", backdrop, BlendMode.One, BlendMode.Zero, true, (int)RenderQueue.Background, CullMode.Off));
            Plane(4, SurfaceMaterial("Mesh", late, BlendMode.One, BlendMode.One, false, (int)RenderQueue.Transparent + 100, CullMode.Off));
            var closed = item.package.Contains("model") || item.package.Contains("metaball");
            var sides = item.surface == Surface.OpaqueOneSided || item.surface >= Surface.LitFront && item.surface <= Surface.LitBehind || closed && item.surface != Surface.AlphaTwoSided ? CullMode.Back : CullMode.Off;
            var green = new Color(0, .5f, 0, .5f);
            var material = item.surface == Surface.Opaque || item.surface == Surface.OpaqueOneSided || item.surface >= Surface.LitFront ? SurfaceMaterial(item.shader, green, BlendMode.One, BlendMode.Zero, true, (int)RenderQueue.Geometry, sides)
                : item.surface == Surface.Masked ? SurfaceMaterial(item.shader, green, BlendMode.One, BlendMode.Zero, true, (int)RenderQueue.AlphaTest, sides)
                : item.surface == Surface.Additive ? SurfaceMaterial(item.shader, green, BlendMode.One, BlendMode.One, false, (int)RenderQueue.Transparent, sides)
                : SurfaceMaterial(item.shader, green, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha, false, (int)RenderQueue.Transparent, sides);
            if (item.surface == Surface.MetaballDefault) // unlit: its ambient light is all of it
            {
                owned.Add(material = new Material(Shader.Find("Libera/Metaball")));
                material.SetColor("_Color", new Color(0, Mathf.LinearToGammaSpace(.5f), 0, 1)); // a Color property is sRGB
                material.SetFloat("_Ambient", 1);
            }
            material.SetFloat("_Closed", sides == CullMode.Back && closed ? 1 : 0);
            if (item.surface == Surface.LitFront || item.surface == Surface.LitBehind)
            {
                var light = camera.transform.forward * (item.surface == Surface.LitFront ? -1 : 1);
                material.SetVector("_Light", new Vector4(light.x, light.y, light.z, 1));
            }
            material.SetFloat("_Holes", item.surface == Surface.Masked ? 1 : 0);
            var bindings = Bindings(item.package, Cube(false), material);
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
            start(0);
        }

        // #343: opacity rises with U over a sprite (0.4 wide, a Direct Draw 1); pixels below the cutoff 0.25 are left out, the others are there.
        private static void CutEdge(Case item, Color[] pixels, Color around)
        {
            const float pixel = 8f / Size;
            var width = item.package.Contains("direct") ? 1 : .4f;
            var seen = 0;
            foreach (var place in places)
            {
                var first = float.MaxValue;
                for (var index = 0; index < pixels.Length; ++index)
                {
                    var u = ((index % Size + .5f) * pixel - 4 - place) / width + .5f;
                    if (Math.Abs(u - .5f) < 1 && !Near(pixels[index], around.r, around.g, around.b)) first = Math.Min(first, u);
                }
                if (first > 2) continue; // a later effect without a particle yet
                ++seen;
                Check(first > .249f && first - pixel / width < .251f, item.name + ": the cut edge at " + place + " is at U = 0.25, the first pixel at " + first);
            }
            Check(seen >= 2, item.name + ": " + seen + " sprites with a cut edge");
        }

        // The opacity is U x V with the cutoff 0.25: a sprite's lowest row (V = 1) shows 3/4 of its width, its highest (V near 0.25)
        // almost nothing. V = 0 is the top of a sprite, as in Unreal and Godot.
        private static void Corner(Case item, Color[] pixels, Color around)
        {
            const float pixel = 8f / Size;
            var width = item.package.Contains("direct") ? 1 : .4f;
            var seen = 0;
            foreach (var place in places)
            {
                var rows = new List<int>(); // drawn pixels of each row, from the lowest
                for (var y = 0; y < Size; ++y)
                {
                    var count = 0;
                    for (var x = 0; x < Size; ++x)
                        if (Math.Abs((x + .5f) * pixel - 4 - place) < width && !Near(pixels[y * Size + x], around.r, around.g, around.b)) ++count;
                    if (count > 0) rows.Add(count);
                }
                if (rows.Count == 0) continue; // a later effect without a particle yet
                ++seen;
                var full = width / pixel;
                Check(rows[0] > .6f * full && rows[rows.Count - 1] < .4f * full,
                    item.name + ": the sprite at " + place + " is wide at the bottom: " + rows[0] + " pixels there, " + rows[rows.Count - 1] + " at the top, of " + full);
            }
            Check(seen >= 2, item.name + ": " + seen + " sprites with a cut corner");
        }

        // Every pixel is the two planes, or green the way its material blends.
        private static void VerifySurface(Case item)
        {
            var around = backdrop + late;
            Vector3 expected;
            switch (item.surface)
            {
                case Surface.Opaque:
                case Surface.OpaqueOneSided:
                case Surface.LitFront:
                case Surface.MetaballDefault:
                case Surface.ProceduralOpaque:
                case Surface.ProceduralMasked:
                case Surface.ProceduralCut:
                case Surface.ProceduralCorner:
                case Surface.Masked: expected = new Vector3(0, .5f, 0); break;
                case Surface.LitBehind: expected = Vector3.zero; break;
                case Surface.Additive: expected = new Vector3(.25f, .5f, .5f); break;
                case Surface.AlphaTwoSided: expected = new Vector3(.25f, .375f, .125f); break;
                case Surface.ProceduralOver: // opacity 1.5
                case Surface.ProceduralTintover: // #567: from the colour of the Render Graph
                case Surface.ProceduralPlain: expected = new Vector3(.25f, .75f, -.25f); break;
                case Surface.ProceduralUnder: // opacity -0.5
                case Surface.ProceduralTintunder:
                case Surface.ProceduralPlainunder: expected = new Vector3(.25f, -.25f, .75f); break;
                case Surface.ProceduralPlainaddover:
                case Surface.ProceduralOveradd: expected = new Vector3(.25f, .75f, .5f); break;
                case Surface.ProceduralUnderadd: expected = new Vector3(.25f, 0, .25f); break; // blue 0.5
                case Surface.ProceduralBright: expected = new Vector3(.25f, .8f, .25f); break;
                case Surface.ProceduralPlainadd: // the built-in sprite material that adds, opacity 0.5
                case Surface.ProceduralAdditive: expected = new Vector3(.25f, .25f, .5f); break; // opacity 0.5
                default: expected = new Vector3(.25f, .25f, .25f); break;
            }
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            var pixels = image.GetPixels();
            Object.DestroyImmediate(image);
            int drawn = 0, wrong = 0;
            string first = null;
            for (var index = 0; index < pixels.Length; ++index)
            {
                var color = pixels[index];
                if (Near(color, around.r, around.g, around.b)) continue;
                ++drawn;
                var hole = item.surface == Surface.Masked && index % Size % 16 < 8;
                if (!hole && Near(color, expected.x, expected.y, expected.z)) continue;
                ++wrong;
                first ??= "at " + index % Size + ", " + index / Size + " " + color.ToString("F3");
            }
            if (item.surface == Surface.ProceduralCut) CutEdge(item, pixels, around);
            if (item.surface == Surface.ProceduralCorner) Corner(item, pixels, around);
            report += item.name + ": " + drawn + " pixels, " + wrong + " wrong " + first + "\n";
            Check(drawn > 90, item.name + ": the effects draw (" + drawn + " pixels)");
            Check(wrong == 0, item.name + ": " + wrong + " of " + drawn + " pixels do not blend as the material says " + expected.ToString("F3") + ", the first " + first);
        }
    }
}

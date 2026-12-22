using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #375 (docs/site/material-parameters.md, "UV"): what an engine material sees in Unity, one picture for each row of the guide. An image file
    /// that Unity imported is upright with the mesh's own UV on a sprite, on a model that Unity imported and on a ribbon that runs to
    /// the right. LIBERA FX's V grows down on a sprite; Unity's grows up. So a flow of (0, 1) moves a picture up only with
    /// float2(uv.x, 1 - uv.y), on the sprite and on the imported model.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private const float UvFlow = .25f;
        private static readonly int UvModeId = Shader.PropertyToID("_LiberaCheckUvMode"), UvFlowId = Shader.PropertyToID("_LiberaCheckUvFlow");

        private static IEnumerable<Case> UvCases()
        {
            foreach (var renderer in new[] { "cpu-sprite", "gpu-sprite", "cpu-model", "gpu-model", "direct-ribbon" })
                yield return new Case { name = "UV, " + renderer, package = "surface-" + renderer, uv = true,
                    shader = renderer.EndsWith("sprite", StringComparison.Ordinal) ? "Sprite" : renderer == "gpu-model" ? "Instances" : "Mesh" };
        }

        // The image: red and green in its upper half, blue and white in its lower. The model: a square of 0.4 m that faces the camera.
        private static void WriteUvAssets()
        {
            var image = new Texture2D(64, 64, TextureFormat.RGBA32, false);
            for (var y = 0; y < 64; ++y) // SetPixel starts at the image's lowest row
                for (var x = 0; x < 64; ++x)
                    image.SetPixel(x, y, y >= 32 ? x < 32 ? Color.red : Color.green : x < 32 ? Color.blue : Color.white);
            File.WriteAllBytes(Folder + "/Uv.png", image.EncodeToPNG());
            Object.DestroyImmediate(image);
            File.WriteAllText(Folder + "/UvSquare.obj", "o Square\nv -0.2 -0.2 0\nv 0.2 -0.2 0\nv 0.2 0.2 0\nv -0.2 0.2 0\n" +
                "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\nf 1/1/1 2/2/1 3/3/1 4/4/1\n");
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var (name, include, setup) in new[] { ("Sprite", "LiberaSprite.hlsl", "LiberaSpriteSetup"),
                ("Instances", "LiberaGpuModel.hlsl", "LiberaGpuModelSetup"), ("Mesh", null, null) })
                File.WriteAllText(Folder + "/Uv" + name + ".shader", @"Shader ""Hidden/LiberaFxCheck/Uv " + name + @""" {
Properties { _Image("""", 2D) = ""black"" {} }
SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (include == null ? "" : "#pragma multi_compile_instancing\n#pragma instancing_options procedural:" + setup + "\n") + @"#include ""UnityCG.cginc""
" + (include == null ? "" : "#include \"" + root + "/" + include + "\"\n") + @"sampler2D _Image;
float _LiberaCheckUvMode, _LiberaCheckUvFlow;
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
float4 frag(v2f i) : SV_Target
{
    float2 uv = i.uv;
    if (fmod(_LiberaCheckUvMode, 2) > 0.5) uv = float2(uv.x, 1 - uv.y); // the guide's line
    if (_LiberaCheckUvMode < 1.5) return float4(tex2D(_Image, uv).rgb, 1);
    uv += float2(0, _LiberaCheckUvFlow);
    return uv.y > 0.5 && uv.y < 0.75 ? 1 : float4(0.2, 0, 0, 1); // a band across the picture
}
ENDCG } } }
");
        }

        private static void BeginUv(Case item)
        {
            var importer = (TextureImporter)AssetImporter.GetAtPath(Folder + "/Uv.png");
            if (importer.mipmapEnabled || importer.sRGBTexture)
            {
                importer.mipmapEnabled = importer.sRGBTexture = false;
                importer.filterMode = FilterMode.Point;
                importer.textureCompression = TextureImporterCompression.Uncompressed;
                importer.SaveAndReimport();
            }
            var model = (ModelImporter)AssetImporter.GetAtPath(Folder + "/UvSquare.obj");
            if (!model.isReadable)
            {
                model.isReadable = true;
                model.SaveAndReimport();
            }
            var path = Folder + "/Uv" + item.shader + ".shader";
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            Require(shader && shader.isSupported && !ShaderUtil.ShaderHasError(shader), path + " compiles");
            var material = new Material(shader);
            material.SetTexture("_Image", AssetDatabase.LoadAssetAtPath<Texture2D>(Folder + "/Uv.png"));
            owned.Add(material);
            var square = Object.Instantiate(AssetDatabase.LoadAllAssetsAtPath(Folder + "/UvSquare.obj").OfType<Mesh>().First());
            owned.Add(square);
            var bindings = Bindings(item.package, square, material);
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
            start(0);
        }

        private static void VerifyUv(Case item)
        {
            var ribbon = item.package.EndsWith("ribbon", StringComparison.Ordinal); // from its effect one metre to the right
            var left = places[1] + (ribbon ? .25f : -.1f);
            Color[] Look(string what, float mode, float flow)
            {
                Shader.SetGlobalFloat(UvModeId, mode);
                Shader.SetGlobalFloat(UvFlowId, flow);
                return WorldPicture(item.name + ", " + what);
            }
            var own = Look("own UV", 0, 0);
            var turned = Look("1 - v", 1, 0);
            var (low, high) = Tallest(own, left);
            Check(high - low >= 20, item.name + ": drawn (" + (high - low) + " pixels high)");
            if (high - low < 20) return;
            Color At(Color[] picture, float height) => picture[(int)Mathf.Lerp(low, high, height) * Size + Mathf.FloorToInt((left + 4) * 64)];
            bool Upper(Color color) => color.b < .5f && (color.r > .5f || color.g > .5f); // the model importer may mirror U
            Check(Upper(At(own, .75f)) && !Upper(At(own, .25f)), item.name + ": an image of Unity is upright with the mesh's UV (" + At(own, .75f) + " over " + At(own, .25f) + ")");
            Check(!Upper(At(turned, .75f)) && Upper(At(turned, .25f)), item.name + ": the image is upside down with 1 - v (" + At(turned, .75f) + " over " + At(turned, .25f) + ")");
            // How far a flow of (0, 1/4) moves the band, in parts of the picture's height.
            float Band(Color[] picture)
            {
                var rows = Enumerable.Range(low, high - low).Where(y => picture[y * Size + Mathf.FloorToInt((left + 4) * 64)].b > .5f).ToArray();
                return rows.Length == 0 ? float.NaN : (float)(rows.Average() - low) / (high - low);
            }
            var plain = Band(Look("own UV, flow", 2, UvFlow)) - Band(Look("own UV, no flow", 2, 0));
            var line = Band(Look("1 - v, flow", 3, UvFlow)) - Band(Look("1 - v, no flow", 3, 0));
            report += item.name + ": a flow of (0, 0.25) moves the picture by " + plain.ToString("F3") + ", with 1 - v by " + line.ToString("F3") + " of its height\n";
            Check(Math.Abs(plain + UvFlow) < .06f, item.name + ": with the mesh's UV a flow of (0, 0.25) moves the picture down (" + plain + ")");
            Check(Math.Abs(line - UvFlow) < .06f, item.name + ": with 1 - v it moves the picture up (" + line + ")");
        }

        // The rows [low, high) of the tallest drawn piece at world x.
        private static (int low, int high) Tallest(Color[] picture, float x)
        {
            var best = (low: 0, high: 0);
            var first = -1;
            for (var y = 0; y <= Size; ++y)
            {
                var lit = y < Size && picture[y * Size + Mathf.FloorToInt((x + 4) * 64)].a > .5f;
                if (lit && first < 0) first = y;
                if (lit || first < 0) continue;
                if (y - first > best.high - best.low) best = (first, y);
                first = -1;
            }
            return best;
        }
    }
}

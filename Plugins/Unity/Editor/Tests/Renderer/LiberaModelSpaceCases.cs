using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #403 a material on a model can read the place in the model, whichever way the model is drawn. The effects are turned, moved and
    /// scaled by another amount along each axis. The material shows the place in the model as a colour. A pixel is right when that place,
    /// put into the world by the particle's own transform, is where the pixel is: so a value of the world, of another particle or of
    /// another effect is wrong. The same for the normal, and for a vertex that the material moves along the model's X axis.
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
        }

        // Mode 0: the place in the model + 0.5. Mode 1: its normal / 2 + 0.5. Mode 2: as 0, on vertices that have moved.
        private static void WriteSpaceShaders()
        {
            var root = AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
            foreach (var name in new[] { "Mesh", "Instances" })
            {
                var instances = name == "Instances";
                File.WriteAllText(Folder + "/Space" + name + ".shader", @"Shader ""Hidden/LiberaFxCheck/Space " + name + @""" {
" + (instances ? "" : "Properties { [HideInInspector] _LiberaReadsParameters(\"\", Float) = 1 }\n") + @"SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + (instances ? "#pragma multi_compile_instancing\n#pragma instancing_options procedural:LiberaGpuModelSetup\n" : "") + @"#include ""UnityCG.cginc""
" + (instances ? "#include \"" + root + "/LiberaGpuModel.hlsl\"\n" : "") + "#include \"" + root + @"/LiberaParams/Parameters.hlsl""
float _LiberaCheckMode;
struct appdata { float4 vertex : POSITION; float3 normal : NORMAL; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float3 place : TEXCOORD0; float3 normal : TEXCOORD1; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.place = v.vertex.xyz;
    o.normal = v.normal;
    float3 moved = o.place + (_LiberaCheckMode > 1.5 ? float3(0.3, 0, 0) : 0);
    o.position = UnityObjectToClipPos(float4(moved, 1));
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

        private static void VerifySpace(Case item, LiberaFxEffect[] components)
        {
            if (item.route != null)
                foreach (var component in components)
                {
                    var renderer = component.RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                    Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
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

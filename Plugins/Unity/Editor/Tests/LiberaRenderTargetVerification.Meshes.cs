using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #132 (post-process.md §5 R4): renderers that draw into a slot with their own material's shader
    // (LiberaFxRenderTargetMeshDraw). Hand-made submissions on the slot mechanics view (-8..8, looking down +z):
    // Libera/Procedural quads (the CPU model / ribbon / metaball procedural material) with the slot blend and per-renderer
    // overrides in target.order, mixed with a sprite in the same slot, the depth test against the opaque cube, and a
    // Libera/Metaball surface (the metaball default material); none of them may reach the scene colour. The packages
    // (Names: direct-model-, gpu-model-, direct-ribbon- and cpu-engine-distortion) bind their engine assets here; the
    // metaball packages (direct- and gpu-metaball-distortion) draw the built-in Libera/Metaball surface and need none.
    public static partial class LiberaRenderTargetVerification
    {
        const string CubeIdentity = "/Engine/BasicShapes/Cube.Cube";
        const string RibbonTextureIdentity = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture";
        // RenderTargetMeshFixtures.EngineMaterialPath (Tests/RenderTargetMeshFixtures.cs).
        const string EngineMaterialIdentity = "/Game/LiberaTests/M_SlotSprite";

        static void MeshSlotChecks(string pipeline)
        {
            LiberaFxRenderTargetSlots.SetSlotDefinitions(SlotJson);
            camera.transform.position = new Vector3(0, 0, -20);
            camera.orthographicSize = 8;
            var owner = new GameObject("Slot meshes");
            var occluder = GameObject.CreatePrimitive(PrimitiveType.Cube);
            occluder.transform.position = new Vector3(4, -4, -5);
            occluder.transform.localScale = new Vector3(8, 8, 1);
            var quad = Quad();
            var submissions = new List<LiberaFxRenderSubmission>();
            var materials = new List<Material>();
            var sprites = new List<LiberaFxRenderTargetSprites>();
            try
            {
                var procedural = Shader.Find("Libera/Procedural");
                var metaball = Shader.Find("Libera/Metaball");
                Require(procedural && metaball, "The Libera/Procedural and Libera/Metaball shaders.");
                // Created out of order: target.order decides the order within the slot.
                Mesh(submissions, materials, owner, procedural, quad, 1, "Multiply", new Vector3(-4, 4), new Color(.5f, .5f, .5f, .5f));
                Mesh(submissions, materials, owner, procedural, quad, 0, null, new Vector3(-4, 4), new Color(.5f, .5f, .5f, 1));
                Mesh(submissions, materials, owner, procedural, quad, 1, "Max", new Vector3(4, 4), new Color(.6f, .1f, .6f, .6f));
                Sprite(sprites, owner, "Test", 0, null, new Vector3(4, 4), new Color(.2f, .2f, .2f, .2f));
                Mesh(submissions, materials, owner, procedural, quad, 0, null, new Vector3(4, -4), Color.white);
                Mesh(submissions, materials, owner, metaball, quad, 0, null, new Vector3(-4, -4), Color.white);
                Render(pipeline + "-meshes-1");
                var scene = Render(pipeline + "-meshes-2");
                var test = Read(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Test"), pipeline + "-slot-meshes");
                Expect(pipeline, "Own-shader draws: Add then Multiply (dst x src) in target.order", At(test, -4, 4), new Color(.25f, .25f, .25f, .5f));
                Expect(pipeline, "A sprite then an own-shader Max in the same slot", At(test, 4, 4), new Color(.6f, .2f, .6f, .6f));
                Expect(pipeline, "An own-shader draw behind the opaque cube is depth-tested away", At(test, 4, -4), Color.clear);
                var surface = At(test, -4, -4);
                var line = pipeline + ": the metaball material writes its lit colour: " + surface;
                report += line + "\n";
                // At least the ambient term (0.25 of white), alpha 1.
                Check(surface.r > .2f && Mathf.Abs(surface.r - surface.g) < .02f && surface.a > .99f, line);
                var lit = 0;
                foreach (var pixel in scene)
                    if (pixel.r + pixel.g + pixel.b > 6) lit++;
                // Only the grey occluder cube reaches the scene (a quarter of the view, about 64 x 64 pixels).
                Check(lit < Size * Size / 4 + Size * 2, pipeline + ": own-shader slot draws never reach the scene (" + lit + " lit pixels).");
            }
            finally
            {
                foreach (var submission in submissions) submission.Dispose();
                foreach (var sprite in sprites) sprite.Dispose();
                foreach (var material in materials) Object.DestroyImmediate(material);
                foreach (var buffer in buffers) buffer.Release();
                buffers.Clear();
                Object.DestroyImmediate(quad);
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(occluder);
                LiberaFxRenderTargetSlots.SetSlotDefinitions(null);
                LiberaFxRenderTargetSlots.AutoCreateDefaultSlots = false;
                LiberaFxRenderTargetSlots.AutoCreateDefaultSlots = true;
            }
        }

        // A Render Texture target as Core resolves it: the slot, its order and an optional blend override.
        static LiberaFxDrawSort SlotSort(string slot, int order, string blend)
        {
            var slotBlend = 0u;
            if (!string.IsNullOrEmpty(blend))
            {
                if (!LiberaFxRenderTargetSlots.TryParseBlend(blend, out var parsed)) throw new System.ArgumentException("Unknown blend " + blend);
                slotBlend = (uint)parsed + 1;
            }
            return LiberaFxDrawSort.FromCore(NativeDescriptions.TargetRenderTexture, slotBlend, 0, 0, (uint)order, slot, false, 0, 0,
                new double[3], new double[3]);
        }

        // One 6 x 6 quad at centre in the Test slot, drawn in order with blend by its own shader.
        static void Mesh(List<LiberaFxRenderSubmission> submissions, List<Material> materials, GameObject owner, Shader shader, Mesh quad,
            int order, string blend, Vector3 centre, Color color)
        {
            var sort = SlotSort("Test", order, blend);
            // The expected slot values are the raw colours. In a Linear project Unity linearizes material colour
            // properties, so hand it the sRGB-encoded value (#282 moved the test projects to Linear).
            var material = new Material(shader)
                { color = QualitySettings.activeColorSpace == ColorSpace.Linear ? color.gamma : color };
            materials.Add(material);
            var submission = new LiberaFxRenderSubmission(new LiberaFxDrawPropertyState(4)) { owner = owner.transform, sort = sort };
            submission.Configure(quad, material, 0, owner.layer);
            submission.SetMatrix(Matrix4x4.Translate(centre));
            submission.enabled = true;
            submissions.Add(submission);
        }

        // A 6 x 6 quad facing the camera (-z), white vertex colours, clockwise seen from the camera.
        static Mesh Quad()
        {
            var mesh = new Mesh { name = "Slot mesh quad" };
            mesh.vertices = new[] { new Vector3(-3, -3), new Vector3(3, -3), new Vector3(3, 3), new Vector3(-3, 3) };
            mesh.uv = new[] { new Vector2(0, 0), new Vector2(1, 0), new Vector2(1, 1), new Vector2(0, 1) };
            mesh.normals = new[] { Vector3.back, Vector3.back, Vector3.back, Vector3.back };
            mesh.colors = new[] { Color.white, Color.white, Color.white, Color.white };
            mesh.triangles = new[] { 0, 3, 2, 0, 2, 1 };
            mesh.RecalculateBounds();
            return mesh;
        }

        // The engine assets a package names: the cube (Direct: an unlit material of the pipeline; GPU: Libera/GPU Model
        // Unlit), the ribbon texture (the vertex colour test shader) and the Engine Material (Libera/Sprite).
        static void MeshBindings(string name, LiberaFxUnityBindingAsset bindings)
        {
            if (!name.Contains("model") && !name.Contains("ribbon") && !name.Contains("engine")) return;
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var cube = primitive.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(primitive);
            var modelShader = Shader.Find(name.StartsWith("gpu") ? "Libera/GPU Model Unlit"
                : GraphicsSettings.currentRenderPipeline != null ? "Universal Render Pipeline/Unlit" : "Unlit/Color");
            var ribbonShader = Shader.Find("Hidden/LiberaFx/Verification/VertexColor");
            var spriteShader = Shader.Find("Libera/Sprite");
            Require(modelShader && ribbonShader && spriteShader, name + ": the model, ribbon and sprite test shaders.");
            Set(bindings, "renderAssets", new[]
            {
                new LiberaFxUnityRenderAssetBinding { assetIdentity = CubeIdentity, mesh = cube, defaultMaterials = new[] { new Material(modelShader) } },
                new LiberaFxUnityRenderAssetBinding { assetIdentity = RibbonTextureIdentity, texture = Texture2D.whiteTexture,
                    defaultMaterials = new[] { new Material(ribbonShader) } }
            });
            Set(bindings, "materials", new[]
            {
                new LiberaFxUnityMaterialBinding { assetIdentity = EngineMaterialIdentity, material = new Material(spriteShader), tintPropertyName = "" }
            });
        }
    }
}

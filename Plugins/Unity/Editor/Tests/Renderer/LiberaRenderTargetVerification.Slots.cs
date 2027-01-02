using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // Slot mechanics with hand-made sprites (LiberaFxRenderTargetSprites with uploaded instances, the plain material of slot-default.lfxp, which writes the instance colour):
    // blends and their per-renderer overrides in target.order, the depth test against an opaque cube, EveryFrame and
    // InUse clearing, unbinding, a resolution scale and a game-registered texture. The camera looks down +z at z = 0
    // (orthographic, 16 x 16 units on a 256 x 256 target); every quad is 6 units wide, centred in one quadrant.
    public static partial class LiberaRenderTargetVerification
    {
        const string SlotJson = @"[
  { ""name"": ""Distortion"", ""channels"": [ { ""label"": ""U offset"", ""range"": ""signed"" }, { ""label"": ""V offset"", ""range"": ""signed"" }, {}, {} ],
    ""blend"": ""Add"", ""clear"": [ 0, 0, 0, 0 ], ""clearMode"": ""EveryFrame"", ""depthTest"": true },
  { ""name"": ""Test"", ""channels"": [ { ""label"": ""R"" }, { ""label"": ""G"" }, { ""label"": ""B"" }, { ""label"": ""A"" } ],
    ""blend"": ""Add"", ""clear"": [ 0, 0, 0, 0 ], ""clearMode"": ""EveryFrame"", ""depthTest"": true },
  { ""name"": ""Keep"", ""channels"": [ { ""label"": ""R"" }, {}, {}, {} ],
    ""blend"": ""Add"", ""clear"": [ 0, 0, 0, 0 ], ""clearMode"": ""InUse"", ""depthTest"": false }
]";

        const string ProjectJson = "{ \"version\": 1, \"renderTargetSlots\": " + SlotJson + ", \"sharedPointNames\": [] }";

        // #589: JSON given to the game, or a damaged block, is refused with a message, and the slots stay.
        static void Refusals(string pipeline)
        {
            var damaged = LiberaFxRenderTargetSlotList.Convert(ProjectJson);
            Array.Resize(ref damaged, damaged.Length - 1);
            foreach (var bytes in new[] { System.Text.Encoding.UTF8.GetBytes(ProjectJson), damaged })
            {
                var message = "";
                try { LiberaFxRenderTargetSlots.SetSlotDefinitions(bytes); }
                catch (InvalidOperationException error) { message = error.Message; }
                Check(message.Length > 0 && LiberaFxRenderTargetSlots.Find("Keep") != null, pipeline + ": bytes that are no slot list are refused: " + message);
            }
        }

        // #589: a project.lfxsettings in Resources is used without a call, follows its file, and goes with it. The slots of the test come back at the end.
        static void ImportedList(string pipeline)
        {
            const string folder = "Assets/LiberaSlotList", file = folder + "/Resources/project.lfxsettings";
            if (Resources.Load<LiberaFxGlobalsList>("project"))
            {
                Check(false, pipeline + ": the test project has a project.lfxsettings of its own.");
                return;
            }
            System.IO.Directory.CreateDirectory(folder + "/Resources");
            try
            {
                LiberaFxRenderTargetSlots.ResetSlotDefinitions();
                Check(LiberaFxRenderTargetSlots.Find("Keep") == null, pipeline + ": without a file there is the default slot.");
                Import(file, ProjectJson);
                Check(LiberaFxRenderTargetSlots.Find("Keep") is { KeepWhileInUse: true, DepthTest: false, UsedChannels: 1 }, pipeline + ": the imported file gives the slots.");
                Import(file, ProjectJson.Replace("Keep", "Kept"));
                Check(LiberaFxRenderTargetSlots.Find("Keep") == null && LiberaFxRenderTargetSlots.Find("Kept") != null, pipeline + ": the slots follow the file.");
                LiberaFxRenderTargetSlots.SetSlotDefinitions(LiberaFxRenderTargetSlotList.Convert(SlotJson));
                Import(file, ProjectJson.Replace("Keep", "Other"));
                Check(LiberaFxRenderTargetSlots.Find("Keep") != null, pipeline + ": a list of the game stays when the file changes.");
                LiberaFxRenderTargetSlots.SetSlotDefinitions(Resources.Load<LiberaFxGlobalsList>("project"));
                Check(LiberaFxRenderTargetSlots.Find("Other") != null, pipeline + ": the game can give the imported file.");
            }
            finally { UnityEditor.AssetDatabase.DeleteAsset(folder); }
            LiberaFxRenderTargetSlots.ResetSlotDefinitions();
            Check(LiberaFxRenderTargetSlots.GetSlotNames().Count == 1, pipeline + ": without the file there is the default slot again.");
            LiberaFxRenderTargetSlots.SetSlotDefinitions(LiberaFxRenderTargetSlotList.Convert(ProjectJson));
        }

        static void Import(string file, string text)
        {
            System.IO.File.WriteAllText(file, text);
            UnityEditor.AssetDatabase.ImportAsset(file, UnityEditor.ImportAssetOptions.ForceSynchronousImport | UnityEditor.ImportAssetOptions.ForceUpdate);
        }

        static readonly List<ComputeBuffer> buffers = new List<ComputeBuffer>();

        static void SlotChecks(string pipeline)
        {
            // #574: a project that never changed its slots has no list in its file: the default slot.
            LiberaFxRenderTargetSlots.SetSlotDefinitions(LiberaFxRenderTargetSlotList.Convert("{ \"version\": 1, \"sharedPointNames\": [] }"));
            Check(LiberaFxRenderTargetSlots.GetSlotNames() is { Count: 1 } names && names[0] == "Distortion", pipeline + ": a project file without a slot list has the default slot.");
            // #216: the slots come as the editor's project.lfxsettings stores them (an object with renderTargetSlots).
            LiberaFxRenderTargetSlots.SetSlotDefinitions(LiberaFxRenderTargetSlotList.Convert(ProjectJson));
            Check(LiberaFxRenderTargetSlots.Find("Keep") != null, pipeline + ": project.lfxsettings sets the slot list.");
            Refusals(pipeline);
            ImportedList(pipeline);
            camera.transform.position = new Vector3(0, 0, -20);
            camera.orthographicSize = 8;
            var owner = new GameObject("Slot sprites");
            var occluder = GameObject.CreatePrimitive(PrimitiveType.Cube);
            // In front of the bottom-right quadrant (x 0..8, y -8..0), between the camera and the quads.
            occluder.transform.position = new Vector3(4, -4, -5);
            occluder.transform.localScale = new Vector3(8, 8, 1);
            var draws = new List<LiberaFxRenderTargetSprites>();
            using var description = Plain();
            var game = new RenderTexture(128, 128, 0, GraphicsFormat.R16G16B16A16_SFloat);
            game.Create();
            try
            {
                // Created out of order: target.order, not creation, decides the order within the slot.
                var multiply = Sprite(draws, owner, "Test", 1, "Multiply", new Vector3(-4, 4), new Color(.5f, .5f, .5f, .5f));
                Sprite(draws, owner, "Test", 0, null, new Vector3(-4, 4), new Color(.5f, .5f, .5f, 1));
                Sprite(draws, owner, "Test", 2, "Alpha", new Vector3(4, 4), new Color(1, 0, 0, .5f));
                Sprite(draws, owner, "Test", 0, null, new Vector3(4, 4), new Color(.2f, .2f, .2f, .2f));
                Sprite(draws, owner, "Test", 1, "Max", new Vector3(4, 4), new Color(.6f, .1f, .6f, .6f));
                Sprite(draws, owner, "Test", 0, null, new Vector3(4, -4), new Color(1, 1, 1, 1));
                Sprite(draws, owner, "Test", 0, null, new Vector3(-4, -4), new Color(.3f, .3f, .3f, .3f));
                var keep = Sprite(draws, owner, "Keep", 0, null, new Vector3(-4, -4), new Color(.1f, 0, 0, 0));
                Check(multiply.blend == LiberaFxRenderTargetBlend.Multiply, pipeline + ": target.blend Multiply is the renderer's override.");

                // Two renders: the second has the depth texture the first requested.
                Render(pipeline + "-slots-1");
                Render(pipeline + "-slots-2");
                var test = Read(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Test"), pipeline + "-slot-test");
                var kept = Read(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Keep"), pipeline + "-slot-keep");
                Expect(pipeline, "Add then Multiply (dst x src) in target.order", At(test, -4, 4), new Color(.25f, .25f, .25f, .5f));
                Expect(pipeline, "Add, Max, then Alpha in target.order", At(test, 4, 4), new Color(.8f, .1f, .3f, .8f));
                Expect(pipeline, "A sprite behind the opaque cube is depth-tested away", At(test, 4, -4), Color.clear);
                Expect(pipeline, "EveryFrame clears: a visible sprite writes its colour once", At(test, -4, -4), new Color(.3f, .3f, .3f, .3f));
                Expect(pipeline, "InUse keeps the slot while drawn (second render)", At(kept, -4, -4), new Color(.2f, 0, 0, 0), true);
                Render(pipeline + "-slots-3");
                kept = Read(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Keep"), pipeline + "-slot-keep-3");
                Expect(pipeline, "InUse accumulates (third render)", At(kept, -4, -4), new Color(.3f, 0, 0, 0), true);
                keep.active = false;
                Render(pipeline + "-slots-4");
                Check(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Keep") == null, pipeline + ": a slot nothing draws into has no texture.");
                keep.active = true;
                Render(pipeline + "-slots-5");
                kept = Read(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Keep"), pipeline + "-slot-keep-5");
                Expect(pipeline, "InUse starts cleared after a frame without draws", At(kept, -4, -4), new Color(.1f, 0, 0, 0), true);

                Check(LiberaFxRenderTargetSlots.RegisterRenderTarget("Test", game), pipeline + ": RegisterRenderTarget binds a game texture.");
                Render(pipeline + "-slots-game");
                var copied = Read(game, pipeline + "-slot-game");
                Expect(pipeline, "The game's texture receives the slot", At(copied, -4, 4), new Color(.25f, .25f, .25f, .5f));
                Check(LiberaFxRenderTargetSlots.RegisterRenderTargetFormat("Test", GraphicsFormat.R16G16B16A16_SFloat, .5f),
                    pipeline + ": RegisterRenderTargetFormat binds a half-size texture.");
                Render(pipeline + "-slots-half");
                var half = LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Test");
                Check(half && half.width == Size / 2 && half.height == Size / 2, pipeline + ": resolution scale .5 gives a " + Size / 2 + " texture.");
                if (half) Expect(pipeline, "Half size draws the same values", At(Read(half, pipeline + "-slot-half"), -4, 4), new Color(.25f, .25f, .25f, .5f));
                LiberaFxRenderTargetSlots.UnregisterRenderTarget("Test");
                Render(pipeline + "-slots-unbound");
                Check(LiberaFxRenderTargetSlots.GetSlotTexture(camera, "Test") == null, pipeline + ": an unbound slot draws nothing.");
                Check(Array.IndexOf(ToArray(LiberaFxRenderTargetSlots.GetUnboundSlotsInUse()), "Test") >= 0,
                    pipeline + ": the unbound slot in use is reported.");
            }
            finally
            {
                foreach (var draw in draws) draw.Dispose();
                plain.Dispose();
                foreach (var buffer in buffers) buffer.Release();
                buffers.Clear();
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(occluder);
                game.Release();
                Object.DestroyImmediate(game);
                LiberaFxRenderTargetSlots.ResetSlotDefinitions();
                LiberaFxRenderTargetSlots.AutoCreateDefaultSlots = false;
                LiberaFxRenderTargetSlots.AutoCreateDefaultSlots = true;
            }
        }

        static LiberaFxProceduralResource plain;

        // Gives `plain` the material that the compiler adds to a sprite without one in a slot. The caller frees both.
        static LiberaFxProceduralDescription Plain()
        {
            using var host = new NativeSpawnableHost(System.IO.File.ReadAllBytes(System.IO.Path.Combine(Root, "slot-default.lfxp")));
            Require(host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var render) == NativeResult.Ok, "slot-default.lfxp: its render configuration.");
            var description = LiberaFxProceduralDescription.Read(render);
            plain = new LiberaFxProceduralResource(description, Array.Find(description.resources, item => item.kind == "ProceduralMaterial"));
            plain.Update(null, true, null, 0, 0);
            return description;
        }

        // One plain quad (size 6, facing the camera) at centre in slot, drawn in order with blend.
        static LiberaFxRenderTargetSprites Sprite(List<LiberaFxRenderTargetSprites> draws, GameObject owner, string slot, int order,
            string blend, Vector3 centre, Color color)
        {
            var sort = SlotSort(slot, order, blend);
            var draw = new LiberaFxRenderTargetSprites(sort, owner.transform, plain, false);
            draws.Add(draw);
            var instances = Buffer(4, new[] { new Vector4(6, 0, 0, centre.x), new Vector4(0, 6, 0, centre.y), new Vector4(0, 0, 1, centre.z), (Vector4)color });
            var custom = Buffer(4, new Vector4[4]);
            draw.SetBuffers(instances, custom);
            draw.properties.SetBuffer("_LiberaSpriteMaterial", Buffer(5, new Vector4[5]));
            draw.instanceCount = 1;
            draw.particlesPerPart = 1;
            draw.active = true;
            return draw;
        }

        static ComputeBuffer Buffer(int count, Vector4[] data)
        {
            var buffer = new ComputeBuffer(count, 16);
            buffer.SetData(data);
            buffers.Add(buffer);
            return buffer;
        }

        // The texel under world (x, y): the target covers -8..8 in both axes, rows bottom first.
        static Color At(Texture2D image, float x, float y) =>
            image.GetPixel(Mathf.FloorToInt((x + 8) / 16 * image.width), Mathf.FloorToInt((y + 8) / 16 * image.height));

        static void Expect(string pipeline, string what, Color actual, Color expected, bool redOnly = false)
        {
            var close = Mathf.Abs(actual.r - expected.r) < .02f && (redOnly || Mathf.Abs(actual.g - expected.g) < .02f &&
                Mathf.Abs(actual.b - expected.b) < .02f && Mathf.Abs(actual.a - expected.a) < .02f);
            var line = pipeline + ": " + what + ": " + actual + " (expected " + expected + ")";
            report += line + "\n";
            Debug.Log("RENDERTARGET " + line);
            Check(close, line);
        }

        static string[] ToArray(IReadOnlyList<string> list)
        {
            var array = new string[list.Count];
            for (var index = 0; index < array.Length; ++index) array[index] = list[index];
            return array;
        }
    }
}

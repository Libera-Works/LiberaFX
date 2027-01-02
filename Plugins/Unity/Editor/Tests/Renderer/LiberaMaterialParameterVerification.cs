using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #300 stage 6 (docs/design/shared-materials.md §4.1, §5): material parameters reach the materials of CPU and GPU
    /// sprites and models, on the GPU chain and on the CPU path. Four effects of one template at different places share one
    /// material, each a quarter second younger than the one before: each drawn pixel must show its own particle's values (Glow from
    /// the particle's height in its effect, Rim not passed, Heat
    /// not in the effect at all, libera.params/ParticleTime and Color), through text shaders (LIBERA_PARAMETER) and, under
    /// URP, the generated sub graph with its pick list. Also: one shared copy of the material, CPU sprites still in one
    /// batch, an effect without parameters shows defaults, and names the project's file lacks are refused. The project's
    /// shader files come from the fixtures (LiberaFxConverter parameters --plugin unity).
    /// Fixtures: LIBERAFX_MATERIAL_PARAMETER_FIXTURES = the material-parameters folder of regen-fixtures.py.
    /// Run LiberaFx.Unity.Editor.LiberaMaterialParameterVerification.Run in a dedicated project (no -quit); it exits the
    /// Editor. Timing: LiberaMaterialParameterTiming.
    /// </summary>
    [InitializeOnLoad]
    public static partial class LiberaMaterialParameterVerification
    {
        private const string Key = "LiberaMaterialParameterVerification.Active";
        private const string Folder = "Assets/LiberaFxMaterialParameterCheck";
        private const string MaterialIdentity = "/Game/LiberaTests/M_Parameters", CubeIdentity = "/Engine/BasicShapes/Cube.Cube";
        private const string UrpNote = Key + ".Urp";
        private const int Size = 512; // 8 world units: 64 pixels each
        private const int Younger = 15, CheckFrame = 210; // frames between two effects' starts, and until the check
        private static readonly int ModeId = Shader.PropertyToID("_LiberaCheckMode");
        private static readonly float[] places = { -3, -1, 1, 3 };
        private static readonly List<string> failures = new List<string>();
        private static readonly List<GameObject> effects = new List<GameObject>();
        private static readonly List<Object> owned = new List<Object>();
        private static Camera camera;
        private static RenderTexture target;
        private static string report = "";
        private static int step, frame, baseMaterials;
        private static Func<int, LiberaFxEffect> start;
        private static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "material-parameter-verification.txt");
        private static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_FIXTURES");

        private sealed class Case
        {
            internal string name, package, shader;
            internal bool gpuChain = true, secondUv;
            internal string route; // a CPU model's: "expanded" or "cpu"
            internal bool plain;   // no parameters: every value is its default
            internal bool glowOnly; // a model that passes Glow alone: its first channel is 32
            internal bool values;  // #337 a Procedural Material that shows (normalized age, random, Custom 0 = 0.5) of its particle
            internal bool color;   // a Procedural Material that shows its Particle Color: white, the colour after the Render Graph (the particles are red)
            internal bool ribbon;  // #341 values, color or tile on a ribbon (LiberaRibbonMaterialCases.cs)
            internal Surface surface; // #342 how its material blends (LiberaMaterialSurfaceCases.cs)
            internal World world;  // #375 the world ports (LiberaWorldPortCases.cs)
            internal bool uv;      // #375 what a UV shows on an engine's mesh and on a ribbon (LiberaUvCases.cs)
            internal bool live;    // #380 a Procedural Model that changes while it plays (LiberaLiveShapeCases.cs)
            internal bool square, noUv; // #380 a Procedural Material on an Engine Model (LiberaEngineModelCases.cs)
            internal bool tower;   // #192 a Procedural Model that starts from the engine's cube (LiberaModelShapeCases.cs)
            internal bool strip, spread; // #351 a movement in a texture (LiberaVertexTextureCases.cs); spread: each particle has its own start
            internal bool space;   // #403 the place in the model (LiberaModelSpaceCases.cs)
            internal bool graph;   // with a Shader Graph of its two sub graphs
            internal bool urp, deferred;
            internal string pick;  // the URP sub graph's entry
        }

        private static readonly Case[] cases = new[]
        {
            new Case { name = "CPU sprite, GPU chain", package = "parameters-cpu-sprite", shader = "Sprite" },
            new Case { name = "CPU sprite, CPU path", package = "parameters-cpu-sprite", shader = "Sprite", gpuChain = false },
            new Case { name = "CPU model, GPU chain", package = "parameters-cpu-model", shader = "Mesh", route = "expanded" },
            new Case { name = "CPU model, CPU path", package = "parameters-cpu-model", shader = "Mesh", gpuChain = false, route = "cpu" },
            new Case { name = "CPU model whose mesh uses the row's UV channel", package = "parameters-cpu-model", shader = "Mesh", secondUv = true, route = "cpu" },
            new Case { name = "GPU sprite", package = "parameters-gpu-sprite", shader = "Sprite" },
            new Case { name = "GPU model", package = "parameters-gpu-model", shader = "Instances" },
            new Case { name = "CPU model with Glow only", package = "glow-cpu-model", shader = "Mesh", route = "expanded", glowOnly = true },
            new Case { name = "CPU model with Glow only, CPU path", package = "glow-cpu-model", shader = "Mesh", gpuChain = false, route = "cpu", glowOnly = true },
            new Case { name = "GPU model with Glow only", package = "glow-gpu-model", shader = "Instances", glowOnly = true },
            new Case { name = "CPU sprite without parameters", package = "plain-cpu-sprite", shader = "Sprite", plain = true },
            new Case { name = "CPU model without parameters", package = "plain-cpu-model", shader = "Mesh", route = "expanded", plain = true },
            new Case { name = "GPU sprite without parameters", package = "plain-gpu-sprite", shader = "Sprite", plain = true },
            new Case { name = "GPU model without parameters", package = "plain-gpu-model", shader = "Instances", plain = true },
            new Case { name = "Particle Color, CPU sprite", package = "color-cpu-sprite", shader = "Sprite", color = true },
            new Case { name = "Particle Color, CPU sprite, CPU path", package = "color-cpu-sprite", shader = "Sprite", gpuChain = false, color = true },
            new Case { name = "Particle Color, GPU sprite", package = "color-gpu-sprite", shader = "Sprite", color = true },
            new Case { name = "Particle Color, GPU model", package = "color-gpu-model", shader = "Instances", color = true },
            new Case { name = "Particle Color, CPU model", package = "color-cpu-model", shader = "Mesh", route = "cpu", color = true },
            new Case { name = "Particle Color, CPU metaball", package = "color-cpu-metaball", shader = "Mesh", color = true },
            new Case { name = "Particle Color, GPU metaball", package = "color-gpu-metaball", shader = "Mesh", color = true },
            new Case { name = "Particle values, CPU sprite", package = "values-cpu-sprite", shader = "Sprite", values = true },
            new Case { name = "Particle values, CPU model", package = "values-cpu-model", shader = "Mesh", route = "cpu", values = true },
            new Case { name = "Particle values, GPU sprite", package = "values-gpu-sprite", shader = "Sprite", values = true },
            new Case { name = "Particle values, GPU model", package = "values-gpu-model", shader = "Instances", values = true },
            new Case { name = "URP sub graph, Glow", package = "parameters-cpu-model", shader = "Glow", route = "expanded", pick = "studio.params/Glow" },
            new Case { name = "URP sub graph, ParticleTime", package = "parameters-cpu-model", shader = "Time", route = "expanded", pick = "libera.params/ParticleTime" },
            new Case { name = "URP sub graph, a name the list lacks", package = "parameters-cpu-model", shader = "Gone", route = "expanded", pick = "studio.params/Gone" }
        }.Concat(SpaceGraphCases()).Concat(WorldCases()).Concat(LiveCases()).Concat(TowerCases()).Concat(EngineModelCases()).Concat(StripCases()).Concat(UvCases()).Concat(SpaceCases()).Concat(RibbonCases()).Concat(SurfaceCases()).ToArray();

        static LiberaMaterialParameterVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try
            {
                Require(Path.IsPathRooted(Fixtures ?? "") && Directory.Exists(Fixtures), "Set LIBERAFX_MATERIAL_PARAMETER_FIXTURES.");
                AssetDatabase.DeleteAsset(Folder);
                Directory.CreateDirectory(Folder);
                var project = Path.Combine(Fixtures, "unity");
                if (Directory.Exists(project))
                    foreach (var file in Directory.GetFiles(project)) File.Copy(file, Path.Combine(Folder, Path.GetFileName(file)), true);
                foreach (var kind in ShaderKinds(true)) File.WriteAllText(Folder + "/" + kind.name + ".shader", ShaderText(kind));
                WriteSurfaceShaders();
                WriteWorldShaders();
                WriteUvAssets();
                WriteLiveShaders();
                WriteSpaceShaders();
                WriteStripShaders();
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var urp = LiberaVisualScene.CreateUrp(out var note);
                SessionState.SetString(UrpNote, urp != null ? "" : note);
                if (urp != null)
                {
                    foreach (var item in cases.Where(item => item.pick != null)) WriteGraph(item);
                    WriteSpaceGraphs();
                    AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                }
            }
            catch (Exception error)
            {
                Debug.LogError("Material parameters FAILED: " + error);
                AssetDatabase.DeleteAsset(Folder);
                LiberaVerification.End(1);
                return;
            }
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        internal static string PluginRoot => AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
            .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");

        // The line that LIBERA FX tells its users to put into the Properties of a shader: as the comment of the file with the
        // parameters has it, which the editor writes.
        private static string ToldProperty(string name) => File.ReadLines(Path.GetFullPath(PluginRoot + "/LiberaParams/Parameters.hlsl"))
            .First(line => line.StartsWith("//     [HideInInspector] " + name, StringComparison.Ordinal)).Substring(2).Trim();

        // The check's shaders: how each kind of draw reaches them. The include comes after the pipeline's. marked: a model's material
        // gets its colour also in an effect without parameters.
        internal static (string name, string properties, string pragmas, string include)[] ShaderKinds(bool marked)
        {
            static string Pragmas(string setup) => "#pragma multi_compile_instancing\n#pragma instancing_options procedural:" + setup + "\n";
            return new[]
            {
                ("Sprite", ToldProperty("_LiberaReadsSpriteInstances"), Pragmas("LiberaSpriteSetup"), "#include \"" + PluginRoot + "/LiberaSprite.hlsl\"\n"),
                ("Instances", "", Pragmas("LiberaGpuModelSetup"), "#include \"" + PluginRoot + "/LiberaGpuModel.hlsl\"\n"),
                ("Mesh", marked ? ToldProperty("_LiberaReadsParameters") : "", "", "")
            };
        }

        // Mode 0: Glow.x, Glow.y, and Glow.w x Heat.y x Rim.y (0.375). Mode 1: ParticleTime as age / 8, age / life, life / 8.
        // Mode 2: Color as (opacity, red, 0.5). Mode 3: Heat.x, Rim.y, Heat.z.
        // Mode 4: FlipbookCurrent.w, FlipbookNext.z, FlipbookTime.z, which only sprites have: 1 by default.
        private static string ShaderText((string name, string properties, string pragmas, string include) kind)
        {
            var root = PluginRoot;
            return @"Shader ""Hidden/LiberaFxCheck/Parameters " + kind.name + @""" {
Properties { " + kind.properties + @" }
SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
" + kind.pragmas + @"#include ""UnityCG.cginc""
" + kind.include + "#include \"" + root + @"/LiberaParams/Parameters.hlsl""
#include """ + Folder + @"/studio.hlsl""
float _LiberaCheckMode;
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; nointerpolation float4 glow : TEXCOORD0; nointerpolation float4 time : TEXCOORD1;
    nointerpolation float4 color : TEXCOORD2; nointerpolation float4 heat : TEXCOORD3; nointerpolation float4 rim : TEXCOORD4;
    nointerpolation float3 flipbook : TEXCOORD5; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    o.glow = LIBERA_PARAMETER(studio, Glow, v.liberaRow);
    o.heat = LIBERA_PARAMETER(studio, Heat, v.liberaRow);
    o.rim = LIBERA_PARAMETER(studio, Rim, v.liberaRow);
    o.time = LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow);
    o.color = LIBERA_PARAMETER(libera, Color, v.liberaRow);
    o.flipbook = float3(LIBERA_PARAMETER(libera, FlipbookCurrent, v.liberaRow).w, LIBERA_PARAMETER(libera, FlipbookNext, v.liberaRow).z,
        LIBERA_PARAMETER(libera, FlipbookTime, v.liberaRow).z);
    return o;
}
float4 frag(v2f i) : SV_Target
{
    if (_LiberaCheckMode > 3.5) return float4(i.flipbook, 1);
    if (_LiberaCheckMode > 2.5) return float4(i.heat.x, i.rim.y, i.heat.z, 1);
    if (_LiberaCheckMode > 1.5) return float4(i.color.a, i.color.r, 0.5, 1);
    if (_LiberaCheckMode > 0.5) return float4(i.time.x / 8, i.time.y, i.time.z / 8, 1);
    return float4(i.glow.xy, i.glow.w * i.heat.y * i.rim.y, 1);
}
ENDCG } } }
";
        }

        // An unlit graph of the Shader Graph package with the project's sub graph, its entry picked by name, on Base Color.
        private static void WriteGraph(Case item)
        {
            var text = File.ReadAllText(Path.GetFullPath("Packages/com.unity.shadergraph/GraphTemplates/Cross Pipeline/Unlit Simple.shadergraph"))
                .Replace("\r\n", "\n");
            var block = text.Split(new[] { "\n\n" }, StringSplitOptions.None).First(part => part.Contains("\"SurfaceDescription.BaseColor\""));
            var baseColor = Regex.Match(block, "\"m_ObjectId\": \"([0-9a-f]+)\"").Groups[1].Value;
            var meta = File.ReadAllText(Folder + "/studioParameter.shadersubgraph.meta");
            var graph = Regex.Match(meta, "guid: ([0-9a-f]+)").Groups[1].Value;
            string node = Guid.NewGuid().ToString("N"), slot = Guid.NewGuid().ToString("N");
            var edges = new Regex("\"m_Id\": \"[0-9a-f]+\"(\\s*\\},\\s*)\"m_SlotId\": \\d+(\\s*\\},\\s*\"m_InputSlot\": \\{\\s*\"m_Node\": \\{\\s*\"m_Id\": \"" + baseColor + "\")");
            Require(edges.Matches(text).Count == 1, "The graph template has one edge to Base Color.");
            text = edges.Replace(text, "\"m_Id\": \"" + node + "\"$1\"m_SlotId\": 1$2");
            text = new Regex("\"m_Nodes\": \\[").Replace(text, "\"m_Nodes\": [ { \"m_Id\": \"" + node + "\" },", 1);
            const string vector = "{ \"x\": 0.0, \"y\": 0.0, \"z\": 0.0, \"w\": 0.0 }";
            text += "\n\n{ \"m_SGVersion\": 0, \"m_Type\": \"UnityEditor.ShaderGraph.SubGraphNode\", \"m_ObjectId\": \"" + node + "\", \"m_Group\": { \"m_Id\": \"\" }, " +
                "\"m_Name\": \"studioParameter\", \"m_DrawState\": { \"m_Expanded\": true, \"m_Position\": { \"serializedVersion\": \"2\", \"x\": 0, \"y\": 0, \"width\": 200, \"height\": 100 } }, " +
                "\"m_Slots\": [ { \"m_Id\": \"" + slot + "\" } ], \"synonyms\": [], \"m_Precision\": 0, \"m_PreviewExpanded\": false, \"m_DismissedVersion\": 0, \"m_PreviewMode\": 0, " +
                "\"m_CustomColors\": { \"m_SerializableColors\": [] }, \"m_SerializedSubGraph\": \"{\\\"subGraph\\\":{\\\"fileID\\\":-5475051401550479605,\\\"guid\\\":\\\"" + graph +
                "\\\",\\\"type\\\":3}}\", \"m_PropertyGuids\": [], \"m_PropertyIds\": [], \"m_Dropdowns\": [ \"_Parameter\" ], \"m_DropdownSelectedEntries\": [ \"" + item.pick + "\" ] }\n\n" +
                "{ \"m_SGVersion\": 0, \"m_Type\": \"UnityEditor.ShaderGraph.Vector4MaterialSlot\", \"m_ObjectId\": \"" + slot + "\", \"m_Id\": 1, \"m_DisplayName\": \"Value\", \"m_SlotType\": 1, " +
                "\"m_Hidden\": false, \"m_ShaderOutputName\": \"Value\", \"m_StageCapability\": 3, \"m_Value\": " + vector + ", \"m_DefaultValue\": " + vector + ", \"m_Labels\": [] }\n";
            File.WriteAllText(Folder + "/" + item.shader + ".shadergraph", text);
        }

        private static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                camera = new GameObject("Material parameter camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.position = new Vector3(0, 3, -20);
                camera.orthographic = true;
                camera.orthographicSize = 4;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.clear;
                target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
                camera.targetTexture = target;
                camera.aspect = 1;
                Refusals();
                CannotPass();
                step = -1;
                frame = int.MaxValue;
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        // The names and channels of a package against the project's file.
        private static void Refusals()
        {
            Refused("studio.params/Gone", 36, "studio.params/Gone");
            Refused("studio.params/Glow", 32, "channel 32");
            Refused("other.params/Glow", 32, "other.hlsl");
            LiberaFxMaterialParameterFiles.Require("studio.params/Glow", 36);
            LiberaFxMaterialParameterFiles.Require("libera.params/ParticleTime", 16);
            var file = Path.GetFullPath(Folder + "/studio.hlsl");
            var text = File.ReadAllText(file);
            try
            {
                File.WriteAllText(file, text.Replace("LIBERA_CHANNEL_studio_Glow 36", "LIBERA_CHANNEL_studio_Glow 44"));
                File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddSeconds(5));
                foreach (var package in new[] { "parameters-cpu-sprite", "parameters-gpu-model" })
                {
                    var (component, result) = Configure(package, Bindings(package, Cube(false), null));
                    component.gameObject.SetActive(true);
                    if (result == NativeResult.Ok) result = component.Play(); // the package is read when it plays
                    var message = component.LastError ?? "";
                    Check(result != NativeResult.Ok && message.Contains("studio.params/Glow"), package + " is refused by name: " + result + " " + message);
                    Object.DestroyImmediate(component.gameObject);
                }
            }
            finally
            {
                File.WriteAllText(file, text);
                File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddSeconds(10));
            }
        }

        // A Metaball Renderer whose material reads parameters: it plays, and the statistics say it shows their defaults.
        private static void CannotPass()
        {
            var bindings = Bindings("metaball", Cube(false), null);
            ((LiberaFxUnityMaterialBinding[])typeof(LiberaFxUnityBindingAsset).GetField("materials", BindingFlags.NonPublic | BindingFlags.Instance)
                .GetValue(bindings))[0].assetIdentity = "/Game/LiberaTests/M_MetaballSurface";
            var lines = Play("metaball", bindings, Vector3.zero).Statistics.Unmerged;
            Check(lines.Any(line => line.Contains("Metaball Renderer") && line.Contains("cannot pass material parameters")),
                "a metaball's statistics say it cannot pass parameters: " + string.Join("; ", lines));
            Clear();
        }

        private static void Refused(string name, int channel, string part)
        {
            try { LiberaFxMaterialParameterFiles.Require(name, channel); }
            catch (InvalidOperationException error)
            {
                Check(error.Message.Contains(part), name + " at " + channel + ": the message names '" + part + "': " + error.Message);
                return;
            }
            Check(false, name + " at channel " + channel + " must be refused");
        }

        internal static Mesh Cube(bool rowChannelUsed)
        {
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = Object.Instantiate(primitive.GetComponent<MeshFilter>().sharedMesh);
            Object.Destroy(primitive);
            if (rowChannelUsed) mesh.SetUVs(LiberaFxMaterialParameters.RowChannel, new Vector2[mesh.vertexCount]);
            owned.Add(mesh);
            return mesh;
        }

        internal static LiberaFxUnityBindingAsset Bindings(string package, Mesh mesh, Material material)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            owned.Add(bindings);
            if (!material) owned.Add(material = new Material(Shader.Find("Hidden/LiberaFxCheck/Parameters Sprite")));
            void Set(string field, object value) =>
                typeof(LiberaFxUnityBindingAsset).GetField(field, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, value);
            Set("materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = MaterialIdentity, material = material } });
            Set("renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = CubeIdentity, mesh = mesh, defaultMaterials = new[] { material } } });
            return bindings;
        }

        private static (LiberaFxEffect component, NativeResult result) Configure(string package, LiberaFxUnityBindingAsset bindings, Vector3 place = default)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            owned.Add(asset);
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(Fixtures, package + ".lfxp")));
            var owner = new GameObject(package);
            owner.transform.position = place;
            if (package.StartsWith("world-", StringComparison.Ordinal))
            {
                owner.transform.rotation = step >= 0 && cases[step].world == World.Pair ? pairTurn : Quaternion.Euler(20, 35, 15);
                owner.transform.localScale = Vector3.one * .5f;
            }
            if (package.StartsWith("bumpowner", StringComparison.Ordinal)) owner.transform.localScale = new Vector3(-1, 1, 1); // #511
            if (step >= 0 && cases[step].strip)
            {
                owner.transform.rotation = spaceTurn;
                owner.transform.localScale = Vector3.one * StripScale;
            }
            if (step >= 0 && cases[step].space)
            {
                owner.transform.rotation = spaceTurn;
                owner.transform.localScale = spaceScale;
            }
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
            return (component, component.ConfigureForSession(asset, bindings));
        }

        private static LiberaFxEffect Play(string package, LiberaFxUnityBindingAsset bindings, Vector3 place)
        {
            var (component, result) = Configure(package, bindings, place);
            effects.Add(component.gameObject);
            Require(result == NativeResult.Ok, package + ": configure: " + component.LastError);
            component.gameObject.SetActive(true);
            Require(component.Play() == NativeResult.Ok, package + ": play: " + component.LastError);
            return component;
        }

        private static void Clear()
        {
            foreach (var item in effects) Object.DestroyImmediate(item);
            effects.Clear();
            foreach (var item in owned) if (item) Object.DestroyImmediate(item);
            owned.Clear();
        }

        // Each case: the effects start Younger frames apart and play to CheckFrame (2.75 s for the last: particles come every
        // second and rise one metre a second), the checks, the effects destroyed, and three frames later the shared material
        // must be gone too.
        private static void Step()
        {
            try
            {
                var last = step >= 0 && cases[step].surface != Surface.None ? SurfaceFrame : CheckFrame;
                if (step >= 0 && frame < last + 4)
                {
                    ++frame;
                    var next = frame % Younger == 0 && frame / Younger < places.Length ? frame / Younger : -1;
                    if (cases[step].world != World.Pair) { if (next >= 0) start(next); }
                    else if (next == places.Length - 1) // all of one age, as in the other engines
                        for (var index = 0; index < places.Length; ++index) start(index);
                    if (frame == last + 1)
                    {
                        Verify(cases[step]);
                        if (cases[step].world != World.None) EndWorld();
                        Clear();
                    }
                    if (frame == last + 4)
                        Check(LiberaFxSharedMaterials.Count == baseMaterials, cases[step].name + ": the shared material goes with its last effect (" +
                            LiberaFxSharedMaterials.Count + " of " + baseMaterials + ")");
                    return;
                }
                if (++step == cases.Length) { Finish(null); return; }
                Begin(cases[step]);
                frame = 0;
            }
            catch (Exception error) { Finish(error); }
        }

        private static void Begin(Case item)
        {
            if (item.world == World.Shadow && GraphicsSettings.currentRenderPipeline != null) LiberaVisualScene.UsePipeline(null); // its wall and its ShadowCaster pass are for the built-in pipeline
            if ((item.pick != null || item.urp) && GraphicsSettings.currentRenderPipeline == null)
            {
                var urp = LiberaVisualScene.SavedUrp();
                Require(urp != null, "The sub graph check needs URP: " + SessionState.GetString(UrpNote, ""));
                LiberaVisualScene.UsePipeline(urp);
            }
            if (item.deferred) LiberaVisualScene.UseDeferred();
            LiberaFxCpuSpriteGpu.Enabled = item.gpuChain;
            baseMaterials = LiberaFxSharedMaterials.Count;
            if (item.surface != Surface.None)
            {
                BeginSurface(item);
                return;
            }
            if (item.ribbon)
            {
                var none = Bindings(item.package, Cube(false), null);
                start = index => Play(item.package, none, new Vector3(places[index], 0, 0));
                start(0);
                return;
            }
            if (item.uv)
            {
                BeginUv(item);
                return;
            }
            if (item.live)
            {
                BeginLive(item);
                return;
            }
            if (item.square)
            {
                BeginSquare(item);
                return;
            }
            if (item.strip)
            {
                BeginStrip(item);
                return;
            }
            if (item.tower)
            {
                BeginTower(item);
                return;
            }
            if (item.world != World.None) BeginWorld(item);
            var path = Folder + "/" + (item.world != World.None ? "World" : item.space ? "Space" : "") + item.shader + (item.pick != null || item.graph ? ".shadergraph" : ".shader");
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            Require(shader && shader.isSupported && !ShaderUtil.ShaderHasError(shader), path + " compiles: " +
                (shader ? string.Join("; ", ShaderUtil.GetShaderMessages(shader).Select(message => message.message)) : "no shader"));
            var material = new Material(shader) { enableInstancing = false }; // off: procedural draws need a shared copy
            owned.Add(material);
            Check(LiberaFxMaterialParameters.Reads(material), item.name + ": the material is seen to read parameters");
            if (item.space) Application.logMessageReceived += HearSpace;
            var bindings = Bindings(item.package, Cube(item.secondUv), material);
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
            if (item.world != World.Pair) start(0);
        }


        private static void Verify(Case item)
        {
            var components = effects.Select(owner => owner.GetComponent<LiberaFxEffect>()).Where(component => component).ToArray();
            foreach (var component in components) Check(string.IsNullOrEmpty(component.LastError), item.name + ": " + component.LastError);
            if (item.surface != Surface.None)
            {
                VerifySurface(item);
                return;
            }
            if (item.ribbon)
            {
                VerifyRibbon(item, components);
                return;
            }
            if (item.live)
            {
                VerifyLive(item);
                return;
            }
            if (item.tower)
            {
                VerifyTower(item);
                return;
            }
            if (item.square && !item.values) // before the worlds: it stands in one
            {
                VerifySquare(item);
                return;
            }
            if (item.strip)
            {
                VerifyStrip(item, components);
                return;
            }
            if (item.world != World.None)
            {
                VerifyWorld(item, components);
                return;
            }
            if (item.space)
            {
                VerifySpace(item, components);
                return;
            }
            if (item.uv)
            {
                VerifyUv(item);
                return;
            }
            if (item.color)
            {
                Pixels(item, 0, (at, color) => Near(color, 1, 1, 1));
                return;
            }
            if (item.square) VerifySquareRoute(item);
            if (item.values)
            {
                var randoms = new HashSet<int>();
                Pixels(item, 0, (at, color) =>
                {
                    randoms.Add(Mathf.RoundToInt(color.g * 1000));
                    return Height(at, color.r * 4) && Math.Abs(color.b - .5f) < .005f;
                });
                Check(randoms.Count >= 2, item.name + ": each particle has its own random value (" + string.Join(", ", randoms) + ")");
                return;
            }
            var model = item.route != null;
            var sprite = item.package.EndsWith("sprite", StringComparison.Ordinal);
            var gpu = item.package.Contains("gpu");
            // One material for the four effects: the user's own, or one shared copy with instancing on.
            var copies = LiberaFxSharedMaterials.Count - baseMaterials;
            Check(copies == (model ? 0 : 1), item.name + ": " + copies + " shared materials for four effects");
            if (sprite && !gpu && item.gpuChain)
            {
                LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                Check(batches == 1 && members == places.Length, item.name + ": one batch of four effects (" + batches + " batches, " + members + " members)");
            }
            if (model)
                foreach (var component in components)
                {
                    var renderer = component.RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                    Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
                    var told = component.Statistics.Unmerged.Any(line => line.Contains("UV channel 6"));
                    Check(told == item.secondUv, item.name + ": the statistics " + (told ? "say" : "do not say") + " why it draws one by one");
                }
            if (item.pick != null)
            {
                Pixels(item, 0, (at, color) => item.shader == "Gone" ? Near(color, 1, 0, 1)
                    : item.shader == "Time" ? Height(at, color.r) && Math.Abs(color.g - color.r / 4) < .01f && Math.Abs(color.b - 4) < .01f
                    : Glow(at, color) && Math.Abs(color.b) < .01f);
                return;
            }
            // The default of every parameter, passed or not, where none is in the effect's list.
            Pixels(item, 3, (at, color) => Near(color, .25f, 1, .75f));
            Pixels(item, 2, (at, color) => Near(color, 1, 0, .5f));
            if (!sprite) Pixels(item, 4, (at, color) => Near(color, 1, 1, 1));
            if (item.plain)
            {
                Pixels(item, 1, (at, color) => sprite ? ParticleTime(at, color) : Near(color, 0, 0, 0));
                return;
            }
            Pixels(item, 0, (at, color) => Glow(at, color) && Math.Abs(color.b - .375f) < .005f);
            if (item.glowOnly) Pixels(item, 1, (at, color) => Near(color, 0, 0, 0));
            else Pixels(item, 1, ParticleTime);
        }

        // The height (and the age) of a particle whose body covers the pixel: at most half a cube from its centre, and in step
        // with its own effect's start, so another effect's value, a quarter off, is wrong.
        private static bool Height(Vector2 at, float shown)
        {
            var index = Mathf.Clamp(Mathf.RoundToInt((at.x + 3) / 2), 0, places.Length - 1);
            var played = (CheckFrame + 1.5f - index * Younger) / 60; // the GPU's clock is one frame ahead of the CPU's
            return Math.Abs(shown - at.y) < .55f && Math.Abs(Mathf.DeltaAngle(0, (played - shown) * 360)) < .06f * 360;
        }

        // The particles rise straight up: Glow.x is 0.5 in every effect (positions are the effect's own, not the world's).
        private static bool Glow(Vector2 at, Color color) => Math.Abs(color.r - .5f) < .005f && Height(at, color.g * 8);

        private static bool ParticleTime(Vector2 at, Color color) =>
            Height(at, color.r * 8) && Math.Abs(color.g - color.r * 2) < .01f && Math.Abs(color.b - .5f) < .005f;

        private static bool Near(Color color, float r, float g, float b) =>
            Math.Abs(color.r - r) < .005f && Math.Abs(color.g - g) < .005f && Math.Abs(color.b - b) < .005f;

        private static void Pixels(Case item, int mode, Func<Vector2, Color, bool> right)
        {
            Shader.SetGlobalFloat(ModeId, mode);
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            var pixels = image.GetPixels();
            if (item.ribbon || item.space || item.name.Contains("metaball")) LiberaTestCapture.Save(image, item.name.Replace(", ", " ").Replace(' ', '-') + (item.space ? "-" + mode : ""));
            Object.DestroyImmediate(image);
            int lit = 0, wrong = 0, astray = 0;
            string first = null;
            var columns = new HashSet<int>();
            var values = new HashSet<int>();
            for (var index = 0; index < pixels.Length; ++index)
            {
                var color = pixels[index];
                if (color.a < .5f) continue; // the background is clear
                ++lit;
                var at = new Vector2((index % Size + .5f) / 64f - 4, (index / Size + .5f) / 64f - 1);
                columns.Add(Mathf.RoundToInt((at.x + 3) / 2));
                if (!places.Any(place => Math.Abs(at.x - place) < .5f)) ++astray;
                values.Add(Mathf.RoundToInt((color.g + 2 * color.r) * 200));
                if (right(at, color)) continue;
                ++wrong;
                first ??= "at " + at.ToString("F2") + " " + color.ToString("F3");
            }
            report += item.name + ", mode " + mode + ": " + lit + " pixels, " + values.Count + " values, " + wrong + " wrong " + first + "\n";
            var shapes = item.name.EndsWith("metaball", StringComparison.Ordinal) ? 1 : 2; // a metaball joins its effect's particles
            Check(lit > 4 * shapes * 100 && columns.Count >= 4, item.name + ", mode " + mode + ": the four effects draw (" + lit + " pixels, " + columns.Count + " columns)");
            Check(astray == 0 || item.space || item.package.Contains("direct"), item.name + ", mode " + mode + ": " + astray + " pixels are not at their effect's place");
            Check(wrong == 0, item.name + ", mode " + mode + ": " + wrong + " of " + lit + " pixels show other values, the first " + first);
            if (!item.plain && !item.color && !item.values && !item.ribbon && !item.space && (mode == 0 && item.shader != "Gone" || mode == 1 && !item.glowOnly))
                Check(values.Count >= 8, item.name + ", mode " + mode + ": particles show their own values (" + values.Count + ")");
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        private static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        private static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.SetBool(Key, false);
            LiberaFxCpuSpriteGpu.Enabled = true;
            Clear();
            if (GraphicsSettings.currentRenderPipeline != null) LiberaVisualScene.UsePipeline(null);
            AssetDatabase.DeleteAsset(Folder);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            File.WriteAllText(ResultPath, (error == null ? "PASS\n" : "FAIL\n" + error + "\n") + report);
            if (error != null) Debug.LogError("Material parameters FAILED: " + error + "\n" + report);
            else Debug.Log("PASS: material parameters\n" + report);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}

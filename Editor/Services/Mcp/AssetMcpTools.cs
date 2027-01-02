using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

[McpServerToolType]
public sealed class AssetMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);
    private static string Json(object? value) => JsonSerializer.Serialize(value, JsonOptions);
    private static Guid? Peer(string? clientId) => clientId is null ? null :
        Guid.TryParseExact(clientId, "D", out var id) && id != Guid.Empty ? id : throw new McpException("Invalid clientId.");

    [McpServerTool(Name = "libera_assets_search", ReadOnly = true, OpenWorld = false)]
    [Description("Search the selected engine editor's assets with pagination (peers that advertise the assets capability, such as Unreal and Godot). Classes: model, texture, material. Includes Libera-only tags, semantic usage and atlas metadata; use these to select fire/flash/impact hitmark textures rather than guessing from filenames.")]
    public static async Task<string> Search(PreviewAssetStore assets, AssetMetadataStore metadata,
        [Description("Search text; empty lists all matching classes.")] string query = "",
        [Description("model, texture, material, or empty for all classes.")] string assetClass = "",
        [Description("Zero-based page offset.")] int offset = 0,
        [Description("Maximum assets on this page.")] int limit = 32,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null,
        [Description("Optional engine folder, including descendants, e.g. /Game/VFX or res://vfx. Empty searches all permitted folders; tags are not required.")] string folder = "")
    {
        var page = await assets.CatalogAsync(query, assetClass, offset, limit, Peer(clientId), folder: folder);
        return Json(new { page.Total, page.Offset, assets = page.Assets.Select(asset => new
            { asset, metadata = metadata.Get(asset.Engine, asset.Path) }) });
    }

    [McpServerTool(Name = "libera_asset_folders", ReadOnly = true, OpenWorld = false)]
    [Description("Browse immediate child folders in a connected engine editor without loading asset objects. Empty folder lists the engine's roots (for example /Game and /Engine in Unreal, res:// in Godot). Results are paged; use a chosen path as libera_assets_search folder.")]
    public static async Task<string> Folders(PreviewAssetStore assets,
        [Description("Engine folder, e.g. /Game/VFX, or empty for roots.")] string folder = "",
        [Description("Zero-based folder page offset.")] int offset = 0,
        [Description("Optional editor peer GUID.")] string? clientId = null) =>
        Json(await assets.FoldersAsync(folder, offset, Peer(clientId)));

    [McpServerTool(Name = "libera_asset_details", ReadOnly = true, OpenWorld = false)]
    [Description("Read actual mesh material slots, overridable scalar/vector/texture parameters, texture dimensions and local metadata. Material schema generates stable dynamic pin IDs including slot and parameter association.")]
    public static async Task<string> Details(PreviewAssetStore assets, AssetMetadataStore metadata,
        [Description("Engine object path from libera_assets_search or local metadata.")] string path,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        var asset = await assets.DetailsAsync(path, Peer(clientId));
        return Json(new { asset, metadata = metadata.Get(asset.Engine, asset.Path),
            materialInputs = RenderNodeSchema.Describe(RenderNodeSchema.Encode(asset)) });
    }

    [McpServerTool(Name = "libera_asset_thumbnail", ReadOnly = true, OpenWorld = false)]
    [Description("Fetch a bounded PNG texture/asset thumbnail from the selected editor. includeImage defaults false to avoid unnecessary image data; true returns base64 PNG for local inspection.")]
    public static async Task<string> Thumbnail(PreviewAssetStore assets,
        [Description("Engine object path from libera_assets_search.")] string path,
        [Description("Requested thumbnail size in pixels.")] int size = 128,
        [Description("Include the PNG as base64 instead of metadata only.")] bool includeImage = false,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        var image = await assets.ThumbnailAsync(path, size, Peer(clientId));
        return Json(new { image.Path, image.Mime, image.Width, image.Height, bytes = image.Image.Length,
            imageBase64 = includeImage ? Convert.ToBase64String(image.Image) : null });
    }

    [McpServerTool(Name = "libera_asset_metadata_search", ReadOnly = true, OpenWorld = false)]
    [Description("Search Libera-only asset descriptions, tags and semantic usage (e.g flame hitmark, flash impact). Returns atlas layout/FPS for automatic sprite sample authoring. Does not query or modify engine asset files.")]
    public static string MetadataSearch(AssetMetadataStore metadata,
        [Description("Text to match in paths, descriptions, tags and semantic usage.")] string query,
        [Description("Optional engine name filter.")] string? engine = null,
        [Description("Maximum number of matching metadata rows.")] int limit = 100) =>
        Json(metadata.Search(query, engine, limit));

    [McpServerTool(Name = "libera_asset_metadata_set", Destructive = false, OpenWorld = false)]
    [Description("Store local semantic description/tags and sprite atlas columns/rows/FPS for an asset. Metadata belongs to Libera FX only; original engine assets are never edited.")]
    public static string MetadataSet(AssetMetadataStore metadata,
        [Description("Engine name owning the asset.")] string engine,
        [Description("Engine binding path identifying this asset.")] string path,
        [Description("Human-readable asset notes stored in LIBERA FX.")] string description = "",
        [Description("Intended usage, e.g. fire hitmark or flash impact.")] string semanticUsage = "",
        [Description("Search tags stored in LIBERA FX.")] string[]? tags = null,
        [Description("Number of atlas columns.")] int columns = 1,
        [Description("Number of atlas rows.")] int rows = 1,
        [Description("Atlas playback frames per second.")] double framesPerSecond = 12)
    {
        metadata.Set(engine, path, new AssetMetadata(engine, path, description, tags, semanticUsage,
            columns, rows, framesPerSecond));
        return Json(metadata.Get(engine, path));
    }

    [McpServerTool(Name = "libera_render_create_model", Destructive = false, OpenWorld = false)]
    [Description("Fetch a model's actual assigned material schema and add an Engine Model node (dynamic scalar/vector pins and texture properties) wired to a new Direct Draw's Model renderer, without replacing existing graph nodes. Returns the Engine Model id.")]
    public static async Task<string> CreateModel(ActiveGraphProvider graph, PreviewAssetStore assets,
        [Description("Model object path from libera_assets_search.")] string path,
        [Description("Optional horizontal graph coordinate.")] double? x = null,
        [Description("Optional vertical graph coordinate.")] double? y = null,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        var asset = await assets.DetailsAsync(path, Peer(clientId));
        return await Dispatcher.UIThread.InvokeAsync(() => Json(RenderNodeAuthoring.CreateModel(graph.Graph, asset, x, y).Id));
    }

    [McpServerTool(Name = "libera_render_create_sprite", Destructive = false, OpenWorld = false)]
    [Description("Create a Direct Draw sprite: the built-in sprite material with the texture, playing the atlas grid. Uses local atlas metadata by default; fps=0 shows one still cell. Existing graph content is preserved. Returns the Direct Draw id.")]
    public static async Task<string> CreateSprite(ActiveGraphProvider graph, PreviewAssetStore assets,
        AssetMetadataStore metadata,
        [Description("Texture object path from libera_assets_search.")] string path,
        [Description("Override the sprite atlas columns from metadata.")] int? columns = null,
        [Description("Override the sprite atlas rows from metadata.")] int? rows = null,
        [Description("Override atlas playback speed. Zero creates a static sprite.")] double? fps = null,
        [Description("Optional horizontal graph coordinate.")] double? x = null,
        [Description("Optional vertical graph coordinate.")] double? y = null,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        var asset = await assets.DetailsAsync(path, Peer(clientId));
        var settings = metadata.Get(asset.Engine, asset.Path);
        return await Dispatcher.UIThread.InvokeAsync(() => Json(RenderNodeAuthoring.CreateSprite(graph.Graph, asset,
            columns ?? settings.AtlasColumns, rows ?? settings.AtlasRows, fps ?? settings.FramesPerSecond, x, y).Id));
    }

    [McpServerTool(Name = "libera_render_assign_asset", Destructive = false, OpenWorld = false)]
    [Description("Assign an engine asset to a draw node: a model to an Engine Model node, a texture to an Engine Material node. A renderer card holds no asset: assign to the Engine Model / Engine Material wired to its Model / Material pin. Undoable; connections and values that still fit are kept. In the help: assets per target engine, recordedFor.")]
    [McpToolHelp("Assign an asset to a draw node (an Engine Model node takes a model, an Engine Material node a texture; renderer cards hold no asset: assign to the Engine Model / Engine Material wired to the card's '<card>: Model' / '<card>: Material' pin), updating dynamic material pins undoably. Compatible pose/material connections and existing values are kept; only invalidated material links are removed. Engine assets are set per target engine (#97): the asset is also recorded as that engine's asset for the node's slot (registering the engine project on first use), so each connected engine sets its own asset and Export VFX writes one package per engine. recordedFor names the engine project it was recorded for (null when the engine has no project identity).")]
    public static async Task<string> Assign(ActiveGraphProvider graph, PreviewAssetStore assets,
        [Description("Draw node GUID in the current graph.")] string nodeId,
        [Description("Replacement engine object path from libera_assets_search.")] string path,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        var asset = await assets.DetailsAsync(path, Peer(clientId));
        var project = await EngineProjectFor(assets, asset.Engine, Peer(clientId));
        return await Dispatcher.UIThread.InvokeAsync(() =>
        {
            if (!Guid.TryParseExact(nodeId, "D", out var id)) throw new McpException("Invalid nodeId.");
            var node = graph.Graph.Nodes.SingleOrDefault(node => node.Id == id) ?? throw new McpException("Node not found.");
            RenderNodeAuthoring.AssignAsset(graph.Graph, node, asset);
            var target = ResourceAssignment.TargetForParameter(node, "assetPath");
            var recorded = project is not null && target is not null && ResourceAssignment.Location(target) is not null;
            if (recorded) ResourceAssignment.Record(graph.Graph, node, asset, target!, project!);
            return Json(new { node.Id, pins = node.Definition.InputPorts, recordedFor = recorded ? project : null });
        });
    }

    // The engine project of the connected editor for an engine (registered on first use), or null.
    private static async Task<LiberaFx.Models.Resources.EngineProjectIdentity?> EngineProjectFor(PreviewAssetStore assets,
        string engine, Guid? peer)
    {
        var candidates = assets.EnginePeers(engine);
        var id = peer is { } chosen && candidates.Contains(chosen) ? chosen : candidates.Count == 1 ? candidates[0] : (Guid?)null;
        if (id is null) return null;
        var state = await assets.EngineProjectAsync(id.Value);
        if (state.ProjectState == "Unregistered") state = await assets.EngineProjectAsync(id.Value, "initialize");
        return state is { ProjectState: "Ready", Project: { } project } ? project : null;
    }

    [McpServerTool(Name = "libera_target_engines", Destructive = false, OpenWorld = false)]
    [Description("Read or set the active effect's target engines (#97): the engines it is made for. Each engine asset slot holds one asset per target engine, and Export VFX writes Name.<engine>.lfxp for each. Engines come from definition files (built-in Unreal, Unity, Godot plus <data root>/LiberaFx/Engines/*.json). Omit engines to read; pass the full list to set it (undoable, at least one). Returns targets and every known engine with its file suffix and coordinates (#204: axes = the engine axis of effect X, Y, Z, signed; unitsPerMetre; up; rightHanded).")]
    public static async Task<string> TargetEngines(ActiveGraphProvider graph,
        [Description("Engine ids to target, e.g. [\"Unreal\", \"Godot\"]; omit to only read.")] string[]? engines = null)
    {
        return await Dispatcher.UIThread.InvokeAsync(() =>
        {
            var workspace = graph.Graph;
            if (engines is not null)
            {
                if (engines.Length == 0 || engines.Any(name => EngineTargets.Find(name) is null))
                    throw new McpException($"Target engines must be a non-empty subset of {string.Join(", ", EngineTargets.All)}.");
                foreach (var engine in EngineTargets.All.Where(engines.Contains)) workspace.SetTargetEngine(engine, true);
                foreach (var engine in EngineTargets.All.Where(name => !engines.Contains(name))) workspace.SetTargetEngine(engine, false);
            }
            return Json(new
            {
                targets = workspace.TargetEngines,
                known = EngineTargets.Definitions.Select(engine => new
                {
                    engine.Id, engine.DisplayName, engine.FileSuffix,
                    coordinates = engine.Coordinates is { } basis
                        ? new { axes = basis.Axes, basis.UnitsPerMetre, up = basis.Up, rightHanded = basis.RightHanded }
                        : null
                })
            });
        });
    }

    [McpServerTool(Name = "libera_create_effect_sample", Destructive = false, OpenWorld = false)]
    [Description("Append a complete undoable sample: color-box (Time/Sin drives an actual exposed model material color), sprite, sprite-animation, or hitmark (HDR flash tint, alpha fade and atlas playback). path may be omitted when semanticQuery uniquely matches Libera metadata. Inspect returned render status to verify engine application. Existing nodes remain unchanged.")]
    public static async Task<string> CreateSample(ActiveGraphProvider graph, PreviewAssetStore assets,
        AssetMetadataStore metadata, EditorPlayback playback,
        [Description("color-box, sprite, sprite-animation, or hitmark.")] string style,
        [Description("Engine object path; omit to resolve via local metadata.")] string? path = null,
        [Description("Search text that must match exactly one local metadata entry when path is absent. Defaults to style.")] string? semanticQuery = null,
        [Description("Hitmark duration in seconds.")] double duration = 0.5,
        [Description("Start playback immediately after adding the sample.")] bool autoplay = false,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        if (path is null)
        {
            var matches = metadata.Search(semanticQuery ?? style, "Unreal", 2);
            if (matches.Count != 1) throw new McpException("Provide a path or a unique semantic metadata query.");
            path = matches[0].Path;
        }
        var asset = await assets.DetailsAsync(path, Peer(clientId));
        var settings = metadata.Get(asset.Engine, asset.Path);
        return await Dispatcher.UIThread.InvokeAsync(() =>
        {
            var before = graph.Graph.Nodes.Select(node => node.Id).ToHashSet();
            _ = AssetEffectAuthoring.Create(graph.Graph, asset, settings, style, duration);
            if (autoplay)
            {
                playback.Pause();
                playback.StartText = "0";
                playback.EndText = (style == "hitmark" ? duration * playback.Snapshot.FramesPerSecond :
                    10 * playback.Snapshot.FramesPerSecond).ToString(System.Globalization.CultureInfo.CurrentCulture);
                playback.Frame = 0;
                playback.Loop = style != "hitmark";
                playback.Play();
            }
            return Json(new { style, asset.Path, addedNodes = graph.Graph.Nodes.Where(node => !before.Contains(node.Id))
                .Select(node => new { node.Id, node.Name, kind = node.Definition.Kind,
                    inputPorts = node.Definition.InputPorts }), autoplay });
        });
    }

    [McpServerTool(Name = "libera_render_status", ReadOnly = true, OpenWorld = false)]
    [Description("Read last actual engine render application: matching program sequence, evaluated time, model material parameter values, sprite frame/UV rectangle and errors. This is engine feedback, not a claimed GPU timing measurement.")]
    public static string RenderStatus(PreviewAssetStore assets,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null) =>
        Json(assets.RenderStatus(Peer(clientId)));

    [McpServerTool(Name = "libera_create_game_effect", Destructive = false, OpenWorld = false)]
    [Description("Append a simple building block, not a finished look. Finished game effects come from libera_create_particle_sample: HitMarkBasic, HitMarkFire, HitMarkCritical, ReferenceExplosion, ReferenceFire, ReferenceMagicCircle, ReferenceAura, LightningStrikeToon, WeatherRain, WeatherSnow. Archetypes here: HitImpact, HitSlash, FireMagic, MagicCircle, DarkMagic, LightMagic, HealingMagic, DustPuff, Explosion, Rain, Snow, Lightning. Rain and snow follow the camera. Lightning is a painted violet strike, 9 m high, over after 1 s: duration and theme do not change it.")]
    public static async Task<string> CreateGameEffect(ActiveGraphProvider graph,
        [Description("HitImpact, HitSlash, FireMagic, MagicCircle, DarkMagic, LightMagic, HealingMagic, DustPuff, Explosion, Rain, Snow or Lightning.")] string archetype,
        [Description("Particle lifetime or fade duration, 0.05–30 seconds. Omit for a suitable per-template default.")] double? duration = null,
        [Description("auto, fire, dark, light, heal, ice or earth.")] string theme = "auto") =>
        await Dispatcher.UIThread.InvokeAsync(() =>
        {
            if (GameEffects.HasItsOwnLook(archetype) && (duration is not null || theme != "auto"))
                throw new McpException(archetype + " has a length (1 s) and colours of its own. Leave out duration and theme, and change the colours in its Bolt material, block Colours.");
            var seconds = duration ?? GameEffects.DefaultDuration(archetype);
            var sample = GameEffects.Create(archetype, seconds, theme);
            var before = graph.Graph.Nodes.Select(node => node.Id).ToHashSet();
            graph.Graph.PasteDocument(sample, 40, 40);
            return Json(new { archetype, duration = seconds, theme, runtimeExecuted = false,
                addedNodes = graph.Graph.Nodes.Where(node => !before.Contains(node.Id)).Select(node => node.Id).ToArray() });
        });

    [McpServerTool(Name = "libera_create_particle_sample", Destructive = false, OpenWorld = false)]
    [Description("Append a finished, editable sample effect at the root graph as one undoable edit: CPU and GPU particles, fluids, fields, ribbons, fire, lightning, hits, fireworks, camera weather. A good start for a similar effect. An unknown style returns the full list of style names. Styles to start from: CpuRadial, CpuFountain, DarkFlame, ToonFlame, FireBreath, LightningStrike, HitMarkBasic, Fireworks, CpuRibbonFaceCamera, FluidSmoke, FluidFire, Fluid3DSmoke, GpuFireworks. In the help: what each style shows and which feature it teaches.")]
    [McpToolHelp("Append an editable CPU/GPU particle, Fluid2D or Fluid3D sample (one undoable edit, its World Field / World Topology / Attribute graphs included). Paste it at the root graph. No imported assets or hand-written GPU JSON needed. Styles: CpuRadial, CpuFountain, CpuMeshSurface, CpuPointSetTopology (#103: a wire ball and a ring. Ball: Point Set, Spatial topology Web, a Derived Field that pulls dust onto its lines. Ring: tagged Point Set, a Field that remembers its points, topology Lattice, Topology Points, sparks born along it), CpuWaterMagic (#489: a spell of water that gathers, bursts at 3.95 s and tears into drops; CPU metaballs whose place is a function of their number and the time, one angle from the seed for each play, place and size from the owner, game signal WaterBurst), WeatherRain, WeatherSnow, WeatherClouds and WeatherCloudsOpen (#163: weather for a camera at 9 to 11 m that looks along +Z; rain and snow in three depths with a ground at height 0 and an Effect Warmup; clouds as three large sprites whose form and light are Procedural Textures drawn once; in WeatherCloudsOpen a hole grows in the cloud from 1.5 s on; the near flakes of WeatherSnow are snow crystals), SnowCrystals (#542: crystals that grow while they sink; a Procedural Texture with the group Snow Crystal, calculated once at export, and a Procedural Material with Snow Crystal Look, whose Growth reads the age), CpuToonSmoke (#468: the smoke of a drawn explosion out of 74 lumpy Procedural Models with four painted tones, fire inside and holes at the end; Input Property Burning 0 dust to 1 heavy smoke, 12 drawings a second), CpuScanDome (#476: a dome of points joined by lines that opens around the player, sways and goes after 7 s; Point Set, Spatial topology Net, a Direct Ribbon and one particle for each joint whose Render Graphs move the points with the same nodes; Input Properties Seconds and Stay Until Finished), DirectPointSetRings (#183: no particles; a Disk Point Set sorted by Sort Points, joined by Point Order into ◆ Rim and drawn by four Direct Ribbons that size and spin it by their Draw Matrix), DarkFlame and ToonFlame (#357: a flame of darkness, not a natural fire, drawn by a Procedural Texture out of Noise, Curve, Displace and Color Ramp, shown by one large and many small sprites, with embers and a glow; FireBreath (#357: a stream of fire along +Z that burns until the game calls Finish); LightningStrike (#357: one realistic strike from the sky, over by itself after 1.3 s), LightningStrikeToon (the painted strike, violet with a soft light, over after 1 s) and LightningStrikeInk (the same painted strike, light blue with a dark line around it); start here for Displace), DirectPetals (#192: no particles; one Procedural Model with branches: a bent Leaf repeated by a radial Array, Merge with a Sphere, Copy to Points onto a Sphere; its Bend angle is a pin driven by Effect Age), CpuSharedChandelier (#201: one effect lights the candles of every chandelier: External Points From = Shared name SM_Chandelier/Candles, which the game publishes with a Libera Point Source on each chandelier; registers the name in the active project), DirectSharedChains (#193: one effect hangs and sways the chain of every chandelier: External Points From = Shared name SM_Chandelier/Chain with the attribute InvMass, Constrain Points with the World Field Breeze, Point Order ◆ Chains, Direct Ribbon; registers the name), CpuCurveSweep, CpuPointAttributes, CpuTextBurst (#116: a Text card as a Point Set, one particle for each point; Letter delays each letter, LetterCenter throws it apart), CpuDroneShowBreak (#355: 420 particles that never die; a chain of Lerps in Update moves each Goal from Point Set to Point Set and a Spring flies there; they make way for a World Field and, when hit, remember it in the attribute Broken for, blink white and fall), HitMarkBasic, HitMarkFire and HitMarkCritical (#354: hit marks for a game, all on one clock: core and light at 0 s, largest at 0.05 s, empty middle at 0.1 s, body gone at 0.2 s; fire leaves black smoke, a critical hit a broken ring and a long cross), HitShield (#348: a dome of hexagons; the Signal ShieldHit with a world position starts a wave over its tiles), CpuLogoMorph (#102: two logo Point Sets coloured by Point Texture nodes; particles arrive on logo B while Arrive Color blends Source Color into Target Color), CpuConstraintRope and CpuConstraintCloth (#193: Constraint Solver links from ◆ topologies: rope = Chain, drawn as a Ribbon with strands, cloth = two merged Custom Topologies plus a bend topology), CpuConstraintClothOnBall (#193: a loose cloth falls on a ball and a floor, two Constraint Shape cards above the Constraint Solver; play it at the origin), SolarSystem (planets around a sun: Transform nodes joined by Parent, procedural spheres), GpuDecalLights (rings of light that a GPU system draws on the ground with the GPU Decal Renderer), DirectRubberBand (#193: no particles; Constrain Points on a Disk-rim Point Set, closed Point Order ◆ Band, Direct Ribbon), CpuMetaball, GpuMetaball, DirectMetaball, HitFlash (post process values), DistortionShockwave and DistortionTrailFade (render targets: Distortion slot), CameraRainVolume (camera-relative wrap volume, Camera bounds), CameraSnowFollow (Camera Anchor emission; Owner Discontinuity: near jump keeps, far jump kills + prefills), CameraDustAhead (Camera Anchor position+yaw; Owner Discontinuity relocates), GpuCameraSnowFollow (the GPU twin of CameraSnowFollow: GPU Particle Discontinuity inputs read by the GPU Update), CpuRibbonFaceCamera (one Chain ring closed with the Ribbon card's Loop, drawn by three cards: the Ribbon Facing presets target, camera and ground), CpuGlowTrails (#149: Trail Max Length, Tile (World) UVs, taper by Normalized Age along the strip), Fireworks, FieldTethers, FieldExplosion (Gather pulls embers in, then the growing shell of Blast throws them out: Delay, Growth, Shell, physics, Linger), FieldSmokeSwirl (four Fields summed with Composite Field move toon smoke: Pull draws in, Swirl turns, Curl frays, a delayed Push clears; Masked Procedural Material), FieldPlasmaBall, FieldActorSwarm (Actor Field: a Libera Field Source tagged Libera.Player scatters, gathers or circles three swarms that spring back home), CpuDriftHome (#197 moving Home: Update moves each particle's Home with the curl-noise drift only and a Spring pulls the particle to it, so a swarm a World Field Blast scatters rejoins the flow it would have followed), CpuPointSetFireworks (Event Points: rocket deaths become 140-spark bursts, each spark with its own direction from the remainder of Spawn Index ÷ K; the burst opens round and Springs its sparks to Goals on the outline of a Point Set, a star; drops that hit the ground fire Emit Event and become 6 splash droplets; Point Set Count Events so far × K, Spawn Index), GpuFireworks (#212: a willow on the GPU: GPU rocket deaths spawn 96 GPU stars each with no CPU readback, drawn with trails by a GPU Ribbon Renderer; Events so far × K in a GPU system's Emission), CpuCollideSparks, CpuCollideRain and GpuCollideDebris (#167: Collide Plane / Box and GPU Collide Shape without a Field; the sparks also bounce off what the camera sees via Collide Scene Depth, for which the engine hands the depth; rain Hits fire Emit Event for CPU splashes, hard GPU Hits for CPU flashes), GpuRibbonDust (ribbons light and stir 70,000 grains of GPU dust through a Derived Field and a Line Velocity Field of their Trails), GpuRibbonSleeve (the same with thin ribbons that wear a sleeve of glowing grains: the Fields read a second Trail, half a second long), GpuCurl100k, GpuCurlTurbulence, GpuFluidVelocity, FluidSmoke (Fluid 2D smoke that leans in the wind of the World Field Air), FluidShallowWater, FluidFire, Fluid3DSmoke, Fluid3DFire, Fluid3DWater, Fluid3DSpray (#399: drops thrown by a jet that falls into a pool), Fluid3DSprayFoam (the same with patches of foam that lie on the water), Fluid3DRockingTank (#498: a closed tank that a wind Field with a changing strength pushes to and fro, with foam), Fluid3DCloud (#528: a still cloud that an SDF Field fills, lit by the scene), FluidToonGround (#346: a ring of ground smoke with a drain, in flat tones through the group Toon Shading), Fluid3DParticles, Fluid3DThickSmoke and Fluid3DExplosion (lit by the scene's main light, with a natural end), Fluid3DWorldField, FieldFluidCarry, FieldParticleVortex and FieldParentExplosion (Particle Fields), SparkPortal (#557: a portal of CPU and GPU sparks round a window to another place), the Effect-Graph-only reference effects ReferenceFire, ReferenceSmoke, ReferenceSparks, ReferenceExplosion, ReferenceMuzzleFlash, ReferenceMagicCircle, ReferenceTrail, ReferenceLandingDust, ReferenceSplash, ReferenceAura, ReferenceBeam, ReferenceToonFlame (a Masked Procedural Material: flat colours, hard edges) and ReferenceMagicFire (#284: a campfire that follows the exposure beside a magic fire whose Procedural Material ends in Exposure Compensation 1) (layers of CPU particles with size/colour over life, plus Direct Draw rings; ReferenceExplosion and ReferenceMagicCircle also draw a Direct Decal Renderer; ReferenceTrail draws a Ribbon Point History with Max Length; ReferenceLandingDust and ReferenceSplash bounce on the ground with Collide Plane; ReferenceBeam draws a procedural Cylinder placed by Transform Between Points between two moving points built with Compose Vector3 (#206: Start/End → position, aim, length); see docs moving-from-*.md) and others; an unknown style returns the full list of this editor. All source graphs use X-right/Y-up/Z-forward and metres. GPU/fluid visibility requires a connected supported GPU host; capacity is not live count.")]
    public static async Task<string> CreateParticleSample(ActiveGraphProvider graph, EditorPlayback playback,
        [Description("Exact sample style; use CpuFountain for the simple continuous fountain starter (Emitter Rate only) and CpuRadial for a one-shot burst (Emission Start → Initial Burst; several bursts: delay, repeats and interval of the Burst card); CpuPointFile puts one particle on each point of a file (libera_point_file reads another one); CpuButterflies draws a model that moves by itself (Vertex Animation).")] string style = "CpuFountain",
        [Description("Start playback with an appropriate timeline range.")] bool autoplay = false,
        ViewModels.Main.MainViewModel? documents = null) =>
        await Dispatcher.UIThread.InvokeAsync(() =>
        {
            if (!BundledSamples.Names.Contains(style, StringComparer.Ordinal))
            {
                throw new McpException("Unknown sample style. Styles: " + string.Join(", ", BundledSamples.Names));
            }
            var registered = RegisterSharedNames(documents, style);
            var sample = BundledSamples.Open(style);
            var before = graph.Graph.Nodes.Select(node => node.Id).ToHashSet();
            graph.Graph.PasteDocument(sample, 40, 40);
            if (autoplay)
            {
                playback.Pause(); playback.StartText = "0";
                playback.EndText = style == "Fireworks" ? "300" : "1200";
                playback.Frame = 0; playback.Play();
            }
            return Json(new { style, coordinates = "X-right/Y-up/Z-forward; metres",
                addedNodes = graph.Graph.Nodes.Where(node => !before.Contains(node.Id)).Select(node => node.Id).ToArray(),
                registeredSharedNames = registered, runtimeExecuted = false });
        });

    // #201: a sample that reads shared Point Set names registers the missing ones in the active project, so it compiles.
    private static string[] RegisterSharedNames(ViewModels.Main.MainViewModel? documents, string style)
    {
        var wanted = BundledSamples.SharedNames(style);
        if (wanted.Count == 0 || documents is null) return [];
        var profiles = documents.TeamProfiles;
        var current = profiles.Active.EffectiveSharedPointNames;
        var missing = wanted.Where(item => current.All(existing => existing.Id != item.Id && existing.Name != item.Name)).ToArray();
        if (missing.Length == 0) return [];
        if (!profiles.SaveSharedPointNames(profiles.Active.Id, [.. current, .. missing])) throw new McpException(profiles.Status);
        return missing.Select(item => item.Name).ToArray();
    }

    [McpServerTool(Name = "gpu_runtime_status", ReadOnly = true, OpenWorld = false)]
    [Description("Read the selected GPU-capable editor's last actual GPU preview feedback, interpreter mode, program sequence, container capacity, playback state and errors. Null means no feedback yet; capacity is not a live particle count. Source-export runtimeExecuted remains false.")]
    public static string GpuRuntimeStatus(PreviewAssetStore assets,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null) =>
        Json(assets.GpuStatus(Peer(clientId)));

    [McpServerTool(Name = "libera_preview_reconnect", Destructive = false, OpenWorld = false)]
    [Description("Ask exactly the selected editor to reconnect its preview transport. Acknowledgement means the request was received; verify a new peer in libera_preview_clients. Never restarts the entire engine.")]
    public static async Task<string> Reconnect(PreviewAssetStore assets,
        [Description("Exact editor peer GUID to reconnect, from libera_preview_clients.")] string clientId)
    {
        await assets.ReconnectAsync(Peer(clientId)!.Value);
        return """{"acknowledged":true}""";
    }

    [McpServerTool(Name = "libera_preview_playback", Destructive = false, OpenWorld = false)]
    [Description("Control the shared editor timeline directly, rather than graph-only keyboard simulation. Frame is clamped to the existing playback range.")]
    public static async Task<string> Playback(EditorPlayback playback,
        [Description("True plays, false pauses, and omission preserves the current state.")] bool? playing = null,
        [Description("Optional frame number to seek to, not seconds.")] double? frame = null,
        [Description("Playback speed multiplier: 0 pauses effect time, 0.25 is quarter speed, 1 is normal.")] double? timeScale = null,
        [Description("Loop on or off; omission preserves it.")] bool? loop = null,
        [Description("Loop count: 0 loops forever, N stops on the last frame after N passes. Effect time never rewinds when the timeline wraps.")] int? loopCount = null) =>
        await Dispatcher.UIThread.InvokeAsync(() =>
        {
            if (timeScale is { } ratio)
            {
                if (!double.IsFinite(ratio) || ratio < 0 || ratio > 100) throw new McpException("Invalid Time Scale.");
                playback.TimeScale = ratio;
            }
            if (loop is { } looping) playback.Loop = looping;
            if (loopCount is { } passes)
            {
                if (passes < 0) throw new McpException("Invalid loop count.");
                playback.LoopLimit = passes;
            }
            if (frame is { } value)
            {
                if (!double.IsFinite(value)) throw new McpException("Invalid frame.");
                playback.Frame = value;
            }
            if (playing == true) playback.Play();
            else if (playing == false) playback.Pause();
            return Json(playback.Snapshot);
        });
}

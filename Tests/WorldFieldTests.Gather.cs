using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Particle Field (#120 phase 2, docs/design/field-kinds.md §10.6): the compiler row, its CPU and GPU sources, the
// GPU program's particleFields entry, the editor lag notes, and what a CPU reader gets from the native gather.
internal static partial class WorldFieldTests
{
    public static void ParticleFields()
    {
        var definition = Definition(WorldFieldTable.GatherKind);
        Require(definition.Layers.SequenceEqual(["field", "localField"]) && definition.OutputPorts!.Single().PortType == "Field" &&
            definition.Parameters.All(item => item.DisplayNameKey is not null) && WorldFieldTable.IsFieldKind(WorldFieldTable.GatherKind) &&
            WorldFieldTable.IsLocalKind(WorldFieldTable.GatherKind), "Particle Field lives in the World and Local Field graphs with a Field output.");

        // CPU source: the system carries the row's internal tag; the row packs its gather tail.
        var crowd = Kind(WorldFieldTable.GatherKind, "Crowd", ("system", "Leaf"), ("channel", 0d), ("extent", new[] { 4d, 4, 4 }), ("cell", 1d),
            ("fullDensity", .25));
        var fields = Fields([crowd]);
        var effect = Reader("Leaf", fields, "Crowd", ("force", "x"), ("force", "y"), ("influence", null), ("count", null));
        var table = WorldFieldTable.Extract(effect);
        var row = table.Fields[table.Find("Crowd")];
        Require(row.Kind == WorldFieldKind.Gather && row.Gather is { Source: WorldFieldGatherSource.Cpu, Channel: WorldFieldGatherChannel.Density } &&
            row.QueryTags.SequenceEqual([WorldFieldTable.GatherTag(0)]) && WorldFieldTable.GatherDims(row).SequenceEqual([8, 8, 8]),
            "A Particle Field over a CPU system reads it through an internal tag.");
        Require(table.SystemTags(effect.Nodes.Single(node => node.Name == "Leaf")).Contains(WorldFieldTable.GatherTag(0)),
            "The gathered CPU system carries the Particle Field's tag.");

        Expect(() => WorldFieldTable.Extract(Reader("Leaf", Fields([Kind(WorldFieldTable.GatherKind, "C", ("system", "Missing"))]), "C",
            ("force", "x"), ("force", "y"), ("influence", null), ("count", null))), "not a CPU or GPU particle system");
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.GatherKind, "C", ("system", "Leaf"), ("extent", new[] { 40d, 4, 4 }), ("cell", .5))])),
            "at most 64 along an axis");
        Expect(() => WorldFieldTable.Extract(Fields([Kind(WorldFieldTable.GatherKind, "C", ("system", "Leaf"), ("channel", 2d))])), "name the custom attribute");
        Expect(() => WorldFieldTable.Extract(Reader("Leaf", Fields([Kind(WorldFieldTable.GatherKind, "C", ("system", "Leaf"), ("channel", 2d),
            ("attribute", "Heat"))]), "C", ("force", "x"), ("force", "y"), ("influence", null), ("count", null))), "custom attribute");

        // The reader's own particles at x = 1 and 2 (read as of the frame start): density pushes each away from the other.
        var (one, two) = Leaves(effect, 3);
        Require(one[2] > 0 && two[2] > 0 && one[0] < 0 && two[0] > 0 && Math.Abs(one[1]) < 1e-9,
            $"A Particle Field pushes particles away from crowded cells: {string.Join(", ", one)} / {string.Join(", ", two)}");
        var (first, _) = Leaves(effect, 1);
        Require(first[2] == 0, "The first frame reads an empty Particle Field (the source is captured at the frame start).");
        var localEffect = Reader("Leaf", WithLocal(new GraphSnapshot([], []), [], [crowd]), "Crowd",
            ("force", "x"), ("force", "y"), ("influence", null), ("count", null));
        var (localOne, localTwo) = Leaves(localEffect, 3);
        Require(localOne.SequenceEqual(one) && localTwo.SequenceEqual(two), "A Local Particle Field reads like the World one.");

        GatherFixtureTellsSomething();

        // The node and its readers note the lag.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(effect);
        var fieldLayer = workspace.CreateSnapshot().Nodes.Single(node => node.Kind == GraphLayers.FieldKind);
        workspace.EnterScopeGraph([fieldLayer.Id]);
        var node = workspace.Nodes.Single(item => item.BaseDefinition.Kind.Value == WorldFieldTable.GatherKind);
        Require(node.IsFieldCollect && node.FieldReadbackSummary == LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.Gather.Cpu"),
            "A Particle Field over a CPU system notes its frame lag: " + node.FieldReadbackSummary);

        // GPU source: no tag; the GPU program carries a particleFields entry (attribute names resolved to words of the particle).
        var gpuFields = Fields([Kind(WorldFieldTable.GatherKind, "Heat", ("system", "Sparks"), ("channel", 2d), ("attribute", "Heat"),
            ("offset", new[] { 1d, 0, 0 }), ("extent", new[] { 2d, 2, 2 }), ("cell", .5))]);
        var gpuEffect = gpuFields with { Nodes = [.. gpuFields.Nodes, GpuSparks("Sparks")] };
        var gpuTable = WorldFieldTable.Extract(gpuEffect);
        Require(gpuTable.Fields[0].Gather!.Source == WorldFieldGatherSource.Gpu && gpuTable.Fields[0].QueryTags.Count == 0,
            "A Particle Field over a GPU system has no internal tag.");
        var json = global::System.Text.Encoding.UTF8.GetString(SpawnableGroupPackage.Compile(gpuEffect).RootGpuPrograms);
        var start = json.IndexOf("\"particleFields\"", StringComparison.Ordinal);
        Require(start >= 0, "The GPU program JSON names its particleFields: " + json[..Math.Min(json.Length, 400)]);
        var entries = FindArray(JsonDocument.Parse(json).RootElement, "particleFields")!.Value;
        var entry = entries[0];
        Require(entries.GetArrayLength() == 1 && entry.GetProperty("field").GetInt32() == 0 && entry.GetProperty("channel").GetInt32() == 2 &&
            entry.GetProperty("dims").EnumerateArray().Select(item => item.GetInt32()).SequenceEqual([8, 8, 8]) &&
            entry.GetProperty("boxMin").EnumerateArray().Select(item => item.GetDouble()).SequenceEqual([-1d, -2, -2]) &&
            entry.GetProperty("cell").GetDouble() == .5 && entry.GetProperty("customWidth").GetInt32() == 3 && entry.GetProperty("customOffset").GetInt32() >= 0,
            $"The GPU program feeds its Particle Field: {entry}");
        var gpuWorkspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        gpuWorkspace.InitializeFromSnapshot(gpuEffect);
        gpuWorkspace.EnterScopeGraph([gpuWorkspace.CreateSnapshot().Nodes.Single(item => item.Kind == GraphLayers.FieldKind).Id]);
        var gpuNode = gpuWorkspace.Nodes.Single(item => item.BaseDefinition.Kind.Value == WorldFieldTable.GatherKind);
        Require(gpuNode.FieldReadbackSummary == LiberaFx.Services.Settings.LocalizationService.Shared.Get("Field.Gather.Gpu", 2, 3, 8d),
            "A GPU Particle Field notes the readback lag and its bytes a frame (8³ cells × 16 B = 8 KB): " + gpuNode.FieldReadbackSummary);
        var wrongAttribute = Fields([Kind(WorldFieldTable.GatherKind, "Heat", ("system", "Sparks"), ("channel", 2d), ("attribute", "Missing"))]);
        Expect(() => SpawnableGroupPackage.Compile(wrongAttribute with { Nodes = [.. wrongAttribute.Nodes, GpuSparks("Sparks")] }),
            "no float custom attribute of that name");
        // #225: an attribute nothing writes is not stored. Its field counts the particles (Influence) and its sums stay 0.
        var silent = SpawnableGroupPackage.Compile(gpuFields with { Nodes = [.. gpuFields.Nodes, GpuSparks("Sparks", writeHeat: false)] });
        var silentJson = global::System.Text.Encoding.UTF8.GetString(silent.RootGpuPrograms);
        var silentEntry = FindArray(JsonDocument.Parse(silentJson).RootElement, "particleFields")!.Value[0];
        Require(silentEntry.GetProperty("channel").GetInt32() == 0 && silentJson.Contains("\"unwrittenAttributes\":[\"Heat\"]") &&
            WorldFieldTable.Extract(gpuEffect).Fields[0].Gather!.Channel == WorldFieldGatherChannel.Attribute,
            "A Particle Field of an attribute nothing writes gathers the count only: " + silentEntry);
    }

    private static JsonElement? FindArray(JsonElement element, string name)
    {
        if (element.ValueKind == JsonValueKind.Object)
            foreach (var property in element.EnumerateObject())
            {
                if (property.Name == name && property.Value.ValueKind == JsonValueKind.Array) return property.Value;
                if (FindArray(property.Value, name) is { } found) return found;
            }
        else if (element.ValueKind == JsonValueKind.Array)
            foreach (var item in element.EnumerateArray())
                if (FindArray(item, name) is { } found) return found;
        return null;
    }

    private static GraphNodeSnapshot GpuSparks(string name, bool writeHeat = true)
    {
        var state = new GpuEditorState();
        var heat = new AttributeDeclaration("Heat", GpuType.Float3) { Key = Guid.NewGuid() };
        var spawn = GpuDsl.Compile("@Position = float3(0, 0, 0); @Lifetime = 100;" + (writeHeat ? " @Heat = float3(1, 2, 3);" : ""), "spawn", KernelStage.Spawn,
            options: new DslLoweringOptions { AttributeDeclarations = [.. state.Program.Attributes, heat] });
        var update = GpuDsl.Compile("@Velocity = float3(0, 0, 0);" + (writeHeat ? " @Heat = @Heat;" : ""), "update", KernelStage.Update,
            options: new DslLoweringOptions { AttributeDeclarations = [.. state.Program.Attributes, heat] });
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with
            {
                Capacity = 4, InitialBurst = 1, SpawnRate = 0, Kernels = [spawn, update],
                Attributes = [.. state.Program.Attributes, heat]
            }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
    }
}

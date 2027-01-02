using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Point Set nodes in CPU particle stages (docs/design/point-sets-attributes.md). Point Set
// Sample, Read Point Attributes and Point Set Info lower to runtime nodes that name the Point
// Set by its index in the scope's table (Attribute Graph order), and attributes by their column.
public static partial class CpuParticleCompilation
{
    // The Location channels follow the user's custom channels; the slot is known only after both stages.
    internal const int LocationSlotPending = -2;

    // 6 Binormal and 7 Scale read a curve's frame and knot scale (#105); other sets give normal x tangent and 1.
    // 8 BoneIndices and 9 BoneWeights (#101): a skinned set's four bones and weights. The place here is the runtime attribute.
    private static readonly string[] AttributeColumns = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Binormal", "Scale", "BoneIndices", "BoneWeights"];

    private static GraphNodeSnapshot RuntimeNode(string kind, Guid id, GraphNodeSnapshot near, params (string Id, double Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        return new GraphNodeSnapshot(id, definition.Kind, definition.Name, near.X, near.Y, definition.PortType, definition.PortCategory,
            Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, "float", JsonSerializer.SerializeToElement(value.Value))).ToArray());
    }

    private static Guid PointSetId(Guid node, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.PointSet.v1:{node:D}:{role}")).AsSpan(0, 16), true);

    internal static string ParameterText(GraphNodeSnapshot node, string id, string fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? fallback : fallback;

    private static double ParameterNumber(GraphNodeSnapshot node, string id, double fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble() : fallback;

    // The table index of a Point Set; records that the scope reads it.
    private static int PointSetIndex(GraphNodeSnapshot node, PointSetTable table, HashSet<string> used)
    {
        var name = ParameterText(node, "pointSet", "").Trim();
        if (name.Length == 0) throw new InvalidDataException($"'{node.Name}' needs a Point Set: choose one from the Attribute Graph.");
        var index = table.IndexOf(name);
        if (index < 0) throw new InvalidDataException(
            $"Point Set '{name}' is not in the Attribute Graph. Add a Point Set Output named '{name}'.");
        used.Add(name);
        return index;
    }

    // #101 Index mode of a Point Set Sample: Wrap (as given), Clamp (stop at the last element) or Fit (spread an index
    // over another set's count: floor(i * count / max(count of Fit to, 1)), so particle i of set A finds its partner in B).
    // Lowers to Point Set Info counts and plain math feeding the Index input; random picks (no index) are left alone.
    private static void LowerIndexMode(GraphNodeSnapshot node, int set, GraphConnectionSnapshot? wired, int domain, double indexParameter, PointSetTable table,
        HashSet<string> names, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var mode = ParameterText(node, "indexMode", "wrap");
        if (mode is not ("wrap" or "clamp" or "fit")) throw new InvalidDataException($"'{node.Name}' has an unknown Index mode '{mode}'.");
        if (mode == "wrap") return;
        var incoming = edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "index");
        if (incoming is null && indexParameter < 0) return; // random picks have no index to map
        GraphNodeSnapshot Add(string kind, string role, params (string Id, double Value)[] values)
        {
            var added = RuntimeNode(kind, PointSetId(node.Id, "index:" + role), node, values);
            nodes.Add(added);
            return added;
        }
        // The index as a node output: the wired source, or the parameter through a Multiply by 1.
        GraphConnectionSnapshot From(GraphNodeSnapshot target, string port) => incoming is not null
            ? incoming with { TargetNodeId = target.Id, TargetPortId = port }
            : new GraphConnectionSnapshot(Add("Multiply", "constant", ("a", indexParameter), ("b", 1)).Id, target.Id, port);
        if (incoming is not null) edges.Remove(incoming);
        var count = Add("CpuParticlePointSetRuntimeCount", "count", ("set", set), ("domain", domain));
        if (wired is not null) edges.Add(wired with { TargetNodeId = count.Id, TargetPortId = "set" });
        GraphNodeSnapshot result;
        if (mode == "clamp")
        {
            var last = Add("Subtract", "last", ("a", 0), ("b", 1));
            result = Add("Min", "clamp", ("a", 0), ("b", 0));
            edges.Add(new(count.Id, last.Id, "a", "value"));
            edges.Add(From(result, "a"));
            edges.Add(new(last.Id, result.Id, "b"));
        }
        else
        {
            var other = ParameterText(node, "fitTo", "").Trim();
            if (other.Length == 0) throw new InvalidDataException($"'{node.Name}': Index mode Fit needs a Point Set in Fit to (the set the index counts through).");
            var otherIndex = table.IndexOf(other);
            if (otherIndex < 0) throw new InvalidDataException($"Point Set '{other}' is not in the Attribute Graph. Add a Point Set Output named '{other}'.");
            names.Add(other);
            var otherCount = Add("CpuParticlePointSetRuntimeCount", "fitCount", ("set", otherIndex), ("domain", domain));
            var scaled = Add("Multiply", "scaled", ("a", 0), ("b", 0));
            var safe = Add("Max", "safe", ("a", 0), ("b", 1));
            var divided = Add("Divide", "divided", ("a", 0), ("b", 1));
            result = Add("Floor", "fit", ("a", 0), ("b", 1));
            edges.Add(From(scaled, "a"));
            edges.Add(new(count.Id, scaled.Id, "b", "value"));
            edges.Add(new(otherCount.Id, safe.Id, "a", "value"));
            edges.Add(new(scaled.Id, divided.Id, "a"));
            edges.Add(new(safe.Id, divided.Id, "b", "value"));
            edges.Add(new(divided.Id, result.Id, "a"));
        }
        edges.Add(new(result.Id, node.Id, "index", "value"));
    }

    internal static GraphSnapshot LowerPointSets(GraphSnapshot graph, PointSetTable table, HashSet<string> names)
    {
        var choices = new PointSetChoices(graph, table, names);
        graph = CurveNodes.Expand(choices.Graph);
        if (!graph.Nodes.Any(node => node.Kind.Value is "PointSetSample" or "PointSetRead" or "PointSetReadAttribute" or "PointSetInfo")) return choices.WithNumbers(graph);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            switch (node.Kind.Value)
            {
                case "PointSetSample":
                {
                    var pick = ParameterText(node, "domain", "surface");
                    var wired = choices.Take(node, edges, pick is "curve" or "sweep" or "uniform");
                    var curveMode = pick switch { "curve" => 0, "sweep" => 1, "uniform" => 2, _ => -1 };
                    if (curveMode >= 0)
                    {
                        // Curve picks (#105): the Index input is the global u (Curve); Sweep runs u = effect time / duration;
                        // Uniform spreads the particles spawned in one step along the curve.
                        var duration = ParameterNumber(node, "duration", 1);
                        if (curveMode == 1 && !(double.IsFinite(duration) && duration > 0))
                            throw new InvalidDataException($"'{node.Name}' Sweep seconds must be above 0.");
                        // #116 The number of the curve in a set of several. Without it the operation is the one that always takes the first.
                        var curveNumber = ParameterNumber(node, "curve", 0);
                        var numbered = curveNumber != 0 || edges.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "curve");
                        (string, double)[] values = [("set", wired is null ? PointSetIndex(node, table, names) : 0), ("value", Math.Max(0, ParameterNumber(node, "index", -1))),
                            ("mode", curveMode), ("duration", duration), .. numbered ? [("curve", curveNumber)] : Array.Empty<(string, double)>()];
                        nodes[nodes.IndexOf(node)] = RuntimeNode(numbered ? "CpuParticlePointSetRuntimeCurveNumberLocation" : "CpuParticlePointSetRuntimeCurveLocation", node.Id, node, values);
                        for (var index = 0; index < edges.Count; index++)
                        {
                            if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = "value" };
                            else if (edges[index].TargetNodeId == node.Id && edges[index].TargetPortId == "index")
                                edges[index] = edges[index] with { TargetPortId = "value" };
                        }
                        if (wired is not null) edges.Add(wired with { TargetPortId = "set" });
                        break;
                    }
                    if (ParameterNumber(node, "curve", 0) != 0 || edges.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "curve"))
                        throw new InvalidDataException($"'{node.Name}': Curve chooses one curve of the Point Set, so it needs a Pick that starts with Curve.");
                    var domain = pick switch
                    {
                        "surface" => 1, "vertex" => 0,
                        var other => throw new InvalidDataException($"'{node.Name}' has an unknown pick '{other}'.")
                    };
                    var stream = ParameterNumber(node, "stream", 0);
                    if (stream is < 0 or > 1000 || Math.Truncate(stream) != stream)
                        throw new InvalidDataException($"'{node.Name}' Random stream must be a whole number from 0 to 1000.");
                    var set = wired is null ? PointSetIndex(node, table, names) : 0;
                    var indexParameter = ParameterNumber(node, "index", -1);
                    LowerIndexMode(node, set, wired, domain, indexParameter, table, names, nodes, edges);
                    // Same ID: the Index input edge stays; the Location output becomes the runtime value.
                    nodes[nodes.IndexOf(node)] = RuntimeNode("CpuParticlePointSetRuntimeSample", node.Id, node,
                        ("set", set), ("domain", domain), ("index", indexParameter), ("stream", stream));
                    for (var index = 0; index < edges.Count; index++)
                        if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = "value" };
                    if (wired is not null) edges.Add(wired with { TargetPortId = "set" });
                    break;
                }
                case "PointSetInfo":
                {
                    nodes.Remove(node);
                    var wired = choices.Take(node, edges, curve: false);
                    var set = wired is null ? PointSetIndex(node, table, names) : 0;
                    foreach (var (port, domain) in new[] { ("pointCount", 0), ("primitiveCount", 1) })
                    {
                        var outgoing = edges.Where(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == port).ToArray();
                        if (outgoing.Length == 0) continue;
                        var id = PointSetId(node.Id, port);
                        nodes.Add(RuntimeNode("CpuParticlePointSetRuntimeCount", id, node, ("set", set), ("domain", domain)));
                        if (wired is not null) edges.Add(wired with { TargetNodeId = id, TargetPortId = "set" });
                        foreach (var edge in outgoing) edges[edges.IndexOf(edge)] = edge with { SourceNodeId = id, SourcePortId = "value" };
                    }
                    break;
                }
                case "PointSetReadAttribute":
                {
                    // #107: a user column by name; the scope numbers the columns, the reader picks its type's lanes.
                    nodes.Remove(node);
                    var location = edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "location")
                        ?? throw new InvalidDataException($"'{node.Name}' needs a Location: connect a Point Set Sample or a Particle Stage Input Location.");
                    edges.Remove(location);
                    var attribute = AttributeOf(node, table);
                    var kind = PointAttributeReadSchema.Width(node.Parameters) switch
                    {
                        1 => "CpuParticlePointSetRuntimeRead1", 2 => "CpuParticlePointSetRuntimeRead2",
                        3 => "CpuParticlePointSetRuntimeRead3", _ => "CpuParticlePointSetRuntimeRead4"
                    };
                    var id = PointSetId(node.Id, "value");
                    nodes.Add(RuntimeNode(kind, id, node, ("attribute", attribute)));
                    edges.Add(location with { TargetNodeId = id, TargetPortId = "location" });
                    for (var index = 0; index < edges.Count; index++)
                        if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourceNodeId = id, SourcePortId = "value" };
                    break;
                }
                case "PointSetRead":
                {
                    nodes.Remove(node);
                    var location = edges.SingleOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "location")
                        ?? throw new InvalidDataException($"'{node.Name}' needs a Location: connect a Point Set Sample or a Particle Stage Input Location.");
                    edges.Remove(location);
                    for (var column = 0; column < AttributeColumns.Length; column++)
                    {
                        var port = AttributeColumns[column];
                        var outgoing = edges.Where(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == port).ToArray();
                        if (outgoing.Length == 0) continue;
                        var kind = port switch
                        {
                            "UV0" or "UV1" => "CpuParticlePointSetRuntimeRead2",
                            "Position" or "Normal" or "Binormal" or "Scale" => "CpuParticlePointSetRuntimeRead3",
                            "Tangent" or "BoneIndices" or "BoneWeights" => "CpuParticlePointSetRuntimeRead4",
                            _ => "CpuParticlePointSetRuntimeReadColor"
                        };
                        var id = PointSetId(node.Id, port);
                        nodes.Add(RuntimeNode(kind, id, node, ("attribute", column)));
                        edges.Add(location with { TargetNodeId = id, TargetPortId = "location" });
                        foreach (var edge in outgoing) edges[edges.IndexOf(edge)] = edge with { SourceNodeId = id, SourcePortId = "value" };
                    }
                    break;
                }
            }
        }
        return choices.WithNumbers(graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() });
    }

    private static bool IsLocationNode(GraphNodeSnapshot node) =>
        CpuParticleSchema.Name(node.Kind) is "CpuParticleLocationRuntimeRead" or "CpuParticleLocationRuntimeWrite";

    private static GraphSnapshot AssignLocationSlots(GraphSnapshot graph, int first) => graph with
    {
        Nodes = graph.Nodes.Select(node => IsLocationNode(node)
            ? node with { Parameters = [new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(first))] }
            : node).ToArray()
    };

    // Scope table: "LFPS", count, flags (1: GPU particles read it), then every Point Set in
    // Attribute Graph order: u8 source (0 Procedural Model: u32 length + LFGP; 1 particles: the
    // CPU system's 16-byte id), then its World Field tags; an empty blob when nothing in the scope
    // reads or publishes one. After the tags: the Point Set Weight (see below), then the Point Attributes rule.
    // Flags bit 2: the root Owner Matrix rows follow (4 x 16-byte value ids); tagged sets publish through it, and a
    // Constraint's Field is read through it. Bit 4: the name of each set follows after the last one (u32 length, UTF-8). Core names the
    // sets whose mesh or texture a game does not have (#581), so only a table that can need one has them.
    private static readonly Guid PointSetOwnerKey = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5d01");

    // #534: the nodes of the host graphs are lowered before, so the table brings what they read.
    /// <summary>The runtime attribute number that a Read Point Attribute names.</summary>
    internal static int AttributeOf(GraphNodeSnapshot reader, PointSetTable table)
    {
        var name = PointAttributeReadSchema.Name(reader.Parameters);
        var attribute = table.ColumnAttribute(name, reader.Name);
        var width = PointAttributeReadSchema.Width(reader.Parameters);
        if (table.FindColumn(name) is { } column && column.Width != width)
            throw new InvalidDataException($"'{reader.Name}' reads '{name}' as {PointAttributeColumns.Types[width - 1]}, but it is declared {column.Type}.");
        return attribute;
    }

    private static HashSet<string> ReadColumns(GraphSnapshot scope, PointSetTable table)
    {
        var reads = Services.PointSets.PointSetLibraryColumns.Reads(scope);
        reads.UnionWith(table.HostReads);
        return reads;
    }

    private static void WritePointSetTable(BinaryWriter writer, PointSetTable table, bool publishes, bool used, bool gpu, GraphNodeSnapshot[] systems,
        Guid[] ownerRows, GraphSnapshot scope, WorldFieldTable world)
    {
        if (!used || table.Sets.Count == 0)
        {
            writer.Write(0);
            return;
        }
        HashSet<string>? reads = null;
        using var stream = new MemoryStream();
        using (var table_ = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            table_.Write("LFPS"u8);
            table_.Write(table.Sets.Count);
            var named = table.Sets.Any(set => set.EngineMesh is not null || set.AttributeRule is not null);
            table_.Write((byte)((gpu ? 1 : 0) | (ownerRows.Length == 4 ? 2 : 0) | (named ? 4 : 0)));
            if (ownerRows.Length == 4) foreach (var row in ownerRows) GuidId(table_, row);
            foreach (var set in table.Sets)
            {
                // #215: the set's source is written apart first; a library set's source goes into the package's library
                // block (kind 17 + its 16-byte key here), so a library read by several sets or effects is stored once.
                using var sourceStream = new MemoryStream();
                using (var source_ = new BinaryWriter(sourceStream, Encoding.UTF8, true))
                {
                    if (set.Baked is { } baked)
                    {
                        // 8 Baked Points (#110, #116). A library is stored once for all its readers, whose columns have other numbers.
                        reads ??= ReadColumns(scope, table);
                        if (set.Library is not null) baked.WriteLibrary(source_);
                        else baked.Write(source_, set.Name, table.Columns, reads);
                    }
                    else if (set.Curve is { } curve)
                    {
                        // 5 Procedural Spline: ProceduralCurve.Write.
                        source_.Write((byte)5);
                        if (set.Library is not null || curve.Parts is null) curve.Write(source_);
                        else curve.Write(source_, set.Name, table.Columns, reads ??= ReadColumns(scope, table));
                    }
                    else if (set.CurveSlot is { } curveSlot)
                    {
                        // 6 Engine Spline: u32 slot length, UTF-8 slot, u32 spline index, u32 most splines of the slot.
                        source_.Write((byte)6);
                        var slot = Encoding.UTF8.GetBytes(curveSlot);
                        source_.Write(slot.Length);
                        source_.Write(slot);
                        source_.Write((uint)set.SlotIndex);
                        source_.Write((uint)set.SlotCount);
                    }
                    else if (set.Shared is { } shared)
                    {
                        // 12 Shared Points (#201): u8 names, each u32 length + UTF-8; u16 attributes, each u32 length +
                        // UTF-8 + u16: the user column, and u8: the conversion (#367) (Core LbCpuParticlePointSets.cpp).
                        source_.Write((byte)12);
                        source_.Write((byte)shared.Names.Count);
                        foreach (var item in shared.Names) WriteText(source_, item);
                        source_.Write((ushort)shared.Columns.Count);
                        foreach (var (attribute, column, conversion) in shared.Columns)
                        {
                            WriteText(source_, attribute);
                            source_.Write((ushort)column);
                            source_.Write((byte)conversion);
                        }
                    }
                    else if (set.Bones is { } bones)
                    {
                        // 16 Bones and sockets (#165): u32 length + UTF-8 slot, the same for the list; u16 the columns of Alive, Group, Rotation
                        // and Velocity (65535: nothing reads it); u8 1 for the absolute rotation.
                        int?[] filled = [bones.AliveColumn, bones.GroupColumn, bones.RotationColumn, bones.VelocityColumn];
                        source_.Write((byte)16);
                        WriteText(source_, set.PointSlot!);
                        WriteText(source_, bones.List);
                        foreach (var column in filled) source_.Write((ushort)(column ?? ushort.MaxValue));
                        source_.Write((byte)(bones.Absolute ? 1 : 0));
                    }
                    else if (set.PointSlot is { } pointSlot)
                    {
                        // 7 External Points: u32 slot length, UTF-8 slot.
                        source_.Write((byte)7);
                        var slot = Encoding.UTF8.GetBytes(pointSlot);
                        source_.Write(slot.Length);
                        source_.Write(slot);
                    }
                    else if (set.EngineMesh is { } mesh)
                    {
                        source_.Write((byte)(set.Skinned ? 4 : 3));
                        var identity = Encoding.UTF8.GetBytes(mesh);
                        source_.Write(identity.Length);
                        source_.Write(identity);
                    }
                    else if (set.TopologyRoute is { Gpu: true } gpuRoute)
                    {
                        // 10 GPU Topology Points (#140): u32 points, u32 segments, u8 flags (1: CPU readers, read back).
                        var system = Services.Gpu.GpuPointSetSources.ParticleSourceById(scope, gpuRoute.System, set.Name);
                        Services.Gpu.GpuPointSetSources.RequireNoCpuRules(set);
                        var slots = Services.Gpu.GpuPointSetSources.TopologyPointCapacity(gpuRoute, (int)Services.Gpu.GpuParticleEditorService.ReadState(system).Program.Capacity);
                        var kept = Math.Min(slots, Services.Gpu.GpuPointSetSources.MaximumPoints);
                        source_.Write((byte)10);
                        source_.Write((uint)kept);
                        source_.Write((uint)kept);
                        source_.Write((byte)(set.CpuRead ? 1 : 0));
                    }
                    else if (set.TopologyRoute is { } route)
                    {
                        // 2 Topology Points: u8 what it joins (0 a system, 1 a Field, 2 a Point Set; + 0x80 when its lines end
                        // at the links Constraints broke, #193, and u32 which follows; + 0x40 when a Line Velocity Field reads them, #350), the id
                        // or index, then the rule.
                        source_.Write((byte)2);
                        var flags = (route.Tear != 0 ? 0x80 : 0) | (set.Velocities ? 0x40 : 0);
                        if (route.System != Guid.Empty)
                        {
                            if (!systems.Any(system => system.Id == route.System))
                                throw new InvalidDataException($"Point Set '{set.Name}': topology '{set.Topology}' reads a particle system of another scope. Put Topology Points next to that system.");
                            source_.Write((byte)flags);
                            if (route.Tear != 0) source_.Write(route.Tear);
                            GuidId(source_, route.System);
                        }
                        else
                        {
                            source_.Write((byte)(route.Field >= 0 ? 1 | flags & 0x40 : 2 | flags));
                            if (route.Field < 0 && route.Tear != 0) source_.Write(route.Tear);
                            source_.Write(route.Field >= 0 ? route.Field : route.PointSet);
                        }
                        WriteTopologyRule(source_, route);
                    }
                    else if (set.BrokenOf >= 0)
                    {
                        // 14 Broken links of a constrained Point Set (#193): u32 its index, u16 the columns of PointA and PointB.
                        source_.Write((byte)14);
                        source_.Write((uint)set.BrokenOf);
                        source_.Write((ushort)set.EndColumns.A);
                        source_.Write((ushort)set.EndColumns.B);
                    }
                    else if (set.Spray is not null)
                    {
                        // 9 again (#399): the water's surface publishes them; nothing on the CPU reads them.
                        Services.Gpu.GpuPointSetSources.RequireNoCpuRules(set);
                        var water = Services.Gpu.GpuPointSetSources.SpraySource(scope, set);
                        source_.Write((byte)9);
                        source_.Write((uint)Services.Gpu.GpuPointSetSources.SprayPoints(Services.Gpu.GpuParticleEditorService.ReadState(water).Fluid3D!));
                        source_.Write((byte)4); // its name, for the message of an engine that makes no spray
                        var waterName = System.Text.Encoding.UTF8.GetBytes(water.Name.Length > 200 ? water.Name[..200] : water.Name);
                        source_.Write((uint)waterName.Length);
                        source_.Write(waterName);
                    }
                    else if (set.ParticleSystem is { } name)
                    {
                        // 1 CPU Particle Points (the system's id), 9 GPU Particle Points (#140: u32 points, u8 flags; #175 also
                        // GPU Event Points: the program publishes them from its Events buffer; flag 2, #193: broken links, then u16 the
                        // columns of PointA and PointB), 11 #152 Event Points (u8 event
                        // kinds, the system's id; for broken links, #193, also u16 the columns of PointA and PointB).
                        var source = Services.Gpu.GpuPointSetSources.ParticleSource(scope, name, set.Name);
                        if (Services.Gpu.GpuPointSetSources.IsGpuSystem(source))
                        {
                            Services.Gpu.GpuPointSetSources.RequireNoCpuRules(set);
                            source_.Write((byte)9);
                            source_.Write((uint)Services.Gpu.GpuPointSetSources.ParticlePoints(source, set.Events));
                            var links = set.Events == PointSetTable.BrokenEvents;
                            source_.Write((byte)((set.CpuRead ? 1 : 0) | (links ? 2 : 0)));
                            if (links)
                            {
                                source_.Write((ushort)set.EndColumns.A);
                                source_.Write((ushort)set.EndColumns.B);
                            }
                            else StoredValues(source_, set);
                        }
                        else
                        {
                            if (!systems.Any(system => system.Id == source.Id))
                                throw new InvalidDataException($"Point Set '{set.Name}' reads the particles of '{name}', which is not a particle system of this effect.");
                            if (set.Events != 0)
                            {
                                source_.Write((byte)11);
                                source_.Write(set.Events);
                                source_.Write(set.Events == PointSetTable.BrokenEvents ? LiberaFx.Converter.Gpu.GpuEventNames.Any : LiberaFx.Converter.Gpu.GpuEventNames.Mask(EventNames.Of(source), set.EventName, set.Name, source.Name));
                            }
                            else source_.Write((byte)1);
                            GuidId(source_, source.Id);
                            if (set.Events == PointSetTable.BrokenEvents)
                            {
                                source_.Write((ushort)set.EndColumns.A);
                                source_.Write((ushort)set.EndColumns.B);
                            }
                            else StoredValues(source_, set);
                        }
                    }
                    else
                    {
                        // 0 a Procedural Model; 15 (#192) one that reads other sets: u16 how many, its name, then the u32 index and the name of each slot's set.
                        source_.Write((byte)(set.ModelReads.Count > 0 ? 15 : 0));
                        if (set.ModelReads.Count > 0)
                        {
                            source_.Write(checked((ushort)set.ModelReads.Count));
                            void Name(string text)
                            {
                                var bytes = Encoding.UTF8.GetBytes(text);
                                source_.Write(bytes.Length);
                                source_.Write(bytes);
                            }
                            Name(set.Name);
                            foreach (var read in set.ModelReads)
                            {
                                source_.Write((uint)read);
                                Name(table.Sets[read].Name);
                            }
                        }
                        source_.Write(set.ProceduralModel.Length);
                        source_.Write(set.ProceduralModel);
                    }
                }
                if (set.Library is { } library)
                {
                    var payload = sourceStream.ToArray();
                    if (set.ModelReads.Count > 0)
                        throw new InvalidDataException($"Point Set '{set.Name}': its Procedural Model reads the Point Set '{table.Sets[set.ModelReads[0]].Name}'. A Point Set library holds sets that need no other one.");
                    if (payload[0] is not (0 or 3 or 5 or 8))
                        throw new InvalidDataException($"Point Set '{set.Name}': a Point Set library holds Procedural Models, Procedural Splines and Engine Meshes.");
                    var key = SpawnableGroupPackageBinary.LibraryKey(SpawnableGroupPackageBinary.LibraryPointSet, payload);
                    var pointKind = PointSetLibraryPayload.PointKindOf(payload);
                    var columns = Services.PointSets.PointSetLibraryColumns.Of(payload);
                    reads ??= ReadColumns(scope, table);
                    table.LibraryPayloads.Add(new PointSetLibraryPayload(library.Id, library.Name, library.Revision, library.Soft, key, payload)
                    {
                        Output = library.Output, PointKind = pointKind, Columns = columns,
                        Reads = Services.PointSets.PointSetLibraryColumns.Required(columns, reads)
                    });
                    table_.Write((byte)17);
                    table_.Write(key);
                    BakedPoints.WritePlaces(table_, set.Baked?.Columns ?? set.Curve?.Parts?.Attributes ?? [], table.Columns, reads, set.Name);
                }
                else table_.Write(sourceStream.GetBuffer(), 0, (int)sourceStream.Length);
                WorldFieldTable.WriteTags(table_, publishes ? set.Tags : []);
                // u8 bits (Core readWeighting). 2, #479: f32 Merge Distance. 1, Point Set Weight: attribute, lane, f32 low, f32 high.
                table_.Write((byte)((set.Weighting is null ? 0 : 1) | (set.MergeDistance > 0 ? 2 : 0)));
                if (set.MergeDistance > 0) table_.Write(set.MergeDistance);
                if (set.Weighting is { } weighting)
                {
                    table_.Write((byte)weighting.Attribute);
                    table_.Write((byte)weighting.Lane);
                    table_.Write(weighting.Low);
                    table_.Write(weighting.High);
                    if (weighting.HasNames)
                    {
                        // Bone (6) or section (7, #101) names.
                        table_.Write(weighting.Names.Count);
                        foreach (var bone in weighting.Names)
                        {
                            var bytes = Encoding.UTF8.GetBytes(bone);
                            table_.Write(bytes.Length);
                            table_.Write(bytes);
                        }
                    }
                }
                // #106 Point Attributes: u32 length and the LFPA rule (0: none).
                table_.Write(set.AttributeRule?.Length ?? 0);
                if (set.AttributeRule is { } rule) table_.Write(rule);
                // #183 Sort Points: u8 1 and the order (Core readSort), or u8 0.
                table_.Write((byte)(set.Sort is null ? 0 : 1));
                if (set.Sort is { } sort)
                {
                    table_.Write((byte)sort.Key);
                    table_.Write((byte)sort.Axis);
                    table_.Write((byte)(sort.Descending ? 1 : 0));
                    table_.Write((byte)sort.Strips);
                    foreach (var value in sort.Center) table_.Write((float)value);
                    table_.Write((uint)sort.Attribute);
                    table_.Write((byte)sort.Lane);
                    table_.Write((uint)sort.Parts);
                    table_.Write((uint)sort.StripAttribute);
                    table_.Write((byte)sort.StripLane);
                    table_.Write(sort.StripStep);
                }
                // #193 Constrain Points' settings, or a Constraint Solver's shapes on its first Stretch links.
                PointSetConstraintCompilation.Write(table_, set.Name, set.Constraint, world);
            }
            if (named) foreach (var set in table.Sets) WriteText(table_, set.Name);
        }
        RequirePointSetSize(stream.Length);
        writer.Write((int)stream.Length);
        writer.Write(stream.ToArray());
    }

    /// <summary>#513 a table of one set and of those that it reads, for libera_point_set_table_read.</summary>
    internal static byte[] PointSetAlone(PointSetTable table, int index, GraphSnapshot scope, out int own)
    {
        var kept = new SortedSet<int>();
        void Keep(int at) { if (kept.Add(at)) foreach (var read in table.Sets[at].ModelReads) Keep(read); }
        Keep(index);
        var places = kept.ToList();
        own = places.IndexOf(index);
        // Where the points are is all that counts, so no tags, no order and no library.
        var sets = places.Select(at => table.Sets[at] with { ModelReads = [.. table.Sets[at].ModelReads.Select(read => places.IndexOf(read))], Tags = [], Library = null, Sort = null, MergeDistance = 0 }).ToArray();
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
            WritePointSetTable(writer, table with { Sets = sets }, publishes: false, used: true, gpu: false, [], [], scope, WorldFieldTable.Empty);
        return stream.ToArray()[sizeof(int)..]; // after its length
    }

    // What Core reads as one block of a package (LbCpuParticlePackage.cpp, blob).
    internal const int MaximumPointSetBytes = 64 * 1024 * 1024;

    // #458: said here, with what to change; Core only knows that such a package is not valid.
    internal static void RequirePointSetSize(long bytes)
    {
        if (bytes > MaximumPointSetBytes)
            throw new InvalidDataException($"The Point Sets of one graph take {Math.Ceiling(bytes / 1048576d):0} MiB in its package. The most is {MaximumPointSetBytes / 1048576} MiB: " +
                "use fewer points (a larger Spacing of a Text, a smaller file), or fewer named attributes.");
    }

    private static void WriteText(BinaryWriter writer, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        writer.Write(bytes.Length);
        writer.Write(bytes);
    }

    // LiberaRibbonTopologyDesc field by field (Core readTopology), then the custom rule program.
    private static void WriteTopologyRule(BinaryWriter writer, TopologyLayer.ParticleRoute route)
    {
        var rule = route.Rule switch
        {
            "chain" => 0u, "trail" => 1u, "radial" => 2u, "spatial" => 3u, "shortestPath" => 4u, "propagation" => 5u,
            "sequential" => 6u, "custom" => 7u, "pointOrder" => 8u, "surfaceEdges" => 9u, _ => throw new InvalidDataException($"Unknown topology rule '{route.Rule}'.")
        };
        writer.Write(rule);
        writer.Write((uint)route.TrailPoints);
        writer.Write(route.MaxAge);
        writer.Write((float)route.MaxSegment);
        writer.Write((uint)route.MaxParticles);
        writer.Write((float)route.TailWidth);
        writer.Write((float)route.TailAlpha);
        writer.Write((float)route.MinDistance);
        writer.Write((uint)route.Subdivisions | (uint)route.Curve << 16); // #409: u16 pieces, u16 curve
        writer.Write((float)route.CenterX);
        writer.Write((float)route.CenterY);
        writer.Write((float)route.CenterZ);
        writer.Write((float)route.Radius);
        writer.Write((uint)route.MaxNeighbors);
        writer.Write((float)route.MaxDistance);
        writer.Write((uint)route.Metric);
        writer.Write((uint)route.Falloff);
        writer.Write((uint)route.Aggregate);
        writer.Write((uint)route.Passes);
        writer.Write((float)route.BlendWeight);
        writer.Write(route.IncludeSelf ? 1u : 0u);
        writer.Write((float)route.FilterLength);
        writer.Write(route.Closed ? 1u : 0u);
        if (rule is 3 or 4 or 5) writer.Write((uint)route.JoinGroup | (uint)route.JoinSlot << 2); // #524
        var program = string.IsNullOrEmpty(route.Program) ? [] : Convert.FromBase64String(route.Program);
        writer.Write(program.Length);
        writer.Write(program);
        if (route.Surface is { } surface) writer.Write(surface); // #479: the set whose edges join the points
    }
}

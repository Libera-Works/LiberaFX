using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

[JsonConverter(typeof(JsonStringEnumConverter<ParticleTopologyMode>))]
public enum ParticleTopologyMode { Trail, Chain, SequentialDiagnostic, Spatial, ShortestPath, NeighborPropagation }

public sealed record CpuTopologySpatialSettings(double Radius, int MaxNeighbors, int Budget)
{
    public static readonly CpuTopologySpatialSettings Default = new(100.0, 4, 1024);

    public static void Validate(CpuTopologySpatialSettings s)
    {
        if (!double.IsFinite(s.Radius) || s.Radius <= 0 || s.Radius > 1e15 ||
            s.MaxNeighbors is < 1 or > 64 || s.Budget is < 1 or > 65536)
            throw new InvalidDataException("Spatial topology requires finite Radius (0..1e15), MaxNeighbors (1..64), and Budget (1..65536).");
    }
}

public sealed record CpuTopologyShortestPathSettings(double Radius, int MaxNeighbors, int Budget, double MaxDistance, int Metric, int Falloff)
{
    public static readonly CpuTopologyShortestPathSettings Default = new(100.0, 4, 1024, 500.0, 0, 0);

    public static void Validate(CpuTopologyShortestPathSettings s)
    {
        if (!double.IsFinite(s.Radius) || s.Radius <= 0 || s.Radius > 1e15 ||
            s.MaxNeighbors is < 1 or > 64 || s.Budget is < 1 or > 65536 ||
            !double.IsFinite(s.MaxDistance) || s.MaxDistance < 0 || s.MaxDistance > 1e15 ||
            s.Metric is < 0 or > 1 || s.Falloff is < 0 or > 2)
            throw new InvalidDataException("ShortestPath topology requires finite Radius (0..1e15), MaxNeighbors (1..64), Budget (1..65536), MaxDistance (0..1e15), Metric (0..1), and Falloff (0..2).");
    }
}

public sealed record CpuTopologyNeighborPropagationSettings(
    double Radius, int MaxNeighbors, int Budget, int Aggregate, bool IncludeSelf, int Passes, double BlendWeight)
{
    public static readonly CpuTopologyNeighborPropagationSettings Default = new(100.0, 4, 1024, 1, true, 1, 0.5);

    public static void Validate(CpuTopologyNeighborPropagationSettings s)
    {
        if (!double.IsFinite(s.Radius) || s.Radius <= 0 || s.Radius > 1e15 ||
            s.MaxNeighbors is < 1 or > 64 || s.Budget is < 1 or > 65536 ||
            s.Aggregate is < 0 or > 3 || s.Passes is < 1 or > 4 ||
            !double.IsFinite(s.BlendWeight) || s.BlendWeight < 0 || s.BlendWeight > 1)
            throw new InvalidDataException("NeighborPropagation topology requires finite Radius (0..1e15), MaxNeighbors (1..64), Budget (1..65536), Aggregate (0..3), Passes (1..4), and BlendWeight (0..1).");
    }
}

[JsonConverter(typeof(JsonStringEnumConverter<ParticleRibbonMode>))]
public enum ParticleRibbonMode { Single, Cross }

[JsonConverter(typeof(JsonStringEnumConverter<ParticleRibbonUvMode>))]
public enum ParticleRibbonUvMode { Stretch = 0, Tile = 1, ThreeSliceLength = 2, ThreeSliceRatio = 3 }

public sealed record ParticleRibbonUvSettings(
    ParticleRibbonUvMode Mode = ParticleRibbonUvMode.Stretch,
    double TileLength = 1.0,
    double HeadLength = 0.25,
    double HeadUvEnd = 0.25,
    double TailLength = 0.25,
    double TailUvStart = 0.75)
{
    public static ParticleRibbonUvSettings Default => new();

    internal static void Validate(ParticleRibbonUvSettings uv)
    {
        if (uv is null ||
            uv.Mode is < ParticleRibbonUvMode.Stretch or > ParticleRibbonUvMode.ThreeSliceRatio ||
            !double.IsFinite(uv.TileLength) || uv.TileLength <= 0 || uv.TileLength > 100000 ||
            !double.IsFinite(uv.HeadLength) || uv.HeadLength < 0 || uv.HeadLength > 100000 ||
            !double.IsFinite(uv.TailLength) || uv.TailLength < 0 || uv.TailLength > 100000 ||
            !double.IsFinite(uv.HeadUvEnd) || uv.HeadUvEnd < 0 || uv.HeadUvEnd > 1 ||
            !double.IsFinite(uv.TailUvStart) || uv.TailUvStart < 0 || uv.TailUvStart > 1 ||
            uv.HeadUvEnd > uv.TailUvStart)
            throw new InvalidDataException("Invalid ribbon UV settings.");
    }
}

public sealed record ParticleRibbonCurveSettings(bool Enabled = false, int Subdivisions = 4)
{
    public static ParticleRibbonCurveSettings Default => new();

    internal static void Validate(ParticleRibbonCurveSettings curve)
    {
        if (curve is null || curve.Subdivisions is < 1 or > 16)
            throw new InvalidDataException("Ribbon curve interpolation subdivisions must be between 1 and 16.");
    }
}

[JsonConverter(typeof(JsonStringEnumConverter<ParticleTopologyBackend>))]
public enum ParticleTopologyBackend { CPU, GPU }

public sealed record ParticleTopologySettings(int Version, ParticleTopologyMode Topology, ParticleRibbonMode Ribbon, double Width)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public Guid TopologyId { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? TopologyName { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public FCurveSnapshot? WidthCurve { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public CpuRibbonWidthWave? WidthWave { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public CpuRibbonTrailSettings? TrailSettings { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public CpuTopologySpatialSettings? SpatialSettings { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public CpuTopologyShortestPathSettings? ShortestPathSettings { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public CpuTopologyNeighborPropagationSettings? NeighborPropagationSettings { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ParticleTopologySettings? SuspendedRibbon { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? RibbonRendererId { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? SpriteRendererId { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ParticleRibbonUvSettings? UvSettings { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ParticleRibbonCurveSettings? CurveSettings { get; init; }
}
public sealed record ParticleTopologyDraftDiagnostic(Guid NodeId, IReadOnlyList<Guid> ContainerPath,
    ParticleTopologyBackend Backend, ParticleTopologySettings Settings);

public static class ParticleTopology
{
    public const string ParameterId = "liberafxParticleTopologyDraft";
    public const string ParameterType = "particleTopology";
    public const string RendererTopologyParameterId = "topologyId";
    public const int CurrentVersion = 1;

    public static Guid? ReadRendererTopologyId(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var raw = parameters?.FirstOrDefault(p => p.Id == RendererTopologyParameterId)?.Value;
        if (raw is { ValueKind: JsonValueKind.String } element &&
            Guid.TryParseExact(element.GetString(), "D", out var id) && id != Guid.Empty)
            return id;
        return null;
    }
    public const int DiagnosticVersion = 2;
    public const int CrossDiagnosticVersion = 3;
    public const int WidthProfileVersion = 4;
    public const int WidthWaveVersion = 5;
    public const int TrailVersion = 6;
    public const int SpatialVersion = 7;
    public const int ShortestPathVersion = 8;
    public const int NeighborPropagationVersion = 9;
    public const double MaxWidth = 10000;
    public const string UnsupportedMessage = "A Trail/Chain topology draft cannot be compiled or exported. Attach a supported renderer or explicitly delete the draft.";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static bool IsContainer(GraphNodeKind kind) =>
        CpuParticleSchema.IsContainer(kind) || Services.Gpu.GpuParticleEditorService.IsGpu(kind);

    public static bool ContainsIdentifiedTopology(GraphSnapshot graph) => graph.Nodes.Any(node =>
        CpuParticleSchema.IsContainer(node.Kind) && Read(node.Parameters) is { TopologyId: var id } && id != Guid.Empty ||
        node.ChildGraph is { } child && ContainsIdentifiedTopology(child));

    public static bool ContainsIdentifiedGpuDraft(GraphSnapshot graph) => graph.Nodes.Any(node =>
        Services.Gpu.GpuParticleEditorService.IsGpu(node.Kind) &&
            Read(node.Parameters) is { TopologyId: var id } && id != Guid.Empty ||
        node.ChildGraph is { } child && ContainsIdentifiedGpuDraft(child));

    public static bool ContainsSuspendedRibbon(GraphSnapshot graph) => graph.Nodes.Any(node =>
        CpuParticleSchema.IsContainer(node.Kind) && Read(node.Parameters)?.SuspendedRibbon is not null ||
        node.ChildGraph is { } child && ContainsSuspendedRibbon(child));

    public static ParticleTopologySettings? Parse(JsonElement value)
    {
        if (value.ValueKind == JsonValueKind.Null) return null;
        if (value.ValueKind != JsonValueKind.Object || value.GetRawText().Length > 16384)
            throw new InvalidDataException("Particle topology must be null or a supported versioned settings object.");
        var properties = value.EnumerateObject().ToArray();
        var optionalCount = (value.TryGetProperty("topologyId", out _) ? 1 : 0) +
            (value.TryGetProperty("topologyName", out _) ? 1 : 0) +
            (value.TryGetProperty("suspendedRibbon", out _) ? 1 : 0) +
            (value.TryGetProperty("ribbonRendererId", out _) ? 1 : 0) +
            (value.TryGetProperty("spriteRendererId", out _) ? 1 : 0) +
            (value.TryGetProperty("spatialSettings", out _) ? 1 : 0) +
            (value.TryGetProperty("shortestPathSettings", out _) ? 1 : 0) +
            (value.TryGetProperty("neighborPropagationSettings", out _) ? 1 : 0) +
            (value.TryGetProperty("uvSettings", out _) ? 1 : 0) +
            (value.TryGetProperty("curveSettings", out _) ? 1 : 0);
        if (properties.Select(p => p.Name).Distinct(StringComparer.Ordinal).Count() != properties.Length ||
            properties.Any(p => p.Name is not ("version" or "topology" or "ribbon" or "width" or "widthCurve" or "widthWave" or "trailSettings" or "spatialSettings" or "shortestPathSettings" or "neighborPropagationSettings" or "topologyId" or "topologyName" or "suspendedRibbon" or "ribbonRendererId" or "spriteRendererId" or "uvSettings" or "curveSettings")) ||
            !value.TryGetProperty("version", out var version) || version.ValueKind != JsonValueKind.Number ||
            !version.TryGetInt32(out var v) || v is not (CurrentVersion or DiagnosticVersion or CrossDiagnosticVersion or WidthProfileVersion or WidthWaveVersion or TrailVersion or SpatialVersion or ShortestPathVersion or NeighborPropagationVersion) ||
            (v == TrailVersion ? properties.Length - optionalCount is < 5 or > 7 :
                properties.Length - optionalCount != (v == WidthWaveVersion ? 6 : v == WidthProfileVersion ? 5 : 4)) ||
            !value.TryGetProperty("topology", out var topology) || topology.ValueKind != JsonValueKind.String ||
            topology.GetString() is not ("Trail" or "Chain" or "SequentialDiagnostic" or "Spatial" or "ShortestPath" or "NeighborPropagation") ||
            !value.TryGetProperty("ribbon", out var ribbon) || ribbon.ValueKind != JsonValueKind.String ||
            ribbon.GetString() is not ("Single" or "Cross") ||
            !value.TryGetProperty("width", out var width) || width.ValueKind != JsonValueKind.Number ||
            !width.TryGetDouble(out var w))
            throw new InvalidDataException("Particle topology requires supported versioned fields and a finite width.");
        var topologyId = Guid.Empty;
        if (value.TryGetProperty("topologyId", out var topologyIdValue) &&
            (topologyIdValue.ValueKind != JsonValueKind.String || !topologyIdValue.TryGetGuid(out topologyId) || topologyId == Guid.Empty))
            throw new InvalidDataException("Particle topology identity must be a nonempty UUID.");
        string? topologyName = null;
        if (value.TryGetProperty("topologyName", out var topologyNameValue))
        {
            if (topologyNameValue.ValueKind != JsonValueKind.String)
                throw new InvalidDataException("Particle topology name must be a string.");
            topologyName = topologyNameValue.GetString();
        }
        Guid? ribbonRendererId = null;
        if (value.TryGetProperty("ribbonRendererId", out var ribbonRendererValue))
        {
            if (ribbonRendererValue.ValueKind != JsonValueKind.String ||
                !ribbonRendererValue.TryGetGuid(out var parsedRibbonId) || parsedRibbonId == Guid.Empty)
                throw new InvalidDataException("Particle topology ribbon renderer identity must be a nonempty UUID.");
            ribbonRendererId = parsedRibbonId;
        }
        Guid? spriteRendererId = null;
        if (value.TryGetProperty("spriteRendererId", out var spriteRendererValue))
        {
            if (spriteRendererValue.ValueKind != JsonValueKind.String ||
                !spriteRendererValue.TryGetGuid(out var parsedSpriteId) || parsedSpriteId == Guid.Empty)
                throw new InvalidDataException("Particle topology sprite renderer identity must be a nonempty UUID.");
            spriteRendererId = parsedSpriteId;
        }
        FCurveSnapshot? curve = null;
        CpuRibbonWidthWave? wave = null;
        CpuRibbonTrailSettings? trail = null;
        ParticleTopologySettings? suspended = null;
        if (value.TryGetProperty("suspendedRibbon", out var suspendedValue))
        {
            if (v != CurrentVersion || suspendedValue.ValueKind != JsonValueKind.Object ||
                suspendedValue.TryGetProperty("suspendedRibbon", out _))
                throw new InvalidDataException("A suspended CPU Ribbon must be a non-nested topology draft.");
            suspended = Parse(suspendedValue) ?? throw new InvalidDataException("A suspended CPU Ribbon is required.");
        }
        if (v is WidthProfileVersion or WidthWaveVersion || v == TrailVersion && value.TryGetProperty("widthCurve", out _))
        {
            if (!value.TryGetProperty("widthCurve", out var curveValue) || curveValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("A CPU Ribbon width profile requires a curve.");
            var curveProperties = curveValue.EnumerateObject().ToArray();
            if (curveProperties.Length != 1 || curveProperties[0].Name != "keys" ||
                curveProperties[0].Value.ValueKind != JsonValueKind.Array)
                throw new InvalidDataException("Invalid CPU Ribbon width curve fields.");
            foreach (var key in curveProperties[0].Value.EnumerateArray())
            {
                if (key.ValueKind != JsonValueKind.Object)
                    throw new InvalidDataException("Invalid CPU Ribbon width key.");
                var fields = key.EnumerateObject().ToArray();
                if (fields.Length is < 6 or > 8 ||
                    fields.Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != fields.Length ||
                    fields.Any(field => field.Name is not ("Id" or "TimeSeconds" or "Value" or "InSlope" or "OutSlope" or "Interpolation" or "InWeight" or "OutWeight")) ||
                    !key.TryGetProperty("Id", out _) || !key.TryGetProperty("TimeSeconds", out _) ||
                    !key.TryGetProperty("Value", out _) || !key.TryGetProperty("InSlope", out _) ||
                    !key.TryGetProperty("OutSlope", out _) || !key.TryGetProperty("Interpolation", out _) ||
                    key.TryGetProperty("InWeight", out var inWeight) && inWeight.ValueKind != JsonValueKind.Number ||
                    key.TryGetProperty("OutWeight", out var outWeight) && outWeight.ValueKind != JsonValueKind.Number)
                    throw new InvalidDataException("Invalid CPU Ribbon width key fields.");
            }
            try { curve = JsonSerializer.Deserialize<FCurveSnapshot>(curveValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid CPU Ribbon width curve.", ex); }
            if (curve is null) throw new InvalidDataException("A CPU Ribbon width profile requires a curve.");
        }
        if (v == WidthWaveVersion || v == TrailVersion && value.TryGetProperty("widthWave", out _))
        {
            if (!value.TryGetProperty("widthWave", out var waveValue) || waveValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("An enabled CPU Ribbon width wave is required.");
            var waveFields = waveValue.EnumerateObject().ToArray();
            if (waveFields.Length != 4 || waveFields.Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != 4 ||
                waveFields.Any(field => field.Name is not ("amplitude" or "distanceCycles" or "cyclesPerSecond" or "phaseCycles") ||
                    field.Value.ValueKind != JsonValueKind.Number))
                throw new InvalidDataException("Invalid CPU Ribbon wave fields.");
            try { wave = JsonSerializer.Deserialize<CpuRibbonWidthWave>(waveValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid CPU Ribbon wave.", ex); }
            if (wave is null) throw new InvalidDataException("An enabled CPU Ribbon width wave is required.");
        }
        if (v == TrailVersion)
        {
            if (!value.TryGetProperty("trailSettings", out var trailValue) || trailValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("An explicit CPU Ribbon Trail configuration is required.");
            var fields = trailValue.EnumerateObject().ToArray();
            if (fields.Length != 3 || fields.Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != 3 ||
                fields.Any(field => field.Name is not ("maxParticles" or "maxPoints" or "minDistance") ||
                    field.Value.ValueKind != JsonValueKind.Number))
                throw new InvalidDataException("Invalid CPU Ribbon Trail fields.");
            try { trail = JsonSerializer.Deserialize<CpuRibbonTrailSettings>(trailValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid CPU Ribbon Trail settings.", ex); }
            if (trail is null) throw new InvalidDataException("An explicit CPU Ribbon Trail configuration is required.");
        }
        CpuTopologySpatialSettings? spatial = null;
        if (value.TryGetProperty("spatialSettings", out var spatialValue))
        {
            if (spatialValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Invalid Spatial topology settings.");
            try { spatial = JsonSerializer.Deserialize<CpuTopologySpatialSettings>(spatialValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid Spatial topology settings.", ex); }
            if (spatial is null) throw new InvalidDataException("Invalid Spatial topology settings.");
        }
        CpuTopologyShortestPathSettings? shortestPath = null;
        if (value.TryGetProperty("shortestPathSettings", out var shortestPathValue))
        {
            if (shortestPathValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Invalid ShortestPath topology settings.");
            try { shortestPath = JsonSerializer.Deserialize<CpuTopologyShortestPathSettings>(shortestPathValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid ShortestPath topology settings.", ex); }
            if (shortestPath is null) throw new InvalidDataException("Invalid ShortestPath topology settings.");
        }
        CpuTopologyNeighborPropagationSettings? neighborProp = null;
        if (value.TryGetProperty("neighborPropagationSettings", out var neighborPropValue))
        {
            if (neighborPropValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Invalid NeighborPropagation topology settings.");
            try { neighborProp = JsonSerializer.Deserialize<CpuTopologyNeighborPropagationSettings>(neighborPropValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid NeighborPropagation topology settings.", ex); }
            if (neighborProp is null) throw new InvalidDataException("Invalid NeighborPropagation topology settings.");
        }
        ParticleRibbonUvSettings? uvSettings = null;
        if (value.TryGetProperty("uvSettings", out var uvValue))
        {
            if (uvValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Invalid ribbon UV settings.");
            try { uvSettings = JsonSerializer.Deserialize<ParticleRibbonUvSettings>(uvValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid ribbon UV settings.", ex); }
            if (uvSettings is null) throw new InvalidDataException("Invalid ribbon UV settings.");
        }
        ParticleRibbonCurveSettings? curveSettings = null;
        if (value.TryGetProperty("curveSettings", out var curveSettingsValue))
        {
            if (curveSettingsValue.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Invalid ribbon curve settings.");
            try { curveSettings = JsonSerializer.Deserialize<ParticleRibbonCurveSettings>(curveSettingsValue.GetRawText(), Json); }
            catch (JsonException ex) { throw new InvalidDataException("Invalid ribbon curve settings.", ex); }
            if (curveSettings is null) throw new InvalidDataException("Invalid ribbon curve settings.");
        }
        return Validate(new ParticleTopologySettings(v,
            topology.GetString() switch
            {
                "Trail" => ParticleTopologyMode.Trail,
                "Chain" => ParticleTopologyMode.Chain,
                "Spatial" => ParticleTopologyMode.Spatial,
                "ShortestPath" => ParticleTopologyMode.ShortestPath,
                "NeighborPropagation" => ParticleTopologyMode.NeighborPropagation,
                _ => ParticleTopologyMode.SequentialDiagnostic
            },
            ribbon.GetString() == "Single" ? ParticleRibbonMode.Single : ParticleRibbonMode.Cross, w)
            { TopologyId = topologyId, TopologyName = topologyName, WidthCurve = curve, WidthWave = wave,
                TrailSettings = trail, SpatialSettings = spatial, ShortestPathSettings = shortestPath,
                NeighborPropagationSettings = neighborProp, SuspendedRibbon = suspended,
                RibbonRendererId = ribbonRendererId, SpriteRendererId = spriteRendererId,
                UvSettings = uvSettings, CurveSettings = curveSettings });
    }

    public static JsonElement Encode(ParticleTopologySettings? settings)
    {
        if (settings is not null) Validate(settings);
        if (settings?.SuspendedRibbon is { } suspended)
        {
            var encoded = JsonSerializer.SerializeToNode(settings with { SuspendedRibbon = null }, Json)!.AsObject();
            encoded["suspendedRibbon"] = System.Text.Json.Nodes.JsonNode.Parse(Encode(suspended).GetRawText());
            return JsonSerializer.SerializeToElement(encoded);
        }
        if (settings is { Version: WidthProfileVersion or WidthWaveVersion or TrailVersion or SpatialVersion or ShortestPathVersion or NeighborPropagationVersion })
        {
            var encoded = JsonSerializer.SerializeToNode(new
            {
                version = settings.Version,
                topology = settings.Topology.ToString(),
                ribbon = settings.Ribbon.ToString(),
                width = settings.Width
            })!.AsObject();
            if (settings.WidthCurve is { } curve)
                encoded["widthCurve"] = JsonSerializer.SerializeToNode(new
                {
                    keys = curve.Keys.Select(key => new
                    {
                        key.Id, key.TimeSeconds, key.Value, key.InSlope, key.OutSlope,
                        Interpolation = (int)key.Interpolation, key.InWeight, key.OutWeight
                    }).ToArray()
                });
            if (settings.WidthWave is { } wave)
                encoded["widthWave"] = JsonSerializer.SerializeToNode(wave, Json);
            if (settings.TrailSettings is { } trail)
                encoded["trailSettings"] = JsonSerializer.SerializeToNode(trail, Json);
            if (settings.SpatialSettings is { } spatial)
                encoded["spatialSettings"] = JsonSerializer.SerializeToNode(spatial, Json);
            if (settings.ShortestPathSettings is { } shortestPath)
                encoded["shortestPathSettings"] = JsonSerializer.SerializeToNode(shortestPath, Json);
            if (settings.NeighborPropagationSettings is { } neighborProp)
                encoded["neighborPropagationSettings"] = JsonSerializer.SerializeToNode(neighborProp, Json);
            if (settings.TopologyId != Guid.Empty)
                encoded["topologyId"] = JsonSerializer.SerializeToNode(settings.TopologyId);
            if (settings.TopologyName is { } topologyName)
                encoded["topologyName"] = topologyName;
            if (settings.RibbonRendererId is { } rId)
                encoded["ribbonRendererId"] = JsonSerializer.SerializeToNode(rId);
            if (settings.SpriteRendererId is { } sId)
                encoded["spriteRendererId"] = JsonSerializer.SerializeToNode(sId);
            return JsonSerializer.SerializeToElement(encoded);
        }
        return JsonSerializer.SerializeToElement(settings, Json);
    }

    public static IReadOnlyList<NodeParameterSnapshot>? CloneIdentity(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var settings = Read(parameters);
        if (settings is null || settings.TopologyId == Guid.Empty) return parameters;
        return parameters!.Select(parameter => parameter.Id == ParameterId
            ? parameter with { Value = Encode(settings with { TopologyId = Guid.NewGuid() }) }
            : parameter).ToArray();
    }

    private static ParticleTopologySettings Validate(ParticleTopologySettings settings)
    {
        if (!(settings.Version == CurrentVersion &&
                (settings.Topology is ParticleTopologyMode.Trail or ParticleTopologyMode.Chain or ParticleTopologyMode.Spatial or ParticleTopologyMode.ShortestPath or ParticleTopologyMode.NeighborPropagation) ||
              settings.Version == SpatialVersion && settings.Topology == ParticleTopologyMode.Spatial ||
              settings.Version == ShortestPathVersion && settings.Topology == ParticleTopologyMode.ShortestPath ||
              settings.Version == NeighborPropagationVersion && settings.Topology == ParticleTopologyMode.NeighborPropagation ||
              settings.Version == DiagnosticVersion && settings.Topology == ParticleTopologyMode.SequentialDiagnostic &&
                settings.Ribbon == ParticleRibbonMode.Single && settings.Width == 1 ||
              settings.Version == CrossDiagnosticVersion && settings.Topology == ParticleTopologyMode.SequentialDiagnostic &&
                settings.Ribbon == ParticleRibbonMode.Cross && settings.Width == 1 ||
              settings.Version == WidthProfileVersion && settings.Topology == ParticleTopologyMode.SequentialDiagnostic &&
                settings.WidthCurve is not null && settings.WidthWave is null ||
              settings.Version == WidthWaveVersion && settings.Topology == ParticleTopologyMode.SequentialDiagnostic &&
                settings.WidthCurve is not null && settings.WidthWave is not null ||
              settings.Version == TrailVersion && settings.Topology == ParticleTopologyMode.Trail &&
                settings.TrailSettings is not null && (settings.WidthWave is null || settings.WidthCurve is not null)) ||
            settings.TopologyName is { } name && (settings.TopologyId == Guid.Empty ||
                string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)) ||
            settings.Ribbon is not (ParticleRibbonMode.Single or ParticleRibbonMode.Cross) ||
            !double.IsFinite(settings.Width) || settings.Width < 0 || settings.Width > MaxWidth ||
            settings.Version is not (WidthProfileVersion or WidthWaveVersion or TrailVersion) && (settings.WidthCurve is not null || settings.WidthWave is not null) ||
            settings.Version != TrailVersion && settings.TrailSettings is not null ||
            (settings.RibbonRendererId is { } rr && rr == Guid.Empty) ||
            (settings.SpriteRendererId is { } sr && sr == Guid.Empty) ||
            (settings.RibbonRendererId is { } rr2 && settings.SpriteRendererId is { } sr2 && rr2 == sr2))
            throw new InvalidDataException("Invalid particle topology settings.");
        if (settings.WidthCurve is not null)
            CpuRibbonWidthProfile.Validate(new(settings.Width, settings.WidthCurve!));
        if (settings.WidthWave is { } wave) CpuRibbonWidthProfile.ValidateWave(wave);
        if (settings.TrailSettings is { } trail) CpuRibbonTrailSettings.Validate(trail);
        if (settings.SpatialSettings is { } spatial) CpuTopologySpatialSettings.Validate(spatial);
        if (settings.ShortestPathSettings is { } shortestPath) CpuTopologyShortestPathSettings.Validate(shortestPath);
        if (settings.NeighborPropagationSettings is { } neighborProp) CpuTopologyNeighborPropagationSettings.Validate(neighborProp);
        if (settings.UvSettings is { } uv) ParticleRibbonUvSettings.Validate(uv);
        if (settings.CurveSettings is { } curve) ParticleRibbonCurveSettings.Validate(curve);
        if (settings.SuspendedRibbon is { } suspended)
        {
            if (settings.Version != CurrentVersion || settings.TopologyId == Guid.Empty ||
                suspended.Version is not (DiagnosticVersion or CrossDiagnosticVersion or WidthProfileVersion or WidthWaveVersion or TrailVersion) ||
                suspended.TopologyId != Guid.Empty || suspended.TopologyName is not null || suspended.SuspendedRibbon is not null ||
                settings.Topology != (suspended.Version == TrailVersion ? ParticleTopologyMode.Trail : ParticleTopologyMode.Chain) ||
                settings.Ribbon != suspended.Ribbon || settings.Width != suspended.Width)
                throw new InvalidDataException("The suspended CPU Ribbon does not match its topology draft.");
            Validate(suspended);
        }
        return settings;
    }

    public static ParticleTopologySettings? Read(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        NodeParameterSnapshot? parameter = null;
        if (parameters is not null)
            foreach (var item in parameters)
            {
                if (item is null) throw new InvalidDataException("Invalid particle parameters.");
                if (item.Id != ParameterId) continue;
                if (parameter is not null) throw new InvalidDataException("Duplicate particle topology parameter.");
                parameter = item;
            }
        if (parameter is null) return null;
        if (parameter.Type != ParameterType) throw new InvalidDataException("Invalid particle topology parameter type.");
        return Parse(parameter.Value);
    }

    public static void RejectUnsupported(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (CpuSpriteTopology.Read(parameters) is not null)
            throw new InvalidDataException(CpuSpriteTopology.UnsupportedMessage);
        var settings = Read(parameters);
        if (settings is { Version: CurrentVersion })
            throw new InvalidDataException(UnsupportedMessage);
    }

    public static void RejectUnsupported(GraphSnapshot graph)
    {
        if (CpuParticleSchema.ContainsSharedRendererRoles(graph))
            throw new InvalidDataException("Experimental CPU Ribbon and Sprite role connections require their dedicated export.");
        CpuSpriteTopology.RejectUnsupported(graph);
        var draft = EnumerateDrafts(graph).FirstOrDefault(d =>
            d.Backend == ParticleTopologyBackend.GPU || d.Settings.Version == CurrentVersion);
        if (draft is not null)
            throw new InvalidDataException($"{UnsupportedMessage} Particle node: {draft.NodeId:D}.");
    }

    public static IReadOnlyList<ParticleTopologyDraftDiagnostic> DescribeDrafts(GraphSnapshot graph) =>
        Array.AsReadOnly(EnumerateDrafts(graph).ToArray());

    private static ParticleTopologySettings? ReadEffectiveSettings(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (Read(parameters) is { } settings)
            return settings;
        if (ParticleTopologyGraph.Read(parameters) is not { Nodes.Count: > 0 } topoGraph)
            return null;
        var primary = topoGraph.Nodes.FirstOrDefault(n => ParticleTopologyGraph.ToLegacyMode(n.Kind) is not null)
            ?? topoGraph.Nodes[0];
        return ParticleTopologyGraph.ToAuthoredSettings(primary);
    }

    private static IEnumerable<ParticleTopologyDraftDiagnostic> EnumerateDrafts(GraphSnapshot graph)
    {
        var path = new List<Guid>();
        return Visit(graph, 0);

        IEnumerable<ParticleTopologyDraftDiagnostic> Visit(GraphSnapshot current, int depth)
        {
            if (current is null || current.Nodes is null || depth > 12)
                throw new InvalidDataException("Invalid particle topology graph hierarchy.");
            foreach (var node in current.Nodes)
            {
                if (node is null) throw new InvalidDataException("Invalid particle topology graph node.");
                if (IsContainer(node.Kind) && ReadEffectiveSettings(node.Parameters) is { } settings)
                    yield return new(node.Id, path.ToArray(),
                        Services.Gpu.GpuParticleEditorService.IsGpu(node.Kind)
                            ? ParticleTopologyBackend.GPU : ParticleTopologyBackend.CPU, settings);
                if (node.ChildGraph is not { } child) continue;
                path.Add(node.Id);
                foreach (var draft in Visit(child, depth + 1)) yield return draft;
                path.RemoveAt(path.Count - 1);
            }
        }
    }

    public static bool ContainsDraft(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is not null ||
        node.ChildGraph is { } child && ContainsDraft(child));

    public static bool ContainsDiagnostic(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is { Version: DiagnosticVersion or CrossDiagnosticVersion or WidthProfileVersion or WidthWaveVersion or TrailVersion } ||
        node.ChildGraph is { } child && ContainsDiagnostic(child));

    public static bool ContainsCrossDiagnostic(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is { Version: CrossDiagnosticVersion } ||
        node.ChildGraph is { } child && ContainsCrossDiagnostic(child));

    public static bool ContainsWidthProfile(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is { Version: WidthProfileVersion or WidthWaveVersion } ||
        node.ChildGraph is { } child && ContainsWidthProfile(child));
    public static bool ContainsWidthWave(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is { WidthWave: not null } ||
        node.ChildGraph is { } child && ContainsWidthWave(child));
    public static bool ContainsCpuTrail(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsContainer(node.Kind) && Read(node.Parameters) is { Version: TrailVersion } ||
        node.ChildGraph is { } child && ContainsCpuTrail(child));
}

public sealed record TopologyOutputDescriptor(
    string Id, int SlotOffset, string DisplayName, params ParticleTopologyMode[] Modes);

public static class TopologyOutputCatalog
{
    public const int VirtualSlotBase = 900000;
    public const string AttributePrefix = "Topology:";

    public static readonly IReadOnlyList<TopologyOutputDescriptor> All =
    [
        new("path.position", 0, "Path Position", ParticleTopologyMode.Chain, ParticleTopologyMode.SequentialDiagnostic, ParticleTopologyMode.Trail),
        new("path.index", 1, "Path Index", ParticleTopologyMode.Chain, ParticleTopologyMode.SequentialDiagnostic, ParticleTopologyMode.Trail),
        new("trail.age", 2, "Trail Point Age", ParticleTopologyMode.Trail),
        new("spatial.neighborCount", 3, "Neighbor Count", ParticleTopologyMode.Spatial),
        new("spatial.nearestDistance", 4, "Nearest Neighbor Distance", ParticleTopologyMode.Spatial),
        new("shortestPath.distance", 5, "Distance from Seed", ParticleTopologyMode.ShortestPath),
        new("shortestPath.influence", 6, "Seed Influence", ParticleTopologyMode.ShortestPath),
        new("shortestPath.reachable", 7, "Reachable", ParticleTopologyMode.ShortestPath),
        new("propagation.value", 8, "Propagated Value", ParticleTopologyMode.NeighborPropagation),
        new("propagation.neighborCount", 9, "Neighbor Count", ParticleTopologyMode.NeighborPropagation),
    ];

    public static IReadOnlyList<TopologyOutputDescriptor> ForMode(ParticleTopologyMode mode) =>
        All.Where(item => item.Modes.Contains(mode)).ToArray();

    public static bool TryResolve(string? attribute, out TopologyOutputDescriptor? descriptor)
    {
        descriptor = null;
        if (attribute is null || !attribute.StartsWith(AttributePrefix, StringComparison.Ordinal))
            return false;
        var id = attribute[AttributePrefix.Length..];
        descriptor = All.FirstOrDefault(item => item.Id == id);
        return descriptor is not null;
    }
}

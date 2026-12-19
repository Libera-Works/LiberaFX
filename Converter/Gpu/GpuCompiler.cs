using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu;

public static class GpuCompiler
{
    private static readonly JsonSerializerOptions Json = CreateOptions();
    internal static string SerializeMetadata(GpuExportMetadata metadata) => JsonSerializer.Serialize(metadata, Json);
    private static JsonSerializerOptions CreateOptions()
    {
        var options = new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
            PropertyNameCaseInsensitive = false,
            WriteIndented = true,
            MaxDepth = 64
        };
        options.Converters.Add(new JsonStringEnumConverter(null, false));
        return options;
    }

    public static GpuProgram Parse(string json, GpuLimits? limits = null)
    {
        limits ??= new();
        CheckLimits(limits);
        if (json is null || Encoding.UTF8.GetByteCount(json) > limits.MaxJsonBytes)
            throw Error("JsonLimit", "JSON is null or exceeds the byte limit.");
        try
        {
            using var doc = JsonDocument.Parse(json, new JsonDocumentOptions { MaxDepth = limits.MaxJsonDepth });
            Inspect(doc.RootElement, limits);
            if (GpuOperatorNames.Problem(doc.RootElement) is { } unknown) throw Error("InvalidJson", unknown);
            var program = JsonSerializer.Deserialize<GpuProgram>(json, Json)
                ?? throw Error("JsonNull", "A program object is required.");
            var diagnostics = Validate(program, limits);
            if (diagnostics.Count != 0) throw new GpuValidationException(diagnostics);
            return program;
        }
        catch (JsonException e) { throw Error("InvalidJson", e.Message); }
    }

    private static void Inspect(JsonElement e, GpuLimits limits)
    {
        if (e.ValueKind == JsonValueKind.Object)
        {
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var property in e.EnumerateObject())
            {
                if (!names.Add(property.Name))
                    throw Error("DuplicateProperty", $"Duplicate or case-variant property '{property.Name}'.");
                if (names.Count > limits.MaxPropertiesPerObject)
                    throw Error("PropertyLimit", "Object exceeds the property limit.");
                Inspect(property.Value, limits);
            }
        }
        else if (e.ValueKind == JsonValueKind.Array)
        {
            foreach (var item in e.EnumerateArray()) Inspect(item, limits);
        }
        else if (e.ValueKind == JsonValueKind.Number && (!e.TryGetDouble(out var number) || !double.IsFinite(number)))
            throw Error("NonFinite", "JSON numbers must be finite.");
    }

    public static string Serialize(GpuProgram program, GpuLimits? limits = null)
    {
        var diagnostics = Validate(program, limits);
        if (diagnostics.Count != 0) throw new GpuValidationException(diagnostics);
        var text = JsonSerializer.Serialize(Canonical(program), Json);
        limits ??= new();
        if (Encoding.UTF8.GetByteCount(text) > limits.MaxJsonBytes) throw Error("JsonLimit", "Serialized JSON exceeds the byte limit.");
        using var document = JsonDocument.Parse(text, new JsonDocumentOptions { MaxDepth = limits.MaxJsonDepth });
        Inspect(document.RootElement, limits);
        return text;
    }

    private static GpuProgram Canonical(GpuProgram p, bool preserveKernelOrder = false) => p with
    {
        Attributes = p.Attributes.OrderBy(x => x.Id, StringComparer.Ordinal).ToList(),
        Resources = p.Resources.OrderBy(x => x.Id, StringComparer.Ordinal).ToList(),
        Kernels = (preserveKernelOrder ? p.Kernels.AsEnumerable() : p.Kernels.OrderBy(x => x.Id, StringComparer.Ordinal)).Select(k => k with
        {
            Nodes = k.Nodes.OrderBy(x => x.Id, StringComparer.Ordinal).ToList(),
            Writes = k.Writes.OrderBy(x => x.Attribute, StringComparer.Ordinal).ThenBy(x => x.Id, StringComparer.Ordinal).ToList()
        }).ToList()
    };

    public static CompiledGpuProgram Compile(GpuProgram program, GpuLimits? limits = null)
    {
        limits ??= new();
        // Snapshot frontend-owned lists before publishing immutable compiled metadata.
        var canonicalJson = Serialize(program, limits);
        var snapshot = Parse(canonicalJson, limits);
        // Emitter shapes first: Home (Particle Goal) records the final Spawn position.
        var lowered = Lower(snapshot);
        var loweredDiagnostics = Validate(lowered, limits);
        if (loweredDiagnostics.Count != 0) throw new GpuValidationException(loweredDiagnostics);
        return new CompiledGpuProgram(lowered, canonicalJson);
    }
    public static CompiledGpuProgram Compile(string json, GpuLimits? limits = null) => Compile(Parse(json, limits), limits);

    /// <summary>
    /// The program as the engines run it: matrices as rows (#182), emitter shapes, goals, constraints, the Orientation default (#127) and
    /// scalability lowered. Its attributes fix the custom attribute layout that Render Graph kernels read.
    /// </summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        // The steps of the converter itself stand here; those of single operators are handlers (GpuLowering).
        program = GpuMatrixLowering.RemoveMatrices(GpuLowering.Run(program, GpuLoweringStage.Early));
        program = GpuEmitterShapeLowering.LowerSpawnShape(program);
        program = GpuLowering.Run(GpuGoalLowering.Record(program), GpuLoweringStage.Normal);
        program = GpuOrientation.Lower(GpuConstraints.Lower(program));
        return GpuLowering.Run(program, GpuLoweringStage.Late);
    }

    private static GpuValidationException Error(string code, string message) => new([new(code, message)]);
    private static void CheckLimits(GpuLimits l)
    {
        if (l.MaxJsonBytes < 1 || l.MaxJsonDepth is < 1 or > 64 || l.MaxPropertiesPerObject < 1 ||
            l.MaxKernels is < 1 or > 1024 || l.MaxNodesPerKernel is < 1 or > 65536 ||
            l.MaxTextureSlots is < 1 or > 1024 || l.MaxFlowSteps is < 1 or > 4096 ||
            l.MaxParticleBytes < 80 || l.MaxResourceTexels < 1)
            throw new ArgumentOutOfRangeException(nameof(l), "Invalid or unsafe compiler limits.");
    }

    public static IReadOnlyList<GpuDiagnostic> Validate(GpuProgram? program, GpuLimits? limits = null)
    {
        limits ??= new();
        CheckLimits(limits);
        var d = new List<GpuDiagnostic>();
        void Add(string c, string m, string? k = null, string? n = null, string? pin = null) => d.Add(new(c, m, k, n, pin));
        if (program is null) { Add("NullProgram", "Program is required."); return d.AsReadOnly(); }
        var p = program;
        if (p.Version != 1) Add("Version", "Only IR version 1 is supported.");
        if (p.SpawnRate is { } rate && (!double.IsFinite(rate) || rate < 0 || rate > 1_000_000))
            Add("SpawnRate", "Spawn rate must be finite and between 0 and 1000000 particles per second.");
        if (p.InitialBurst is { } burst && burst > p.Capacity)
            Add("InitialBurst", "Initial burst must not exceed particle capacity.");
        if (!ValidId(p.Id)) Add("Id", "Program ID must contain 1–128 non-control characters.");
        if (p.Seed is >= 1u << 24) Add("Seed", "The system Seed must be below 16777216 (#213), as a CPU Particle's.");
        if (p.Capacity == 0 || (ulong)p.Capacity * ParticleAbi.Stride > limits.MaxParticleBytes ||
            (ulong)p.Capacity * ParticleAbi.Stride > uint.MaxValue)
            Add("Capacity", "Particle allocation is zero or exceeds byte/address limits.");
        if (p.Attributes is null || p.Resources is null || p.Kernels is null || p.Flow is null)
        { Add("NullCollection", "Program collections cannot be null."); return d.AsReadOnly(); }
        if (p.Kernels.Count > limits.MaxKernels || p.Resources.Count > 1024 || p.Flow.Count > limits.MaxFlowSteps ||
            p.Attributes.Count > limits.MaxAttributes)
        { Add("Limit", "Program collection limit exceeded."); return d.AsReadOnly(); }
        var all = new HashSet<string>(StringComparer.Ordinal) { p.Id };
        void GlobalId(string? id)
        {
            if (!ValidId(id)) Add("Id", "ID must contain 1–128 non-control characters.");
            else if (!all.Add(id!)) Add("DuplicateId", $"Duplicate program-level ID '{id}'.");
        }
        var attributes = new Dictionary<string, GpuType>(StringComparer.Ordinal);
        var attributeKeys = new HashSet<Guid>();
        foreach (var a in p.Attributes)
        {
            if (a is null || !ValidId(a.Id)) { Add("Attribute", "Invalid attribute declaration."); continue; }
            if (!attributes.TryAdd(a.Id, a.Type)) Add("DuplicateId", $"Duplicate attribute '{a.Id}'.");
            if (!ParticleAbi.IsBuiltinAttribute(a.Id) && !attributeKeys.Add(ParticleAbi.AttributeKey(a)))
                Add("DuplicateId", $"Duplicate custom attribute key for '{a.Id}'.");
            var abi = ParticleAbi.Attributes.FirstOrDefault(x => x.Id == a.Id);
            if (abi is not null && abi.Type != a.Type)
                Add("AttributeAbi", $"Attribute '{a.Id}' does not match the fixed particle ABI.");
            else if (abi is null && (!Enum.IsDefined(a.Type) || a.Type is GpuType.Quaternion or GpuType.Matrix))
                Add("AttributeAbi", $"Custom attribute '{a.Id}' has an unsupported type.");
        }
        foreach (var required in ParticleAbi.Attributes)
            if (!attributes.ContainsKey(required.Id)) Add("AttributeAbi", $"Missing ABI attribute '{required.Id}'.");
        GpuConstraints.Validate(p, attributes, d);
        GpuOrientation.Validate(attributes, d);
        var resources = new Dictionary<string, ResourceDeclaration>(StringComparer.Ordinal);
        foreach (var r in p.Resources)
        {
            if (r is null) { Add("Resource", "Null resource."); continue; }
            GlobalId(r.Id);
            if (ValidId(r.Id)) resources.TryAdd(r.Id, r);
            if (!Enum.IsDefined(r.Kind)) Add("ResourceKind", "Unknown resource kind.");
            if (r.Kind is not (ResourceKind.Texture2D or ResourceKind.FlowMap2D))
                Add("UnsupportedResource", "Storage textures and buffers are reserved, not implemented.");
            if (r.Kind == ResourceKind.FlowMap2D)
            {
                if (r.FlowMap is not { } settings)
                    Add("FlowMapSettings", "FlowMap2D resources require sampling settings.");
                else
                {
                    var bounds = new[] { settings.WorldMinimumU, settings.WorldMaximumU, settings.WorldMinimumV, settings.WorldMaximumV };
                    var ranges = new[] { settings.WorldMaximumU - settings.WorldMinimumU, settings.WorldMaximumV - settings.WorldMinimumV };
                    if (!Enum.IsDefined(settings.Encoding) || !Enum.IsDefined(settings.Coordinates) || !Enum.IsDefined(settings.AxisU) || !Enum.IsDefined(settings.AxisV) || settings.AxisU == settings.AxisV ||
                        bounds.Any(value => !double.IsFinite(value) || !float.IsFinite((float)value)) ||
                        ranges.Any(value => !double.IsFinite(value) || !float.IsFinite((float)value) || value <= 0))
                        Add("FlowMapSettings", "Flow-map axes must be distinct and world bounds must be finite, increasing, and representable as floats.");
                }
            }
            else if (r.FlowMap is not null)
                Add("FlowMapSettings", "Only FlowMap2D resources may define flow-map sampling settings.");
            if (r.Field is not null) Add("Payload", "Field slots are produced from program fields, not authored resources.");
            if ((r.Width == 0) != (r.Height == 0) || (ulong)r.Width * r.Height > limits.MaxResourceTexels)
                Add("ResourceSize", "Texture dimensions must both be zero (external) or bounded positive values.");
        }
        if (p.Fields is { } fields)
        {
            if (fields.Count > 1024) { Add("Limit", "Program field limit exceeded."); return d.AsReadOnly(); }
            foreach (var diagnostic in Fields.FieldContract.ValidateAll(fields.Where(field => field is not null)))
                d.Add(diagnostic);
            foreach (var field in fields)
            {
                if (field is null) { Add("Field", "Null field."); continue; }
                GlobalId(field.Name);
                if (ValidId(field.Name)) resources.TryAdd(field.Name, GpuFieldSlots.Slot(field));
                if (field.Backend != Fields.FieldBackend.Gpu || GpuFieldSlots.Channel(field) < 0)
                    Add("FieldProvider", $"Field '{field.Name}' is not provided on the GPU; GPU particles cannot read it.");
                else if (GpuFieldSlots.Channel(field) == 0 ? (GpuFieldSlots.Volume(field) ? field.ValueType != Fields.FieldValueType.Vector3
                        : field.ValueType is not (Fields.FieldValueType.Vector2 or Fields.FieldValueType.Vector3))
                    : field.ValueType != Fields.FieldValueType.Scalar)
                    Add("FieldProvider", $"Field '{field.Name}' value type does not match its provider output.");
            }
        }
        // Limit gpu-texture-slots (Assets/Limits/Limits.json): the kernel binds 4 textures; the editor cites the limit by code.
        if (p.Kernels.All(k => k?.Nodes is not null && k.Nodes.All(n => n is not null)) && (p.Fields?.All(f => f is not null) ?? true) &&
            p.Resources.All(r => r is not null) && GpuFieldSlots.Resources(p).Count is var slots && slots > limits.MaxTextureSlots)
            Add("TextureSlots", $"A GPU Particle reads at most {limits.MaxTextureSlots} textures (flow maps, Fluid 2D and Fluid 3D fields, " +
                $"Scene Depth); this one needs {slots}. Read fewer fields in this GPU Particle or split it.");
        var kernels = new Dictionary<string, KernelGraph>(StringComparer.Ordinal);
        foreach (var k in p.Kernels)
        {
            if (k is null) { Add("Kernel", "Null kernel."); continue; }
            GlobalId(k.Id);
            if (ValidId(k.Id)) kernels.TryAdd(k.Id, k);
            if (!Enum.IsDefined(k.Stage) || k.Stage == KernelStage.Render) Add("Stage", k.Stage == KernelStage.Render ? "Render kernels are compiled from a renderer's Render Graph and are not stored in the program." : "Unsupported kernel stage.", k.Id);
            ValidateKernel(k, attributes, resources, limits, d, p.WorldFields, p.PointSets);
        }
        bool rendered = false;
        bool updated = false;
        int spawnSteps = 0, updateSteps = 0;
        var executed = new HashSet<string>(StringComparer.Ordinal);
        foreach (var f in p.Flow)
        {
            if (f is null) { Add("Flow", "Null flow step."); continue; }
            GlobalId(f.Id);
            if (!Enum.IsDefined(f.Kind)) { Add("FlowKind", "Unknown execution flow kind."); continue; }
            if (f.SpawnShape is { } shape)
            {
                if (f.Kind != FlowKind.Spawn)
                    Add("SpawnShape", "Emitter shapes are only valid on Spawn flow steps.");
                if (!Enum.IsDefined(shape.Kind))
                    Add("SpawnShape", "Unknown emitter shape.");
                if (shape.HalfExtents is null || shape.HalfExtents.Count != 3 ||
                    shape.HalfExtents.Any(value => !double.IsFinite(value) || !float.IsFinite((float)value)) ||
                    !double.IsFinite(shape.Radius) || !float.IsFinite((float)shape.Radius))
                    Add("SpawnShape", "Shape dimensions must be finite Float3 values.");
                else if (shape.Kind == GpuSpawnShapeKind.Box && shape.HalfExtents.Any(value => value < 0) ||
                    shape.Kind is GpuSpawnShapeKind.Sphere or GpuSpawnShapeKind.Circle && shape.Radius < 0)
                    Add("SpawnShape", "Half-extents and radius must be non-negative.");
            }
            if (f.Kind is FlowKind.RenderStartTexture or FlowKind.ComputePass)
            { Add("UnsupportedPass", "Texture simulation passes are declared but not implemented."); continue; }
            if (f.Kind is FlowKind.Spawn or FlowKind.Update)
            {
                if (f.Kind == FlowKind.Spawn ? ++spawnSteps > 1 : ++updateSteps > 1)
                    Add("StageLimit", "Version 1 supports one Spawn and one Update dispatch per flow.");
                if (rendered || f.Kind == FlowKind.Spawn && updated)
                    Add("FlowOrder", "Spawn must precede Update, and all kernels must precede rendering.");
                if (f.Kind == FlowKind.Update) updated = true;
                if (f.Resource is not null) Add("FlowBinding", "Particle kernels do not accept a texture resource.");
                if (f.Kernel is null || !kernels.TryGetValue(f.Kernel, out var kernel))
                    Add("UndefinedKernel", "Flow references an undefined kernel.");
                else
                {
                    if ((f.Kind == FlowKind.Spawn ? KernelStage.Spawn : KernelStage.Update) != kernel.Stage)
                        Add("StageMismatch", "Flow and kernel stages differ.", kernel.Id);
                    if (!executed.Add(kernel.Id)) Add("DuplicateDispatch", "A kernel may execute only once per flow.", kernel.Id);
                }
            }
            else
            {
                rendered = true;
                if (f.Kernel is not null) Add("FlowBinding", "Billboard rendering does not reference a compute kernel.");
                // A render step's texture is optional: a Model step takes its textures from its materials only.
                if (f.Resource is not null && (!resources.TryGetValue(f.Resource, out var r) || r.Kind != ResourceKind.Texture2D))
                    Add("UndefinedResource", "A render step's texture must be a Texture2D resource.");
            }
        }
        if (p.Flow.Count == 0) Add("EmptyFlow", "At least one execution step is required.");
        return d.AsReadOnly();
    }

    private static bool ValidId(string? id) => !string.IsNullOrWhiteSpace(id) && id.Length <= 128 && !id.Any(char.IsControl);
    private static void ValidateKernel(KernelGraph k, Dictionary<string, GpuType> attrs,
        Dictionary<string, ResourceDeclaration> resources, GpuLimits limits, List<GpuDiagnostic> d, IReadOnlyList<string>? worldFields = null,
        IReadOnlyList<string>? pointSets = null)
    {
        void Add(string c, string m, string? n = null, string? pin = null) => d.Add(new(c, m, k.Id, n, pin,
            k.Nodes?.FirstOrDefault(x => x is not null && x.Id == n)?.SourceSpan ??
            k.Writes?.FirstOrDefault(x => x is not null && x.Id == n)?.SourceSpan));
        if (k.Nodes is null || k.Writes is null) { Add("NullCollection", "Kernel collections cannot be null."); return; }
        if (k.Nodes.Count > limits.MaxNodesPerKernel || k.Writes.Count > attrs.Count)
        { Add("Limit", "Kernel exceeds node/write limits."); return; }
        var nodes = new Dictionary<string, GpuNode>(StringComparer.Ordinal);
        var local = new HashSet<string>(StringComparer.Ordinal);
        foreach (var n in k.Nodes)
        {
            if (n is null || !ValidId(n.Id)) { Add("Id", "Invalid node ID."); continue; }
            if (!local.Add(n.Id)) Add("DuplicateId", "Duplicate kernel-local ID.", n.Id);
            nodes.TryAdd(n.Id, n);
        }
        foreach (var n in nodes.Values)
        {
            if (!Enum.IsDefined(n.Type) || n.Type == GpuType.Quaternion)
                Add("UnsupportedType", "Unknown types and semantic Quaternion are unsupported.", n.Id, "out");
            if (n.SourceSpan is { } span && (span.Start < 0 || span.Length < 0 || (long)span.Start + span.Length > int.MaxValue))
                Add("TextSpan", "Invalid source span.", n.Id);
            if (n.Inputs is null || n.Value is null) { Add("NullCollection", "Node collections cannot be null.", n.Id); continue; }
            if (!GpuOperationRegistry.Operations.TryGetValue(n.Op, out var op))
            { Add("UnsupportedOp", "Operation is not in the safe GPU registry.", n.Id); continue; }
            if (n.Inputs.Count < op.MinInputs || n.Inputs.Count > op.MaxInputs)
            { Add("Arity", "Wrong operation input count.", n.Id); continue; }
            var input = new List<GpuType>();
            var defaultDescriptors = n.Op == GpuOp.Constant ? null : GpuOperationRegistry.GetDefaultInputs(n.Op, n.Type);
            for (int i = 0; i < n.Inputs.Count; i++)
            {
                if (n.Inputs[i] == "" && defaultDescriptors is not null && i < defaultDescriptors.Count)
                {
                    input.Add(defaultDescriptors[i].DefaultType);
                    if (n.InputDefaults is not null && i < n.InputDefaults.Count && n.InputDefaults[i] is { } overrideValues)
                    {
                        foreach (var v in overrideValues)
                            if (!double.IsFinite(v))
                                Add("Literal", "Unconnected input default must be finite.", n.Id, $"in{i}");
                    }
                }
                else if (n.Inputs[i] is null || !nodes.TryGetValue(n.Inputs[i], out var referenced))
                    Add("UndefinedNode", "Undefined input reference.", n.Id, $"in{i}");
                else input.Add(referenced.Type);
            }
            if (n.Op is not (GpuOp.Constant or GpuOp.Scalability) && n.Value.Count != 0 && !(n.Op is GpuOp.SceneDepth or GpuOp.SceneCollide or GpuOp.PointSetSample && n.Value.Count == 1) && !(n.Op == GpuOp.CollideShape && n.Value.Count == 2) ||
                n.Op is not (GpuOp.ReadAttribute or GpuOp.ReadAttributeById) && n.Attribute is not null ||
                n.Op != GpuOp.ReadUniform && n.Uniform is not null ||
                n.Op is not (GpuOp.SampleFlowMap or GpuOp.SampleField or GpuOp.FieldInside or GpuOp.WorldField or GpuOp.SceneDepth or GpuOp.SceneCollide
                    or GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount) && n.Resource is not null ||
                n.Op is not (GpuOp.Component or GpuOp.WorldField or GpuOp.SceneDepth or GpuOp.SceneCollide or GpuOp.CollideShape
                    or GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount or GpuOp.DecomposeTransform) && n.ComponentIndex is not null ||
                n.Op != GpuOp.FCurve && (n.Curve is not null || n.CurveTable is not null))
                Add("Payload", "Unexpected operation payload.", n.Id);
            if (n.Op == GpuOp.WorldField)
            {
                // W6-1: a Field of the effect's Field Graph, by name; ComponentIndex selects the output.
                var selector = n.ComponentIndex ?? -1;
                if (string.IsNullOrWhiteSpace(n.Resource) || !GpuWorldFields.Outputs.Values.Contains(selector))
                    Add("WorldFieldReference", "World Field needs a Field name and one of its outputs.", n.Id, "resource");
                else if (n.Type != GpuWorldFields.Type(selector))
                    Add("TypeMismatch", $"World Field output {GpuWorldFields.Format(n.Resource!, selector)} is {GpuWorldFields.Type(selector)}.", n.Id, "out");
                else if (worldFields is { } table && !table.Contains(n.Resource!, StringComparer.Ordinal))
                    Add("WorldFieldReference", $"World Field reads Field '{n.Resource}', which is not in this effect's Field Graph.", n.Id, "resource");
                if (k.Stage == KernelStage.Render)
                    Add("WorldFieldStage", "World Field is read in Spawn and Update kernels, not in render kernels.", n.Id);
            }
            if (GpuPointSets.IsPointSetOp(n.Op))
            {
                // A Point Set of the Attribute Graph, by name (Sample, Count); ComponentIndex: domain or attribute.
                var selector = n.ComponentIndex ?? -1;
                if (GpuPointSets.IsUserRead(n))
                {
                    // #107: a user attribute by name, bound to runtime attribute 8 + k per scope (unbound: none yet).
                    if (string.IsNullOrWhiteSpace(n.Resource))
                        Add("PointSetAttribute", "Read Point Attribute needs an attribute name.", n.Id, "resource");
                    else if (!GpuPointSets.IsUserType(n.Type))
                        Add("TypeMismatch", "A Point Set user attribute is Float, Float2, Float3 or Float4.", n.Id, "out");
                    else if (n.ComponentIndex is { } bound && (bound < GpuPointSets.FirstUserColumn || bound >= GpuPointSets.FirstUserColumn + GpuPointSets.MaximumUserColumns))
                        Add("PointSetAttribute", "A user attribute binds to a user column.", n.Id, "component");
                }
                else if (n.Op == GpuOp.PointSetRead)
                {
                    if (selector < 0 || selector >= GpuPointSets.Attributes.Count)
                        Add("PointSetAttribute", "Read Point Attributes needs one of Position, Normal, Tangent, UV0, UV1, Color, Binormal, Scale, BoneIndices or BoneWeights.", n.Id, "component");
                    else if (n.Type != GpuPointSets.AttributeType(selector))
                        Add("TypeMismatch", $"Point Set attribute {GpuPointSets.Attributes[selector]} is {GpuPointSets.AttributeType(selector)}.", n.Id, "out");
                }
                else
                {
                    if (string.IsNullOrWhiteSpace(n.Resource))
                        Add("PointSetReference", "Choose a Point Set from the Attribute Graph.", n.Id, "resource");
                    else if (pointSets is { } table && !table.Contains(n.Resource!, StringComparer.Ordinal))
                        Add("PointSetReference", $"Point Set '{n.Resource}' is not in the Attribute Graph.", n.Id, "resource");
                    if (!(selector is 0 or 1 || n.Op == GpuOp.PointSetSample && GpuPointSets.IsCurvePick(selector)))
                        Add("PointSetDomain", n.Op == GpuOp.PointSetSample
                            ? "A Point Set pick is vertex (0), surface (1), curve (2), sweep (3) or uniform (4)."
                            : "A Point Set count is points (0) or triangles (1).", n.Id, "component");
                    if (n.Op == GpuOp.PointSetSample && selector == 3 && !(n.Value.Count == 1 && double.IsFinite(n.Value[0]) && n.Value[0] > 0))
                        Add("PointSetDuration", "A sweep needs a duration above 0 seconds.", n.Id);
                    else if (n.Op == GpuOp.PointSetSample && selector is 2 or 4 && n.Value.Count != 0)
                        Add("Payload", "Curve and uniform picks take no value.", n.Id);
                    else if (n.Op == GpuOp.PointSetSample && selector is 0 or 1 && n.Value.Count == 1 && !(n.Value[0] >= 0 && n.Value[0] <= 1000 && Math.Truncate(n.Value[0]) == n.Value[0]))
                        Add("PointSetStream", "The random stream is a whole number from 0 to 1000.", n.Id);
                }
                if (k.Stage == KernelStage.Render)
                    Add("PointSetStage", "Point Sets are read in Spawn and Update kernels, not in render kernels.", n.Id);
            }
            if (n.Op is GpuOp.SceneDepth or GpuOp.SceneCollide)
            {
                // W7c: a Scene Depth Field of the effect's Field Graph, by name; ComponentIndex selects the output.
                var selector = n.ComponentIndex ?? -1;
                if (string.IsNullOrWhiteSpace(n.Resource) || !GpuSceneDepth.Valid(n.Op, selector))
                    Add("SceneDepthReference", "Scene Depth needs a Scene Depth Field name and one of its outputs.", n.Id, "resource");
                else if (n.Type != GpuSceneDepth.Type(n.Op, selector))
                    Add("TypeMismatch", $"Scene Depth output {selector} is {GpuSceneDepth.Type(n.Op, selector)}.", n.Id, "out");
                if (n.Value.Count == 1 && !(n.Value[0] > 0 && n.Value[0] <= 1e6))
                    Add("SceneDepthThickness", "Scene Depth thickness must be positive.", n.Id);
                if (k.Stage == KernelStage.Render)
                    Add("SceneDepthStage", "Scene Depth is read in Spawn and Update kernels, not in render kernels.", n.Id);
            }
            if (n.Op == GpuOp.CollideShape)
            {
                // #167: Value = [shape, inside], ComponentIndex = output; the type follows the output.
                if (!GpuCollideLowering.Valid(n))
                    Add("CollideShape", "Collide Shape needs a shape (plane, sphere or box; inside for a sphere or box) and one of its outputs (position, velocity or hit).", n.Id);
                else if (n.Type != GpuCollideLowering.Type(n.ComponentIndex!.Value))
                    Add("TypeMismatch", $"Collide Shape output {n.ComponentIndex} is {GpuCollideLowering.Type(n.ComponentIndex!.Value)}.", n.Id, "out");
                if (k.Stage == KernelStage.Render)
                    Add("CollideShapeStage", "Collide Shape moves particles in Spawn and Update kernels, not in render kernels.", n.Id);
            }
            if (n.Op == GpuOp.DecomposeTransform)
            {
                // #182: ComponentIndex = output (position, rotation, quaternion, scale, valid); the type follows the output.
                if (n.ComponentIndex is not (>= 0 and <= 4))
                    Add("DecomposeOutput", "Decompose Transform needs one of its outputs: position, rotation, quaternion, scale or valid.", n.Id, "component");
                else if (n.Type != GpuOperationRegistry.DecomposeType(n.ComponentIndex.Value))
                    Add("TypeMismatch", $"Decompose Transform output {GpuOperationRegistry.DecomposeOutputs[n.ComponentIndex.Value]} is {GpuOperationRegistry.DecomposeType(n.ComponentIndex.Value)}.", n.Id, "out");
            }
            if (n.Op == GpuOp.EmitEvent && k.Stage == KernelStage.Render)
                Add("EmitEventStage", "Emit Event records particles in Spawn and Update kernels, not in render kernels.", n.Id);
            if (GpuGoalLowering.IsGoalOp(n.Op) && k.Stage == KernelStage.Render)
                Add("GoalStage", "Spring and Arrive move particles in Spawn and Update kernels, not in render kernels.", n.Id);
            if (n.Op == GpuOp.Scalability)
            {
                // #109: Low, Medium, High, Ultra, Cinematic; the result follows the live quality tier.
                if (n.Value.Count != GpuScalabilityLowering.TierCount || n.Value.Any(v => !double.IsFinite(v) || Math.Abs(v) > float.MaxValue))
                    Add("ScalabilityValues", "Scalability needs five finite values (Low, Medium, High, Ultra, Cinematic).", n.Id, "value");
            }
            if ((n.Op == GpuOp.Scalability || n.Op == GpuOp.ReadUniform && n.Uniform == GpuScalabilityLowering.TierUniform) && k.Stage == KernelStage.Render)
                Add("ScalabilityStage", "Scalability and Quality Tier are read in Spawn and Update kernels, not in render kernels.", n.Id);
            if (n.Op == GpuOp.FCurve && n.CurveTable is { } curveTable)
            {
                // #270: a table baked by the editor (a CPU sprite's F-Curve).
                if (n.Curve is not null || !GpuCurveTable.ValidBits(curveTable.Bits) || curveTable.Samples is < GpuCurveTable.MinSamples or > GpuCurveTable.MaxSamples ||
                    curveTable.Words.Length != GpuCurveTable.WordCount(curveTable.Samples, curveTable.Bits) ||
                    !float.IsFinite(curveTable.TimeMin) || !float.IsFinite(curveTable.StepsPerSecond) || !float.IsFinite(curveTable.Unit) || !float.IsFinite(curveTable.Bias))
                    Add("Curve", "Invalid F-Curve table.", n.Id, "curve");
            }
            else if (n.Op == GpuOp.FCurve)
            {
                if (n.Curve is null || n.Curve.Keys is not { Count: >= 1 and <= 64 } ||
                    n.Curve.Keys.Any(key => key is null || !double.IsFinite(key.Time) || !double.IsFinite(key.Value) ||
                        !double.IsFinite(key.InTangent) || !double.IsFinite(key.OutTangent) ||
                        Math.Abs(key.Time) > 1e6 || Math.Abs(key.Value) > 1e6))
                    Add("Curve", "F-Curve requires 1-64 finite keys.", n.Id, "curve");
            }
            if (n.Op == GpuOp.Constant)
            {
                if (n.Value.Count != GpuOperationRegistry.Components(n.Type)) Add("Components", "Wrong literal component count.", n.Id, "value");
                foreach (var v in n.Value.Take(n.Type == GpuType.Matrix ? 16 : 4))
                {
                    bool valid = double.IsFinite(v) && (GpuOperationRegistry.Float(n.Type) || n.Type == GpuType.Matrix ? Math.Abs(v) <= float.MaxValue :
                        n.Type == GpuType.Int ? v >= int.MinValue && v <= int.MaxValue && Math.Truncate(v) == v :
                        n.Type == GpuType.UInt ? v >= 0 && v <= uint.MaxValue && Math.Truncate(v) == v :
                        n.Type == GpuType.Bool && v is 0 or 1);
                    if (!valid) Add("Literal", "Literal is nonfinite, out of range, or not an exact integer/bool.", n.Id, "value");
                }
            }
            if (input.Count != n.Inputs.Count) continue;
            bool validType = op.Policy switch
            {
                TypePolicy.Literal => true,
                TypePolicy.Attribute => n.Attribute is not null && attrs.TryGetValue(n.Attribute, out var t) && t == n.Type,
                TypePolicy.Uniform => ParticleAbi.TryGetUniform(n.Uniform, out var t) && t == n.Type,
                TypePolicy.ReadById => n.Attribute is not null && attrs.TryGetValue(n.Attribute, out var t) && t == n.Type &&
                    input.Count == 1 && GpuOperationRegistry.IsIdInput(input[0]),
                TypePolicy.ReadByIdFound => n.Type == GpuType.Bool &&
                    input.Count == 1 && GpuOperationRegistry.IsIdInput(input[0]),
                TypePolicy.Component => n.Type == GpuType.Float && GpuOperationRegistry.Float(input[0]) &&
                    GpuOperationRegistry.Components(input[0]) > 1 && n.ComponentIndex is >= 0 &&
                    n.ComponentIndex < GpuOperationRegistry.Components(input[0]),
                _ => GpuOperationRegistry.TypesMatch(n.Op, n.Type, input)
            };
            if (!validType) Add("TypeMismatch", "Operation types or declared attribute/uniform do not match.", n.Id, "out");
            if (n.Op == GpuOp.SampleFlowMap &&
                (n.Resource is null || !resources.TryGetValue(n.Resource, out var resource) || resource.Kind != ResourceKind.FlowMap2D))
                Add("FlowMapResource", "Flow-map sampling requires a declared FlowMap2D resource.", n.Id, "resource");
            if (n.Op is GpuOp.SampleField or GpuOp.FieldInside)
            {
                if (n.Resource is null || !resources.TryGetValue(n.Resource, out var slot) || slot.Field is not { } field)
                    Add("FieldReference", "Field sampling requires a declared program field.", n.Id, "resource");
                else if (n.Op == GpuOp.SampleField && n.Type != GpuFieldSlots.ValueType(field))
                    Add("TypeMismatch", $"Field '{field.Name}' samples as {GpuFieldSlots.ValueType(field)}.", n.Id, "out");
            }
            if (op.Policy == TypePolicy.FractalNoise)
                for (int i = 2; i < 4; i++)
                    if (nodes.TryGetValue(n.Inputs[i], out var parameter) && parameter.Op == GpuOp.Constant && parameter.Value?.Count == 1 &&
                        (parameter.Value[0] < op.Inputs[i].Minimum || parameter.Value[0] > op.Inputs[i].Maximum))
                        Add("NoiseParameter", "Noise octaves must be 1–8 and gain must be 0–1.", n.Id, $"in{i}");
        }
        var written = new HashSet<string>(StringComparer.Ordinal);
        foreach (var w in k.Writes)
        {
            if (w is null) { Add("Write", "Null write."); continue; }
            if (w.SourceSpan is { } span && (span.Start < 0 || span.Length < 0 || (long)span.Start + span.Length > int.MaxValue))
                Add("TextSpan", "Invalid source span.", w.Id);
            if (!ValidId(w.Id)) Add("Id", "Invalid write ID.", w.Id);
            else if (!local.Add(w.Id)) Add("DuplicateId", "Duplicate kernel-local ID.", w.Id);
            if (w.Attribute is null || !written.Add(w.Attribute)) Add("DuplicateWrite", "An attribute may be written only once per kernel.", w.Id, "attribute");
            if (w.Attribute is null || !attrs.TryGetValue(w.Attribute, out var type)) Add("IllegalWrite", "Unknown particle attribute.", w.Id, "attribute");
            else if (w.Value is null || !nodes.TryGetValue(w.Value, out var value)) Add("UndefinedNode", "Write references an undefined node.", w.Id, "value");
            else if (type != value.Type) Add("TypeMismatch", "Attribute write requires an exact type.", w.Id, "value");
        }
        if (Topological(nodes).Count != nodes.Count) Add("Cycle", "Kernel dataflow contains a cycle.");
    }

    internal static List<GpuNode> Topological(IReadOnlyDictionary<string, GpuNode> nodes)
    {
        var incoming = nodes.Keys.ToDictionary(x => x, _ => 0, StringComparer.Ordinal);
        var consumers = nodes.Keys.ToDictionary(x => x, _ => new List<string>(), StringComparer.Ordinal);
        foreach (var n in nodes.Values)
            foreach (var id in n.Inputs ?? [])
                if (id is not null && nodes.ContainsKey(id)) { incoming[n.Id]++; consumers[id].Add(n.Id); }
        var ready = new SortedSet<string>(incoming.Where(x => x.Value == 0).Select(x => x.Key), StringComparer.Ordinal);
        var result = new List<GpuNode>();
        while (ready.Count > 0)
        {
            var id = ready.Min!;
            ready.Remove(id);
            result.Add(nodes[id]);
            foreach (var next in consumers[id]) if (--incoming[next] == 0) ready.Add(next);
        }
        return result;
    }

    internal static GpuProgram MaterializeUnconnectedDefaults(GpuProgram program)
    {
        if (!program.Kernels.Any(k => k.Nodes.Any(n => n.Inputs.Any(id => id == ""))))
            return program;
        return program with { Kernels = program.Kernels.Select(MaterializeUnconnectedDefaults).ToList() };
    }

    internal static KernelGraph MaterializeUnconnectedDefaults(KernelGraph k)
    {
        if (!k.Nodes.Any(n => n.Inputs.Any(id => id == "")))
            return k;
        var extra = new List<GpuNode>();
        var updated = new List<GpuNode>(k.Nodes.Count);
        foreach (var n in k.Nodes)
        {
            if (!n.Inputs.Any(id => id == ""))
            {
                updated.Add(n);
                continue;
            }
            var defs = GpuOperationRegistry.GetDefaultInputs(n.Op, n.Type);
            var inputs = new List<string>(n.Inputs);
            for (var i = 0; i < inputs.Count; i++)
            {
                if (inputs[i] != "" || i >= defs.Count) continue;
                var def = defs[i];
                var constId = $"__default_{n.Id}_{i}";
                var values = n.InputDefaults is not null && i < n.InputDefaults.Count && n.InputDefaults[i] is { Count: > 0 } custom
                    ? custom.ToList()
                    : def.DefaultValue.ToList();
                var expectedCount = GpuOperationRegistry.Components(def.DefaultType);
                while (values.Count < expectedCount) values.Add(0d);
                if (values.Count > expectedCount) values = values.Take(expectedCount).ToList();
                extra.Add(new GpuNode { Id = constId, Op = GpuOp.Constant, Type = def.DefaultType, Value = values });
                inputs[i] = constId;
            }
            updated.Add(n with { Inputs = inputs, InputDefaults = null });
        }
        updated.AddRange(extra);
        return k with { Nodes = updated };
    }
}

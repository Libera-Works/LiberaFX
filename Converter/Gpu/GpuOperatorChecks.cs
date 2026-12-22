namespace LiberaFx.Converter.Gpu;

/// <summary>The settings a node of an operator may carry; anything else is the error "Payload".</summary>
/// <param name="Attribute">Whether <see cref="GpuNode.Attribute"/> may be set; the operator checks it.</param>
/// <param name="Values">How many numbers <see cref="GpuNode.Value"/> may have instead of none; -1 = the operator checks them.</param>
/// <param name="SizeRadius">Whether it may take its radius from the particle's size (<see cref="GpuNode.RadiusFromSize"/>).</param>
internal readonly record struct GpuNodePayload(int Values = 0, bool Resource = false, bool Component = false, bool Curve = false, bool SizeRadius = false, bool Attribute = false);

/// <summary>#321, #322: what an operator checks itself, beside its input count and types. A lowering or an instruction handler may have it.</summary>
internal interface IGpuOperatorChecks
{
    GpuNodePayload Payload(GpuOp op) => default;
    /// <summary>The node's settings and stage, before its input types are checked.</summary>
    void Validate(GpuNode node, GpuNodeCheck check) { }
    /// <summary>After the input types were checked, when every input is known.</summary>
    void ValidateConnected(GpuNode node, GpuNodeCheck check) { }
}

/// <summary>Where a checked node stands, and where its errors go. The table lists are null while a graph is authored.</summary>
internal sealed record GpuNodeCheck(KernelStage Stage, IReadOnlyDictionary<string, ResourceDeclaration> Resources, IReadOnlyList<string>? WorldFields,
    IReadOnlyList<string>? PointSets, Action<string, string, string?, string?> Report)
{
    public void Error(GpuNode node, string code, string message, string? pin = null) => Report(code, message, node.Id, pin);
}

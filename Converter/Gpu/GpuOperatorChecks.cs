namespace LiberaFx.Converter.Gpu;

/// <summary>The settings a node of an operator may carry; anything else is the error "Payload".</summary>
/// <param name="Values">How many numbers <see cref="GpuNode.Value"/> may have instead of none; -1 = the operator checks them.</param>
internal readonly record struct GpuNodePayload(int Values = 0, bool Resource = false, bool Component = false, bool Curve = false);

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

/// <summary>The checks of the built-in operators, from their handlers.</summary>
internal static class GpuOperatorChecks
{
    private static readonly Dictionary<GpuOp, IGpuOperatorChecks> BuiltIn = Create();

    public static IGpuOperatorChecks? Of(GpuOp op) => BuiltIn.GetValueOrDefault(op);

    private static Dictionary<GpuOp, IGpuOperatorChecks> Create()
    {
        var checks = new Dictionary<GpuOp, IGpuOperatorChecks>();
        // Add: two handlers of one operator cannot both check it.
        foreach (var registration in GpuLowering.BuiltIn)
            if (registration.Handler is IGpuOperatorChecks lowering)
                foreach (var op in registration.Operators) checks.Add(op, lowering);
        foreach (var (op, handler) in GpuInstructionHandlers.All)
            if (handler is IGpuOperatorChecks instruction) checks.Add(op, instruction);
        return checks;
    }
}

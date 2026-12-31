namespace LiberaFx.Converter.Ir;

/// <summary>What an instruction takes from outside its program, or leaves there.</summary>
public enum IrUseKind
{
    ReadsAttribute,
    WritesAttribute,
    /// <summary>It reads another particle than its own. The name is empty.</summary>
    ReadsOthers,
    ReadsAttributeOfOthers,
    /// <summary>A number that is the same for every particle of a step or a draw: the time, a row of the view.</summary>
    Uniform,
    WorldField,
    PointSet,
    /// <summary>A user attribute of a Point Set.</summary>
    PointSetAttribute,
    Event,
    Texture
}

/// <param name="Name">As the targets share it: Position, deltaTime, the name of a Field.</param>
/// <param name="Type">Of an attribute, where the front end knows it.</param>
public readonly record struct IrUse(IrUseKind Kind, string Name = "", IrType Type = IrType.None);

/// <summary>
/// The head of a program (docs/design/foundation-2.md, P3): what it reads and writes outside itself. The particle record, the upload of CPU particles and what a host must
/// bind come from here. Each instruction carries its own uses and the head is made from the instructions that are there, so no pass can make it wrong.
/// </summary>
public sealed class IrHead(IEnumerable<IrUse> uses)
{
    /// <summary>Each use once, in the order of the program.</summary>
    public IReadOnlyList<IrUse> Uses { get; } = [.. uses.Distinct()];

    public IEnumerable<IrUse> Of(IrUseKind kind) => Uses.Where(use => use.Kind == kind);
    public IEnumerable<string> Names(IrUseKind kind) => Of(kind).Select(use => use.Name).Distinct(StringComparer.Ordinal);
    public bool Has(IrUseKind kind) => Uses.Any(use => use.Kind == kind);
    public bool Has(IrUseKind kind, string name) => Uses.Any(use => use.Kind == kind && use.Name == name);
    /// <summary>Of several programs that share their particles.</summary>
    public static IrHead Of(IEnumerable<IrHead> heads) => new(heads.SelectMany(head => head.Uses));
}

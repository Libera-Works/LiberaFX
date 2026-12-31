namespace LiberaFx.Converter.Ir;

/// <summary>A program as a target writes it, after its passes.</summary>
/// <param name="Target">CPU, GPU or Picture.</param>
/// <param name="Name">What the target knows of it: the stage of a kernel, or "".</param>
public sealed record IrListed(string Target, string Name, IrProgram Program, IIrNames Names);

/// <summary>Hands every program that this flow of control writes to one listener (<c>LiberaFxConverter inspect --pyxis</c>). Nobody listens during an export.</summary>
public static class IrListing
{
    private static readonly AsyncLocal<Action<IrListed>?> Listening = new();

    public static Action<IrListed>? Listener { get => Listening.Value; set => Listening.Value = value; }
}

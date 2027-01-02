using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Settings;

/// <summary>#327: gets the compiler for shader functions from its publisher, after the user's click only.</summary>
public static class ShaderCheckCompilerDownload
{
    /// <summary>Tests answer the request here; nothing in the tests reaches the network.</summary>
    internal static Func<HttpMessageHandler> Handler { get; set; } = FileDownload.Network;

    public static async Task RunAsync(IProgress<double> progress, CancellationToken cancel)
    {
        var expected = ShaderCheckCompiler.File;
        await using var file = ShaderCheckCompiler.CreateDownload();
        // A longer file than the expected one is refused by Install too.
        await FileDownload.RunAsync(Handler(), expected.Address, expected.Size, file, progress, cancel);
        await Task.Run(() => ShaderCheckCompiler.Install(file), CancellationToken.None);
    }

    /// <summary>The same file, brought by the user: for a computer without internet.</summary>
    public static Task UseFileAsync(Stream zip) => Task.Run(() => ShaderCheckCompiler.Install(zip));
}

using LiberaFx.Conversion;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>Files open as they were saved while one of these exists: opening a file runs the steps (#564). For the graph of a kernel (#562), which stays until its view goes.</summary>
internal sealed class EarlierFiles : IDisposable
{
    private readonly ConversionChain _usual = FileConversion.Chain;
    public EarlierFiles() => FileConversion.Chain = new([], []);
    public void Dispose() => FileConversion.Chain = _usual;
}

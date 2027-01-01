using System.Text;

namespace LiberaFx.Services.Extensions;

public static class LogTextExporter
{
    public static Task SaveAsync(string path, string text) =>
        WholeFile.WriteAsync(path, new UTF8Encoding(false).GetBytes(text));
}

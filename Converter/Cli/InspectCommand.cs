using LiberaFx.Converter;

/// <summary><c>inspect --pyxis</c> shows what the converter makes of an effect before it is a packet.</summary>
internal static class InspectCommand
{
    private const string Usage = "Usage: LiberaFxConverter inspect <input.lfxproj> --pyxis [--engine <unreal|unity|godot>] [--output <file>]";

    public static async Task<int> RunAsync(string[] args)
    {
        string? input = null, engine = null, output = null;
        var pyxis = false;
        for (var index = 0; index < args.Length; index++)
            if (args[index] == "--pyxis") pyxis = true;
            else if (args[index] == "--engine" && index + 1 < args.Length && engine is null) engine = args[++index];
            else if (args[index] == "--output" && index + 1 < args.Length && output is null) output = Path.GetFullPath(args[++index]);
            else if (!args[index].StartsWith("--", StringComparison.Ordinal) && input is null) input = Path.GetFullPath(args[index]);
            else { Console.Error.WriteLine(Usage); return 2; }
        if (input is null || !pyxis) { Console.Error.WriteLine(Usage); return 2; }
        try
        {
            var text = await PyxisText.OfFileAsync(input, engine);
            if (output is null) Console.Out.Write(text);
            else
            {
                Directory.CreateDirectory(Path.GetDirectoryName(output)!);
                await File.WriteAllTextAsync(output, text);
            }
            return 0;
        }
        catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or System.Text.Json.JsonException or ArgumentException or NotSupportedException)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
    }
}

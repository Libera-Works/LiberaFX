using LiberaFx.Converter;

/// <summary><c>inspect</c> shows what the converter makes of an effect before it is a packet: Pyxis, and Vela for the GPU Particles.</summary>
internal static class InspectCommand
{
    private const string Usage = "Usage: LiberaFxConverter inspect <input.lfxproj> (--pyxis | --vela [--shaders <folder>]) [--engine <unreal|unity|godot>] [--output <file>]";

    public static async Task<int> RunAsync(string[] args)
    {
        string? input = null, engine = null, output = null, shaders = null;
        bool pyxis = false, vela = false;
        for (var index = 0; index < args.Length; index++)
            if (args[index] == "--pyxis") pyxis = true;
            else if (args[index] == "--vela") vela = true;
            else if (args[index] == "--shaders" && index + 1 < args.Length && shaders is null) shaders = Path.GetFullPath(args[++index]);
            else if (args[index] == "--engine" && index + 1 < args.Length && engine is null) engine = args[++index].ToLowerInvariant();
            else if (args[index] == "--output" && index + 1 < args.Length && output is null) output = Path.GetFullPath(args[++index]);
            else if (!args[index].StartsWith("--", StringComparison.Ordinal) && input is null) input = Path.GetFullPath(args[index]);
            else { Console.Error.WriteLine(Usage); return 2; }
        // A shader is for one engine, so that one has to be named.
        if (input is null || pyxis == vela || shaders is not null && (!vela || engine is null)) { Console.Error.WriteLine(Usage); return 2; }
        try
        {
            string text;
            if (pyxis) text = await PyxisText.OfFileAsync(input, engine);
            else
            {
                var programs = await PyxisText.VelaOfFileAsync(input, engine);
                text = PyxisText.Vela(programs);
                if (shaders is not null) VelaShaders.Write(shaders, engine!, programs);
            }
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

using LiberaFx.Services.Bake;

/// <summary>Samples a World Field of an effect run headless to a time.</summary>
internal static class FieldSampler
{
    /// <summary>8 doubles per effect-space position (BakeHost.SampleStride): force xyz, influence, distance, direction xyz.</summary>
    public static double[] Sample(LiberaFx.Models.Graph.GraphSnapshot graph, string fieldName, double seconds, double[] positions, string nativeLibrary)
    {
        var table = LiberaFx.Converter.Cpu.WorldFieldTable.Extract(graph);
        var field = table.Find(fieldName);
        if (field < 0) throw new InvalidDataException($"'{fieldName}' is not a World Field of this effect.");
        var package = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph));
        using var native = new BakeHost(nativeLibrary);
        var host = native.Create(package);
        try
        {
            native.RunTo(host, seconds);
            return native.Sample(host, (uint)field, positions);
        }
        finally { native.Release(host); }
    }
}

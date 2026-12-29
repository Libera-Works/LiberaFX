using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #589 (docs/design/effect-ir.md 4.3): the GPU work of a scope is one LFGE block in the package. The compiler works on the JSON of
// GpuProgramDeliveryService; here it becomes the block, and the block becomes JSON again for the tools.
public static partial class SpawnableGroupPackageBinary
{
    /// <summary>A scope's GPU work as the package stores it (LIBERA_SPAWNABLE_GPU); empty when it has none.</summary>
    public static byte[] GpuBlock(IReadOnlyList<GraphNodeSnapshot> containers, byte[] programs) => GpuBlock(containers, programs, null);

    private static byte[] GpuBlock(IReadOnlyList<GraphNodeSnapshot> containers, byte[] programs, LibraryCollector? libraries)
    {
        ArgumentNullException.ThrowIfNull(programs);
        if (containers.Count == 0 && programs.Length == 0) return [];
        JsonObject scope;
        try { scope = programs.Length == 0 ? new JsonObject { ["version"] = 1, ["programs"] = new JsonArray() } : JsonNode.Parse(StrictUtf8.GetString(programs))!.AsObject(); }
        catch (Exception error) when (error is JsonException or DecoderFallbackException or InvalidOperationException or NullReferenceException)
        {
            throw new InvalidDataException("Invalid GPU executable payload.", error);
        }
        // Without a container there is nothing to run. A list that has something all the same is written, so that Core can refuse it by name.
        if (containers.Count == 0 && !scope.Any(pair => pair.Value is JsonArray { Count: > 0 })) return [];
        scope["containers"] = new JsonArray([.. containers.Select(container => JsonValue.Create(container.Id))]);
        return PackageBlock.Write(PackageBlocks.GpuBlock, JsonSerializer.SerializeToUtf8Bytes(scope),
            libraries is null ? null : values => libraries.Add(LibrarySpriteValues, values));
    }

    // The containers come back with their ids alone: no runtime reads more of them.
    private static (IReadOnlyList<GraphNodeSnapshot> Containers, byte[] Programs) ReadGpuBlock(byte[] block, PackageBlock.Load? load)
    {
        if (block.Length == 0) return ([], []);
        var scope = JsonNode.Parse(PackageBlock.Read(PackageBlocks.GpuBlock, block, load))!.AsObject();
        var containers = scope["containers"]!.AsArray().Select(id => new GraphNodeSnapshot(id!.GetValue<Guid>(), new GraphNodeKind("GpuContainer"), "", 0, 0, "", default)).ToArray();
        scope.Remove("containers");
        return (Array.AsReadOnly(containers), JsonSerializer.SerializeToUtf8Bytes(scope));
    }
}

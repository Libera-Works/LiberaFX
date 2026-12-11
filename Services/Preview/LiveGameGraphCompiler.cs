using System.Buffers.Binary;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Preview;

public sealed record LiveGameGraphSource(GraphSnapshot Graph, string Name, string? GroupDirectory = null);

public static class LiveGameGraphCompiler
{
    public static byte[] Compile(LiveGameGraphSource source, VfxCompileOptions? options = null,
        ResourceIdentityRenderContext? resourceContext = null)
    {
        var libraries = string.IsNullOrWhiteSpace(source.GroupDirectory)
            ? Array.Empty<GroupAssetLibrary>() : [new GroupAssetLibrary(source.GroupDirectory)];
        // #141: a test instance is not the asset; without the identity the game never swaps it for an override.
        var graph = new GroupCompilationResolver(libraries).Resolve(source.Graph) with { AssetId = null };
        if (SkeletalPoseSchema.ContainsSource(graph))
        {
            throw new NotSupportedException(
                "Live game transfer does not support SOURCE skeletal poses; SOURCE requires Unity or Unreal Spawnable package playback.");
        }
        // Use the SAME package compiler/converter as saved .lfxp, not a bespoke
        // parameter patch or preview payload. Never mutate the source/history.
        var package = SpawnableGroupPackage.Compile(graph, options: options, resourceContext: resourceContext);
        if (package.HasDeferredSignals || package.HasChildDeferredSignals ||
            package.OnStartNodeId is not null || package.OnDestroyNodeId is not null ||
            package.DestroyRoutes.Count != 0 ||
            package.SignalRoutes.Count != 0 || package.GameIoPorts.Count != 0 ||
            !HasPureInstructions(package.ParentBytecode))
        {
            throw new NotSupportedException("UnsupportedBinary: live Restart does not support lifecycle signals, destroy/signal routes, game I/O, or non-pure root curves.");
        }
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        if (bytes.Length > 16 * 1024 * 1024)
        {
            throw new NotSupportedException("UnsupportedBinary: live package exceeds 16 MiB.");
        }
        return bytes;
    }

    // #141 Transfer (tune while playing): the WHOLE asset as an export for the game's engine writes it
    // (Name.<engine>.lfxp: that engine's asset references, its target engine, the asset's identity). The game keeps
    // it as an override of the asset and plays it from the next instance; there is no restart restriction because
    // no running instance is replaced. Child-template-only edits replace the whole package too.
    public static byte[] CompileAssetOverride(LiveGameGraphSource source, string engine,
        EngineProjectIdentity? connectedProject = null)
    {
        if (source.Graph.AssetId is not { } assetId || assetId == Guid.Empty)
            throw new InvalidOperationException("The asset has no identity yet: save it and export it to the game once.");
        var definition = EngineTargets.Find(engine) ?? throw new InvalidDataException($"Unknown game engine '{engine}'.");
        var libraries = string.IsNullOrWhiteSpace(source.GroupDirectory)
            ? Array.Empty<GroupAssetLibrary>() : [new GroupAssetLibrary(source.GroupDirectory)];
        // The resolver rebuilds the root; keep the document state the export reads (as the converter does).
        var graph = new GroupCompilationResolver(libraries).Resolve(source.Graph) with
        {
            ResourceIdentities = source.Graph.ResourceIdentities,
            TargetEngines = source.Graph.TargetEngines,
            SortGroups = source.Graph.SortGroups,
            RenderView = source.Graph.RenderView,
            AssetId = assetId
        };
        if (!EngineTargets.Effective(graph).Contains(definition.Id, StringComparer.Ordinal))
            throw new InvalidDataException($"The effect does not target {definition.DisplayName}; turn it on in Target engines first.");
        var bytes = EnginePackageExport.CompileFor(graph, definition, connectedProject);
        if (bytes.Length > 16 * 1024 * 1024)
            throw new NotSupportedException("The package exceeds the 16 MiB a transfer can carry.");
        return bytes;
    }

    private static bool HasPureInstructions(byte[] bytecode)
    {
        const int headerSize = 16;
        const int instructionSize = 256;
        if (bytecode.Length < headerSize || !bytecode.AsSpan(0, 4).SequenceEqual("LFXB"u8) ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytecode.AsSpan(4)) != LiberaFx.Models.FormatVersions.VfxProgram ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytecode.AsSpan(12)) != instructionSize)
        {
            return false;
        }
        var count = BinaryPrimitives.ReadInt32LittleEndian(bytecode.AsSpan(8));
        if (count < 0 || count > (bytecode.Length - headerSize) / instructionSize)
        {
            return false;
        }
        for (var index = 0; index < count; index++)
        {
            if (bytecode[headerSize + index * instructionSize + 16] is < 1 or > 39)
            {
                return false;
            }
        }
        return true;
    }
}

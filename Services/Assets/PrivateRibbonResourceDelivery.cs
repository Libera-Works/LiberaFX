using System.Security.Cryptography;
using System.Text.Json;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Assets;

// Delivery is not authorization: the receiving project must independently
// approve the portable identity, binding and material contract.
internal static class PrivateRibbonResourceDelivery
{
    internal sealed record Material(EngineProjectIdentity Project, ResourceUse Use, OpaqueBinding Binding);

    internal static Material ResolveRootMaterial(ResourceIdentityResolver resolver, Guid nodeId)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        var uses = resolver.Document.Uses.Where(use => use.NodeId == nodeId &&
            use.Location == "material:0" && ResourceIdentityScope.Equal(use.InstancePath, null)).ToArray();
        if (nodeId == Guid.Empty || uses.Length != 1 || uses[0].ResourceId == Guid.Empty ||
            resolver.Document.ParameterUses.Any(use => use.NodeId == nodeId))
            throw new InvalidDataException("A private Ribbon needs one root material mapping without parameter overrides.");
        var resolution = resolver.ResolveResource(uses[0].ResourceId, "material");
        if (resolution.Status != ResourceResolutionStatus.Resolved || resolution.Binding is null)
            throw new InvalidDataException("The private Ribbon material mapping is unavailable or unsupported.");
        return new(resolver.Project, uses[0], resolution.Binding);
    }

    // Experimental LFRD 17: the material use lives inside the Ribbon's
    // Spawnable template; its instance path is the full container chain from
    // the root down to that template (nested Spawnables included).
    internal static Material ResolveScopedMaterial(ResourceIdentityResolver resolver, Guid nodeId,
        IReadOnlyList<Guid> instancePath)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        ArgumentNullException.ThrowIfNull(instancePath);
        ResourceIdentityScope.Validate(instancePath);
        if (instancePath.Count == 0)
            throw new InvalidDataException("A Spawnable CPU Ribbon material must be inside a Spawnable.");
        var uses = resolver.Document.Uses.Where(use => use.NodeId == nodeId &&
            use.Location == "material:0" && ResourceIdentityScope.Equal(use.InstancePath, instancePath)).ToArray();
        if (nodeId == Guid.Empty || uses.Length != 1 || uses[0].ResourceId == Guid.Empty ||
            resolver.Document.ParameterUses.Any(use => use.NodeId == nodeId))
            throw new InvalidDataException("A Spawnable CPU Ribbon needs one material mapping inside its Spawnable without parameter overrides.");
        var resolution = resolver.ResolveResource(uses[0].ResourceId, "material");
        if (resolution.Status != ResourceResolutionStatus.Resolved || resolution.Binding is null)
            throw new InvalidDataException("The Spawnable CPU Ribbon material mapping is unavailable or unsupported.");
        return new(resolver.Project, uses[0], resolution.Binding);
    }

    internal static byte[] CreateScopedManifest(byte[] package, EngineProjectIdentity project, Guid systemId,
        Guid rendererId, Material material, string materialContract, IReadOnlyList<Guid> instancePath)
    {
        ArgumentNullException.ThrowIfNull(material);
        ArgumentNullException.ThrowIfNull(instancePath);
        ResourceIdentityScope.Validate(instancePath);
        if (instancePath.Count == 0 || material.Use is null ||
            !ResourceIdentityScope.Equal(material.Use.InstancePath, instancePath))
            throw new InvalidDataException("Invalid Spawnable CPU Ribbon resource scope.");
        return CreateManifestCore(package, project, systemId, rendererId, material, materialContract, instancePath);
    }

    internal static byte[] CreateManifest(byte[] package, EngineProjectIdentity project, Guid systemId,
        Guid rendererId, Material material, string materialContract)
    {
        ArgumentNullException.ThrowIfNull(material);
        if (material.Use is null || !ResourceIdentityScope.Equal(material.Use.InstancePath, null))
            throw new InvalidDataException("Invalid private Ribbon resource delivery.");
        return CreateManifestCore(package, project, systemId, rendererId, material, materialContract, Array.Empty<Guid>());
    }

    private static byte[] CreateManifestCore(byte[] package, EngineProjectIdentity project, Guid systemId,
        Guid rendererId, Material material, string materialContract, IReadOnlyList<Guid> instancePath)
    {
        ArgumentNullException.ThrowIfNull(package);
        ArgumentNullException.ThrowIfNull(project);
        ArgumentNullException.ThrowIfNull(material);
        if (package.Length == 0 || project.ProjectId == Guid.Empty || string.IsNullOrWhiteSpace(project.Engine) ||
            material.Project != project || systemId == Guid.Empty || rendererId == Guid.Empty ||
            material.Use is null || material.Binding is null ||
            material.Use.NodeId == Guid.Empty ||
            material.Use.ResourceId == Guid.Empty || material.Use.Location != "material:0" ||
            !ResourceIdentityScope.Equal(material.Use.InstancePath, instancePath) ||
            string.IsNullOrWhiteSpace(material.Binding.Format) || string.IsNullOrWhiteSpace(material.Binding.Value) ||
            string.IsNullOrWhiteSpace(materialContract))
            throw new InvalidDataException("Invalid private Ribbon resource delivery.");
        return JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1,
            project,
            evidence = "caller-supplied-snapshot-not-live",
            packageSha256 = Convert.ToHexString(SHA256.HashData(package)).ToLowerInvariant(),
            materialContract,
            systemId,
            rendererId,
            resources = new[] { new { id = material.Use.ResourceId, kind = "material" } },
            uses = new[]
            {
                new
                {
                    nodeId = material.Use.NodeId, location = material.Use.Location,
                    resourceId = material.Use.ResourceId, kind = "material",
                    binding = material.Binding, instancePath = instancePath.ToArray()
                }
            }
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
    }

    // The final payload is published last. A receiver must still check the
    // manifest digest: two independent filesystem entries cannot be committed atomically.
    internal static void WritePair(string path, string extension, byte[] payload, byte[] manifest)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        ArgumentNullException.ThrowIfNull(payload);
        ArgumentNullException.ThrowIfNull(manifest);
        if (!string.Equals(Path.GetExtension(path), extension, StringComparison.OrdinalIgnoreCase) ||
            payload.Length == 0 || manifest.Length == 0)
            throw new InvalidDataException("Invalid private Ribbon output path or delivery.");
        using (var document = JsonDocument.Parse(manifest))
        {
            var digest = Convert.ToHexString(SHA256.HashData(payload)).ToLowerInvariant();
            if (!document.RootElement.TryGetProperty("packageSha256", out var item) ||
                item.ValueKind != JsonValueKind.String || item.GetString() != digest)
                throw new InvalidDataException("Private Ribbon manifest does not match the delivery.");
        }
        var target = Path.GetFullPath(path);
        var directory = Path.GetDirectoryName(target)
            ?? throw new InvalidDataException("Private Ribbon output needs a directory.");
        var manifestTarget = Path.ChangeExtension(target, ".lfxribbon.json");
        if (File.Exists(target) || File.Exists(manifestTarget))
            throw new IOException("Private Ribbon output or companion manifest already exists.");
        var token = Guid.NewGuid().ToString("N");
        var stagedPayload = Path.Combine(directory, $".ribbon-{token}.payload.partial");
        var stagedManifest = Path.Combine(directory, $".ribbon-{token}.manifest.partial");
        var ownsPayload = false;
        var ownsManifest = false;
        var publishedManifest = false;
        try
        {
            static void Stage(string name, byte[] bytes, ref bool owns)
            {
                using var file = new FileStream(name, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                owns = true;
                file.Write(bytes);
                file.Flush(flushToDisk: true);
            }
            Stage(stagedPayload, payload, ref ownsPayload);
            Stage(stagedManifest, manifest, ref ownsManifest);
            File.Move(stagedManifest, manifestTarget);
            ownsManifest = false;
            publishedManifest = true;
            File.Move(stagedPayload, target);
            ownsPayload = false;
        }
        catch (Exception error)
        {
            var cleanupFailed = false;
            if (publishedManifest)
            {
                try
                {
                    if (File.Exists(manifestTarget) && new FileInfo(manifestTarget).Length == manifest.Length &&
                        File.ReadAllBytes(manifestTarget).AsSpan().SequenceEqual(manifest))
                        File.Delete(manifestTarget);
                    else if (File.Exists(manifestTarget))
                        cleanupFailed = true;
                }
                catch (IOException) { cleanupFailed = true; }
                catch (UnauthorizedAccessException) { cleanupFailed = true; }
            }
            if (ownsPayload)
                try { File.Delete(stagedPayload); } catch (IOException) { cleanupFailed = true; } catch (UnauthorizedAccessException) { cleanupFailed = true; }
            if (ownsManifest)
                try { File.Delete(stagedManifest); } catch (IOException) { cleanupFailed = true; } catch (UnauthorizedAccessException) { cleanupFailed = true; }
            if (cleanupFailed)
                throw new IOException("Private Ribbon delivery failed; staged or companion files may remain and must be inspected.", error);
            throw;
        }
    }
}

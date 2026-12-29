namespace LiberaFx.Models;

/// <summary>
/// Every file, package and binary format written by the tool. Prerelease rule (docs/design/format-versions.md):
/// all formats stay at version 1 until RC and the tool and runtimes only read version 1; there are no
/// old-format readers. The C++ runtime mirrors these values in Core/include/liberafx/engine/Package/LbFormatVersions.h.
/// </summary>
public static class FormatVersions
{
    /// <summary>.lfxproj project JSON.</summary>
    public const int Project = 1;
    /// <summary>.lfxgroup group asset JSON.</summary>
    public const int GroupAsset = 1;
    /// <summary>.lfxsprite / .lfxpoints library asset JSON (docs/design/shared-libraries.md, #215/#227).</summary>
    public const int LibraryAsset = 1;
    /// <summary>Particle topology settings JSON stored on nodes (every feature is allowed in version 1).</summary>
    public const int ParticleTopology = 1;
    /// <summary>Material slot schema JSON stored on render nodes.</summary>
    public const int MaterialSchema = 1;
    /// <summary>Inspector plugin preference JSON.</summary>
    public const int InspectorPreferences = 1;
    /// <summary>Spawnable group package (the "packageVersion" inside LFXP and the JSON package).</summary>
    public const int SpawnablePackage = 1;
    /// <summary>LFXP binary container layout.</summary>
    public const ushort SpawnablePackageBinary = 1;
    /// <summary>VFX program bytecode (LBVM header version).</summary>
    public const ushort VfxProgram = 1;
    /// <summary>CPU particle package payload.</summary>
    public const int CpuParticlePackage = 1;
    /// <summary>GPU particle program metadata JSON (mirrors LiberaFx.Converter.Gpu GpuExportMetadata.CurrentVersion).</summary>
    public const int GpuMetadata = 1;
    /// <summary>LGPK GPU register packet header (mirrors LiberaFx.Converter.Gpu CompiledRegisterKernel.PacketVersion).</summary>
    public const int GpuPacket = 1;
    /// <summary>GPU renderer bindings JSON.</summary>
    public const int GpuRendererBindings = 1;
    /// <summary>GPU executable payload JSON ({"version":…,"programs":[…]}): the compiler's form of an LFGE block; no package has it.</summary>
    public const int GpuExecutablePayload = 1;
    /// <summary>LFGE block: the GPU work of a scope in LFXP, or a .lfxgpu bundle (Editor/Assets/Package/Blocks.json).</summary>
    public const int GpuBlock = 1;
    /// <summary>LFDR block: what a scope of an LFXP draws (Editor/Assets/Package/Blocks.json). The compiler's form is JSON without a version; no package has it.</summary>
    public const int DrawBlock = 1;
    /// <summary>LFBK baked data file (.lfxbake; docs/design/bake.md).</summary>
    public const int BakedData = 1;
    /// <summary>LFRS render target slot block; only Core writes and reads it (docs/design/slot-list-binary.md).</summary>
    public const int TargetSlotBlock = 1;
}

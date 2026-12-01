using System.Buffers.Binary;
using System.Text;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// Test-only conversion of an already validated Unreal diagnostic, not an export or authority.
internal static class CpuRibbonEngineColorFixture
{
    internal static byte[] Create(byte[] source, EngineProjectIdentity sourceProject,
        EngineProjectIdentity target)
    {
        var (format, binding, contract) = target.Engine switch
        {
            "Unity" => ("unity.asset-guid-local-id.v1", "00000000-0000-0000-0000-000000000001:1",
                "unity.cpu-vertex-color-diagnostic-v1"),
            "Godot" => ("godot.res-path.v1", "res://fixture.tres", "godot.cpu-vertex-color-diagnostic-v1"),
            _ => throw new InvalidDataException("Unsupported fixture engine.")
        };
        if (target.ProjectId == Guid.Empty || source.Length < 32)
            throw new InvalidDataException("Invalid fixture target or source.");
        var baseLength = BinaryPrimitives.ReadInt32LittleEndian(source.AsSpan(24, 4));
        if (baseLength < 0 || baseLength > source.Length - 38)
            throw new InvalidDataException("Invalid fixture source length.");
        var sectionOffset = 32 + baseLength;
        var schema = BinaryPrimitives.ReadUInt16LittleEndian(source.AsSpan(sectionOffset + 4, 2));
        var decoded = schema switch
        {
            3 => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(source, sourceProject, "unreal.object-path"),
            5 => ExperimentalCpuRibbonPackage.DeserializeCrossDiagnostic(source, sourceProject, "unreal.object-path"),
            7 => ExperimentalCpuRibbonPackage.DeserializeWidthDiagnostic(source, sourceProject, "unreal.object-path"),
            9 => ExperimentalCpuRibbonPackage.DeserializeWaveDiagnostic(source, sourceProject, "unreal.object-path"),
            11 => ExperimentalCpuRibbonPackage.DeserializeTrailDiagnostic(source, sourceProject, "unreal.object-path"),
            _ => throw new InvalidDataException("Fixture source must be a validated Unreal color diagnostic.")
        };
        var d = decoded.Descriptor;
        using var section = new MemoryStream();
        using (var fields = new BinaryWriter(section, Encoding.UTF8, leaveOpen: true))
        {
            fields.Write("LFRD"u8);
            fields.Write((ushort)(d.TrailSettings is null ? 14 : 15));
            fields.Write((ushort)0);
            fields.Write(d.TrailSettings is null ? 1u : 2u);
            fields.Write((d.Cross ? 1u : 0u) | (d.WidthCurve is null ? 0u : 2u) |
                (d.WidthWave is null ? 0u : 4u));
            foreach (var id in new[] { d.SystemId, d.RendererId, d.MaterialResourceId, target.ProjectId })
                fields.Write(id.ToByteArray(bigEndian: true));
            fields.Write(d.Relation);
            fields.Write(d.WidthScale);
            void Text(string value)
            {
                var bytes = Encoding.UTF8.GetBytes(value);
                fields.Write((uint)bytes.Length);
                fields.Write(bytes);
            }
            Text(target.Engine); Text(format); Text(binding); Text(contract);
            if (d.WidthCurve is { } curve)
            {
                fields.Write((uint)curve.Keys.Count);
                foreach (var key in curve.Keys)
                {
                    fields.Write(key.TimeSeconds); fields.Write(key.Value);
                    fields.Write(key.InSlope); fields.Write(key.OutSlope);
                    fields.Write(key.InWeight); fields.Write(key.OutWeight);
                    fields.Write((uint)key.Interpolation);
                }
            }
            if (d.WidthWave is { } wave)
            {
                fields.Write(wave.Amplitude); fields.Write(wave.DistanceCycles);
                fields.Write(wave.CyclesPerSecond); fields.Write(wave.PhaseCycles);
            }
            if (d.TrailSettings is { } trail)
            {
                fields.Write((uint)trail.MaxParticles); fields.Write((uint)trail.MaxPoints);
                fields.Write(trail.MinDistance);
            }
        }
        var sectionBytes = section.ToArray();
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
        writer.Write(source.AsSpan(0, 8));
        writer.Write((long)(sectionOffset + sectionBytes.Length));
        writer.Write(source.AsSpan(16, 8));
        writer.Write(baseLength);
        writer.Write(source.AsSpan(28, baseLength));
        writer.Write(sectionBytes.Length);
        writer.Write(sectionBytes);
        return output.ToArray();
    }
}

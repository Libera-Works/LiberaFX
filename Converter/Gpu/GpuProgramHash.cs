using System.Security.Cryptography;
using System.Text;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #572: the hash of what a GPU Particle's simulation runs, 64 hex digits. Core calculates it again from the package that it loads
/// (Core/Source/Gpu/LbGpuPayloadProgram.cpp, contentHash) and refuses another one. What is in it and what is not: docs/design/effect-ir.md, section 4.3.
/// </summary>
internal static class GpuProgramHash
{
    public static string Of(uint capacity, int particleStride, IEnumerable<CompiledRegisterKernel> kernels, IReadOnlyList<ResourceMetadata> resources,
        IReadOnlyList<GpuConstraintMetadata>? constraints, bool recordsEvents = false)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream); // little endian
        // Every part has its length or its count in front, so two programs cannot give one row of bytes.
        void Text(string text) { var bytes = Encoding.UTF8.GetBytes(text); writer.Write(bytes.Length); writer.Write(bytes); }
        Text("LiberaFx.GpuProgram.1");
        writer.Write(capacity);
        writer.Write(particleStride);
        foreach (var kernel in kernels.OrderBy(kernel => kernel.Stage))
        {
            var packet = kernel.SerializeLittleEndian(recordsEvents);
            Text(kernel.KernelId);
            writer.Write(packet.Length);
            writer.Write(packet);
            // A packet has only a number for an operator of the project's shaders.
            var operators = GpuOperatorNames.Used(Convert.ToBase64String(packet), kernel.ProjectOperators);
            writer.Write(operators.Count);
            foreach (var item in operators) { writer.Write(item.Op); Text(item.Name); }
        }
        writer.Write(resources.Count);
        foreach (var resource in resources) { Text(resource.Id); Text(resource.Kind.ToString()); }
        writer.Write(constraints?.Count ?? 0);
        foreach (var item in constraints ?? [])
        {
            writer.Write(item.Iterations);
            writer.Write(item.Substeps);
            foreach (var number in new[] { item.Compliance, item.BendCompliance, item.Damping, item.BreakStretch, item.CollideRadius, item.CollideFriction }) writer.Write((float)number);
            writer.Write(item.Shapes.Length);
            foreach (var number in item.Shapes.SelectMany(shape => shape)) writer.Write((float)number);
            foreach (var word in new[] { item.IdOffset, item.PrevOffset, item.LinkOffset, item.RestOffset, item.InvMassOffset, item.RestScaleOffset, item.TensionOffset }) writer.Write(word);
        }
        writer.Flush();
        return Convert.ToHexStringLower(SHA256.HashData(stream.GetBuffer().AsSpan(0, (int)stream.Length)));
    }
}

using System.Numerics;
using LiberaGpu.Core;

// #182 Matrix in GPU kernel graphs: Emitter Matrix / Delta Matrix / the Discontinuity Delta Matrix are Matrix
// uniforms, Decompose Transform and Transform Point / Direction take a Matrix pin, and the compiler lowers matrices
// to four Float4 rows (interpreter opcode 66 for Decompose Transform). The reference port matches the CPU node.
internal static partial class Program
{
    private static void VerifyMatrices()
    {
        // 1. Types: matrices exist only as stage uniforms and Decompose / Transform inputs.
        Check(ParticleAbi.Uniforms["emitterMatrix"] == GpuType.Matrix && !ParticleAbi.Uniforms.ContainsKey("emitterDeltaMatrix") &&
              ParticleAbi.Uniforms["discontinuityDeltaMatrix"] == GpuType.Matrix && !ParticleAbi.Uniforms.ContainsKey("emitterRow0"),
            "The Emitter State Input offers Matrix uniforms, not rows.");
        Check(GpuOperationRegistry.TypesMatch(GpuOp.DecomposeTransform, GpuType.Float3, [GpuType.Matrix]) &&
              GpuOperationRegistry.TypesMatch(GpuOp.DecomposeTransform, GpuType.Float4, [GpuType.Matrix]) &&
              GpuOperationRegistry.TypesMatch(GpuOp.DecomposeTransform, GpuType.Float, [GpuType.Matrix]) &&
              !GpuOperationRegistry.TypesMatch(GpuOp.DecomposeTransform, GpuType.Float3, [GpuType.Float4]),
            "Decompose Transform takes one Matrix.");
        Check(GpuOperationRegistry.TypesMatch(GpuOp.TransformPoint, GpuType.Float3, [GpuType.Matrix, GpuType.Float3]) &&
              !GpuOperationRegistry.TypesMatch(GpuOp.TransformPoint, GpuType.Float3, [GpuType.Float3, GpuType.Matrix]) &&
              !GpuOperationRegistry.TypesMatch(GpuOp.Add, GpuType.Matrix, [GpuType.Matrix, GpuType.Matrix]) &&
              !GpuOperationRegistry.TypesMatch(GpuOp.Lerp, GpuType.Float4, [GpuType.Matrix, GpuType.Float4, GpuType.Float]),
            "Only Decompose and Transform Point / Direction accept Matrix pins.");

        // 2. DSL and lowering: one Matrix in the graph, four rows and opcode 66 in the packet.
        var update = GpuDsl.Compile("""
            @Position = transformPoint(discontinuityDeltaMatrix, @Position);
            @Velocity = transformDirection(emitterMatrix, @Velocity) + decompose("scale", emitterMatrix);
            @Color = decompose("quaternion", discontinuityDeltaMatrix);
            @Rotation = decompose("valid", matrix(1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1));
            """, "update", KernelStage.Update);
        Check(update.Nodes.Count(node => node.Op == GpuOp.DecomposeTransform) == 3 &&
              update.Nodes.Where(node => node.Op == GpuOp.DecomposeTransform).All(node => node.Inputs.Count == 1),
            "The DSL authors Decompose Transform with one Matrix input.");
        var text = GpuDsl.Emit(update).Text;
        var again = GpuDsl.Compile(text, "update", KernelStage.Update);
        Check(text.Contains("decompose(\"quaternion\", ", StringComparison.Ordinal) && text.Contains("transformPoint(", StringComparison.Ordinal) &&
              text.Contains("matrix(1, 0, 0, 5,", StringComparison.Ordinal) &&
              again.Nodes.Select(node => node.Op).Order().SequenceEqual(update.Nodes.Select(node => node.Op).Order()),
            "Decompose, Transform Point and matrix() round-trip through the DSL:\n" + text);
        var program = GpuSamples.CreateEmitter() with { Id = "matrices", Kernels = [GpuSamples.CreateEmitter().Kernels[0], update] };
        Check(GpuCompiler.Validate(program).Count == 0, "A Matrix Update kernel validates.");
        var lowered = GpuCompiler.Lower(program).Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        Check(lowered.Nodes.All(node => node.Type != GpuType.Matrix) && lowered.Nodes.All(node => node.Op is not (GpuOp.TransformPoint or GpuOp.TransformDirection)),
            "Lowering leaves no Matrix value and no Transform op.");
        Check(new[] { "emitterRow0", "emitterRow2", "discontinuityDeltaRow0", "discontinuityDeltaRow3" }
                .All(row => lowered.Nodes.Any(node => node.Op == GpuOp.ReadUniform && node.Uniform == row)),
            "Matrix uniforms lower to their four row uniforms.");
        Check(lowered.Nodes.Where(node => node.Op == GpuOp.DecomposeTransform).All(node => node.Inputs.Count == 4),
            "Decompose Transform lowers to four row inputs.");
        var compiled = GpuCompiler.Compile(program).RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Update);
        Check(compiled.Instructions.Count(instruction => instruction.Opcode == GpuInstructionOpcode.DecomposeTransform) == 3 &&
              compiled.Instructions.Where(instruction => instruction.Opcode == GpuInstructionOpcode.DecomposeTransform)
                  .Select(instruction => instruction.Aux).OrderBy(aux => aux).SequenceEqual([2u, 3u, 4u]),
            "Each Decompose Transform output is opcode 66 with the output in aux.");

        // 3. Validation: bad selectors, Matrix outside its pins and Matrix attributes are rejected.
        KernelGraph Kernel(params GpuNode[] nodes) => new()
        {
            Id = "update", Stage = KernelStage.Update, Nodes = [.. nodes], Writes = [new("w", "Position", nodes[^1].Id)]
        };
        GpuProgram With(KernelGraph kernel) => program with { Kernels = [program.Kernels[0], kernel] };
        var matrix = new GpuNode { Id = "m", Op = GpuOp.ReadUniform, Uniform = "emitterMatrix", Type = GpuType.Matrix };
        Reject(With(Kernel(matrix, new GpuNode { Id = "d", Op = GpuOp.DecomposeTransform, Type = GpuType.Float3, Inputs = ["m"], ComponentIndex = 5 })),
            "DecomposeOutput");
        Reject(With(Kernel(matrix, new GpuNode { Id = "d", Op = GpuOp.DecomposeTransform, Type = GpuType.Float3, Inputs = ["m"], ComponentIndex = 2 })),
            "TypeMismatch");
        Reject(With(Kernel(matrix, new GpuNode { Id = "d", Op = GpuOp.Add, Type = GpuType.Matrix, Inputs = ["m", "m"] })), "TypeMismatch");
        Reject(program with { Attributes = [.. program.Attributes, new("Frame", GpuType.Matrix)] }, "AttributeAbi");
        // An unconnected Matrix pin is the identity: Transform Point leaves the point where it is.
        var identity = Kernel(new GpuNode { Id = "p", Op = GpuOp.ReadAttribute, Attribute = "Position", Type = GpuType.Float3 },
            new GpuNode { Id = "t", Op = GpuOp.TransformPoint, Type = GpuType.Float3, Inputs = ["", "p"] });
        Check(GpuCompiler.Validate(With(identity)).Count == 0, "An unconnected Matrix pin validates (identity).");
        GpuCompiler.Compile(With(identity));

        // 4. The reference port (CPU algorithm): position, Euler degrees, quaternion, scale with the reflection on X.
        var cases = MathReferenceDecompose();
        var rotated = cases[0];
        Near(rotated.Position.X, 1, 1e-6f, "Translation x"); Near(rotated.Position.Y, 2, 1e-6f, "Translation y"); Near(rotated.Position.Z, -3, 1e-6f, "Translation z");
        Near(rotated.RotationDegrees.X, 10, 1e-3f, "Roll"); Near(rotated.RotationDegrees.Y, -20, 1e-3f, "Pitch"); Near(rotated.RotationDegrees.Z, 30, 1e-3f, "Yaw");
        Near(rotated.Scale.X, 2, 1e-5f, "Scale x"); Near(rotated.Scale.Y, 0.5f, 1e-5f, "Scale y"); Near(rotated.Scale.Z, 1.5f, 1e-5f, "Scale z");
        var q = GpuDecompose.QuaternionFromEuler(new(10, -20, 30));
        Check(Vector4.Distance(rotated.Quaternion, q) < 1e-6f && MathF.Abs(q.Length() - 1) < 1e-6f, "The quaternion is the rotation's, unit length.");
        var mirrored = cases[1];
        Check(mirrored.Valid && Vector3.Distance(mirrored.Scale, new(-1, 2, 3)) < 1e-5f && Vector3.Distance(mirrored.RotationDegrees, new(0, 0, 90)) < 1e-3f,
            $"A reflection is a negative X scale ({mirrored.Scale}, {mirrored.RotationDegrees}).");
        Check(cases[2].Valid && MathF.Abs(cases[2].RotationDegrees.Y - 90) < 1e-3f, "A gimbal-lock pitch decomposes.");
        Check(cases[3].Valid && Vector3.Distance(cases[3].Scale, new(0.001f, 0.001f, 0.001f)) < 1e-8f, "A tiny uniform scale decomposes.");
        Check(cases[4] == GpuDecomposed.Failure && cases[4].Output(4) == new Vector4(0, 0, 0, 1) && cases[4].Output(3) == Vector4.Zero,
            "A shear is not TRS: zeros, the identity quaternion and Valid 0.");
        Check(GpuDecompose.Decompose(Vector4.UnitX, Vector4.UnitY, Vector4.UnitZ, new(0, 0, 1, 1)) == GpuDecomposed.Failure,
            "A projective row 3 is not TRS.");
    }

    private static GpuDecomposed[] MathReferenceDecompose() => [.. DecomposeReferenceMatrices()
        .Select(rows => GpuDecompose.Decompose(rows.Row0, rows.Row1, rows.Row2, new(0, 0, 0, 1)))];
}

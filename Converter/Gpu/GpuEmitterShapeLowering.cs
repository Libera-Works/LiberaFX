namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Emitter shapes as existing typed math and Random operations: the Spawn step's shape setting (a step of the converter) and the
/// operators Emitter Box, Sphere and Circle (a lowering handler).
/// The authoring JSON remains intact; generated nodes exist only in the compiled snapshot.
/// </summary>
internal static class GpuEmitterShapeLowering
{
    private const double Tau = Math.PI * 2;

    /// <summary>Moves the Spawn position into the Spawn step's shape, and into the emitter's frame when the program asks for it.</summary>
    public static GpuProgram LowerSpawnShape(GpuProgram program)
    {
        var spawn = program.Flow.SingleOrDefault(flow => flow.Kind == FlowKind.Spawn);
        if (spawn is null || !program.TransformEmitterShape && spawn.SpawnShape is not { Kind: not GpuSpawnShapeKind.Point }) return program;
        var shape = spawn.SpawnShape ?? new GpuSpawnShapeSettings();

        var kernelIndex = program.Kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        if (kernelIndex < 0) return program;
        var kernel = program.Kernels[kernelIndex];
        var writes = kernel.Writes.ToList();
        var b = new GpuKernelBuilder(kernel, "__gpuShape_");
        var seed = Seed(b);
        var offset = shape.Kind switch
        {
            GpuSpawnShapeKind.Point => b.Constant(GpuType.Float3, 0, 0, 0),
            GpuSpawnShapeKind.Box => Box(b, [b.Constant(shape.HalfExtents[0]), b.Constant(shape.HalfExtents[1]), b.Constant(shape.HalfExtents[2])], seed),
            GpuSpawnShapeKind.Sphere => Sphere(b, b.Constant(shape.Radius), seed),
            GpuSpawnShapeKind.Circle => Circle(b, b.Constant(shape.Radius), seed),
            _ => throw new InvalidOperationException("Unsupported emitter shape.")
        };
        var positionWriteIndex = writes.FindIndex(write => write.Attribute == "Position");
        var position = positionWriteIndex >= 0 ? writes[positionWriteIndex].Value : b.Uniform("emitterPosition", GpuType.Float3);
        var positioned = b.Vector(GpuOp.Add, position, offset);
        if (program.TransformEmitterShape)
        {
            var point = b.Add(GpuOp.Compose, GpuType.Float4,
                [b.Component(positioned, 0), b.Component(positioned, 1), b.Component(positioned, 2), b.Constant(1)]);
            string Row(int index) => b.Float(GpuOp.Dot, b.Uniform("emitterRow" + index, GpuType.Float4), point);
            positioned = b.Vector(GpuOp.Compose, Row(0), Row(1), Row(2));
        }
        if (positionWriteIndex >= 0)
            writes[positionWriteIndex] = writes[positionWriteIndex] with { Value = positioned };
        else
            writes.Add(new AttributeWrite(b.Id(), "Position", positioned));

        var kernels = program.Kernels.ToList();
        kernels[kernelIndex] = kernel with { Nodes = b.Nodes, Writes = writes };
        return program with { Kernels = kernels };
    }

    internal sealed class Handler : IGpuLoweringHandler
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            var seed = Seed(kernel);
            foreach (var node in nodes)
            {
                var size = node.Inputs.Count > 0 ? node.Inputs[0] : "";
                // The result keeps its generated id: the authored id would give the instructions another order.
                kernel.Replace(node.Id, node.Op switch
                {
                    GpuOp.EmitterBox => Box(kernel, [kernel.Component(size, 0), kernel.Component(size, 1), kernel.Component(size, 2)], seed),
                    GpuOp.EmitterSphere => Sphere(kernel, size, seed),
                    _ => Circle(kernel, size, seed)
                });
            }
        }
    }

    private static string Seed(GpuKernelBuilder b) =>
        b.Add(new GpuNode { Id = b.Id(), Op = GpuOp.ReadAttribute, Type = GpuType.UInt, Attribute = "Seed" });

    // #213: the particle's Seed with the reserved shape sample and the stream, as the CPU's emitter shapes.
    private static string Random(GpuKernelBuilder b, string seed, int stream)
    {
        var sample = b.Constant(GpuType.UInt, GpuRandom.ShapeSample);
        return b.Float(GpuOp.Random, seed, sample, b.Constant(GpuType.UInt, (uint)stream));
    }

    private static string Box(GpuKernelBuilder b, string[] halfExtents, string seed)
    {
        var coordinates = new string[3];
        for (var axis = 0; axis < 3; axis++)
        {
            var unit = Random(b, seed, axis);
            var doubled = b.Float(GpuOp.Mul, unit, b.Constant(2));
            var centered = b.Float(GpuOp.Sub, doubled, b.Constant(1));
            coordinates[axis] = b.Float(GpuOp.Mul, centered, halfExtents[axis]);
        }
        return b.Vector(GpuOp.Compose, coordinates);
    }

    private static string Sphere(GpuKernelBuilder b, string size, string seed)
    {
        // The CPU's randomSpherePoint: z from stream 0, the angle from stream 1, the radius from stream 2.
        var zSample = Random(b, seed, 0);
        var angleSample = Random(b, seed, 1);
        var radialSample = Random(b, seed, 2);
        var unitRadius = b.Float(GpuOp.Pow, radialSample, b.Constant(1d / 3d));
        var radius = b.Float(GpuOp.Mul, unitRadius, size);
        var z = b.Float(GpuOp.Sub, b.Float(GpuOp.Mul, b.Constant(2), zSample), b.Constant(1));
        var zSquared = b.Float(GpuOp.Mul, z, z);
        var radialSquared = b.Float(GpuOp.Sub, b.Constant(1), zSquared);
        var radial = b.Float(GpuOp.Sqrt, b.Float(GpuOp.Max, radialSquared, b.Constant(0)));
        var angle = b.Float(GpuOp.Mul, angleSample, b.Constant(Tau));
        var cosine = b.Float(GpuOp.Cos, angle);
        var sine = b.Float(GpuOp.Sin, angle);
        var x = b.Float(GpuOp.Mul, cosine, radial);
        var y = b.Float(GpuOp.Mul, sine, radial);
        return b.Vector(GpuOp.Mul, b.Vector(GpuOp.Compose, x, y, z), radius);
    }

    private static string Circle(GpuKernelBuilder b, string size, string seed)
    {
        var angle = b.Float(GpuOp.Mul, Random(b, seed, 0), b.Constant(Tau));
        var x = b.Float(GpuOp.Mul, b.Float(GpuOp.Cos, angle), size);
        var y = b.Float(GpuOp.Mul, b.Float(GpuOp.Sin, angle), size);
        return b.Vector(GpuOp.Compose, x, y, b.Constant(0));
    }
}

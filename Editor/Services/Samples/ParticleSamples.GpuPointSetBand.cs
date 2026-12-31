using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// GpuPointSetBand (docs/site/point-sets.md): GPU particles scattered over a band that waves and turns, and move with it.
//   Attribute Graph: a Plane with a turning Twist, two travelling Waves and Noise is the Point Set "Band", built again every step.
//   GPU Spawn: each particle takes a random place on its surface (@Place). GPU Update: it reads where that place is now.
public static partial class ParticleSamples
{
    public const string PointSetBandName = "GpuPointSetBand";
    public const int PointSetBandColumns = 160, PointSetBandRows = 9, PointSetBandCount = 3600;
    private const string PointSetBandSet = "Band";

    private static GraphSnapshot PointSetBand()
    {
        const int count = PointSetBandCount;
        var root = new Builder();
        root.Add("Comment", "Sample guide", ("width", "float", 760d), ("height", "float", 270d), ("text", "string",
            "GpuPointSetBand · particles that keep their place on a moving band\n" +
            "1. Attribute Graph: the Point Set Band is a Plane with Twist, Wave and Noise. All three have a Speed, so its surface turns and waves.\n" +
            "2. Dots (GPU), Spawn: Sample Point Set (Surface) picks a random place and keeps it in the attribute Location. Of two places, the one nearer the middle is more likely, so the edge is soft.\n" +
            "3. Dots, Update: Read Point Attributes at Location gives where that place is now. The band also turns slowly around X.\n" +
            "1. Attribute Graph：Point Set「Band」は Twist・Wave・Noise を付けた Plane です。3 つとも「速度」があるので、面は回りながら波打ちます。\n" +
            "2. Dots（GPU）の Spawn：Sample Point Set（Surface）が面の上の場所を 1 つランダムに選び、属性 Location に覚えます。2 つの候補のうち帯の中ほどのものが選ばれやすいので、縁はぼやけます。\n" +
            "3. Dots の Update：Location の場所が今ある位置を読みます。帯は X 軸のまわりにもゆっくり回ります。"));
        var material = root.AddProcedural("ProceduralMaterial", "Dot material", PointSetBandDot);

        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration("Place", GpuType.Float4), new AttributeDeclaration("Height", GpuType.Float),
            new AttributeDeclaration("Side", GpuType.Float),
            new AttributeDeclaration("Brightness", GpuType.Float), new AttributeDeclaration("Width", GpuType.Float),
            new AttributeDeclaration("Tint", GpuType.Float)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var (kernels, groups) = BandKernels(options);
        var program = GpuSamples.CreateEmitter(count) with
        {
            Id = "pointSetBand", InitialBurst = count, SpawnRate = 0, Attributes = attributes,
            Kernels = [.. kernels]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var dots = root.AddChild("GpuParticle", "Dots", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, count), .. groups], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.WireGpu(material, dots);
        // The band is 36 m long and turns around X: its waves reach 6.5 m from that axis.
        GpuBounds(root, dots, RendererBounds.Fixed, [0, 0, 0], [19.5, 6.5, 6.5]);

        static float[] Numbers(params float[] values) => [.. values, .. new float[16 - values.Length]];
        var sets = new Builder();
        var band = sets.AddProcedural("ProceduralModel", "Waving band", new ProceduralRecipe
        {
            Shape = 14, Size = [36, 3.3f, 1], SegmentsU = PointSetBandColumns - 1, SegmentsV = PointSetBandRows - 1,
            Modifiers =
            [
                new() { Kind = 0, Axis = 0, Values = Numbers(560, 12) },                                     // Twist along X, 12 degrees a second
                new() { Kind = 3, Axis = 1, Values = Numbers(1.8f, 2.5f, .1f, -.14f) },                      // Wave: up and down
                new() { Kind = 3, Axis = 2, Values = Numbers(1.5f, 1.4f, .2f, .09f) },                       // Wave: near and far
                new() { Kind = 5, Axis = 1, Count = 2, Seed = 5, Values = Numbers(.7f, .22f, 0, .16f, .5f) } // Noise: uneven cloth
            ]
        });
        sets.Wire(band, sets.Add(PointSetTable.OutputKind, "Band set", ("name", "string", PointSetBandSet)), "model", "value");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // A round dot with a soft edge and a wide faint halo: the glow costs no sprites of its own.
    private static readonly ProceduralRecipe PointSetBandDot = AddedLight(
        Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []),
        Pixel(27, 2, 0, [0, 0, 0, 0, 1, 1, 1, 1, .64f, .82f]), Pixel(23, 2, 0, [2.4f]), Pixel(1, 0, 0, [.12f, .12f, .12f, .12f]), Pixel(18, 4, 5, []),
        Pixel(17, 3, 6, []), Pixel(24, 7, 0, []));
}

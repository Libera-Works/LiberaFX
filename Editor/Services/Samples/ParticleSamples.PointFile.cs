using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.PointSets.Files;

namespace LiberaFx.Services.Samples;

// #115 CpuPointFile (docs/site/point-sets.md, Use the points of a file): the cloud Shell.ply, made by Tools/Write-ShellPointFile.py and shipped
// beside the project. One particle for each point rises from a disk on the ground, takes the colour of its point and lands on it.
public static partial class ParticleSamples
{
    public const string PointFileName = "CpuPointFile", PointFileSet = "Shell", PointFileGround = "Ground", PointFileAsset = "Shell.ply";
    public const double PointFileArrivalSeconds = 2.5;

    private static GraphSnapshot PointFile()
    {
        var root = new Builder();
        root.Comment("CpuPointFile · Attribute Graph (Point File → Shell) → Emission (Point Set Count) → Spawn (Target, Color) → Update (Arrive)\n" +
            "Attribute Graph: the Point File card holds the 2,400 points of Shell.ply, with their normals and colours. Emission: Point Set Count makes one particle for each point. Spawn: a particle starts on a disk on the ground; point i of Shell (Index = Particle ID) gives its Target and its colour. Update: Arrive brings it there in 2.5 s. Select the Point File card and press Choose File to use an OBJ or PLY of your own, then check Up, Front and Metres for one unit.\n" +
            "Attribute Graph: Point File カードが Shell.ply の 2,400 点を、法線と色も含めて持っています。Emission: Point Set Count で点の数だけ粒を出します。Spawn: 粒は地面の円盤から始まり、Shell の i 番目の点（Index = Particle ID）から目標と色を受け取ります。Update: Arrive が 2.5 秒で運びます。Point File カードを選び「ファイルを選ぶ」を押すと、自分の OBJ や PLY を使えます。そのあとファイルの上、ファイルの正面、1 単位のメートルを確かめてください。");

        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var id = spawn.Add("CpuParticleId", "Particle ID");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var from = spawn.Add("PointSetSample", "A place on the ground", ("pointSet", "string", PointFileGround), ("domain", "string", "surface"));
        var to = spawn.Add("PointSetSample", "Point i of the shell", ("pointSet", "string", PointFileSet), ("domain", "string", "vertex"));
        spawn.Wire(id, to, "index", "value");
        var fromRead = spawn.Add("PointSetRead", "Ground point");
        var toRead = spawn.Add("PointSetRead", "Shell point");
        spawn.Wire(from, fromRead, "location", "location");
        spawn.Wire(to, toRead, "location", "location");
        var start = spawn.Add("TransformPoint", "Start with the emitter");
        var target = spawn.Add("TransformPoint", "Target with the emitter");
        spawn.Wire(fromRead, start, "point", "Position");
        spawn.Wire(toRead, target, "point", "Position");
        spawn.Wire(emitter, start, "matrix", "matrix");
        spawn.Wire(emitter, target, "matrix", "matrix");
        spawn.Wire(start, spawnOut, "position", "value");
        spawn.Wire(target, spawnOut, "target", "value");
        spawn.Wire(toRead, spawnOut, "color", "Color");
        var life = spawn.Add("Float", "Particle lifetime", ("value", "float", 6d));
        spawn.Wire(life, spawnOut, "life");
        var size = spawn.Add("FloatX2", "Dot diameter", ("value", "vector2", new[] { .05, .05 }));
        spawn.Wire(size, spawnOut, "size");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        var arrive = update.Add("CpuParticleArrive", "Arrive on the shell", ("arrivalTime", "float", PointFileArrivalSeconds),
            ("ease", "enum:74305ac1-91b2-4c33-8d44-00000000013a", 9));
        update.Wire(arrive, updateOut, "position", "position");

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0);
        var initial = emission.ChildGraph!.Nodes.Single(node => node.Name == "Initial Burst");
        var countDefinition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), countDefinition.Kind, "One per point of the file", initial.X - 480, initial.Y + 200,
            countDefinition.PortType, countDefinition.PortCategory, Parameters:
            [new("pointSet", "string", System.Text.Json.JsonSerializer.SerializeToElement(PointFileSet)),
             new("domain", "string", System.Text.Json.JsonSerializer.SerializeToElement("vertex"))]);
        particle.AddChild("ParticleEmission", "Emission", emission.ChildGraph with
        {
            Nodes = [.. emission.ChildGraph.Nodes, count],
            Connections = [.. emission.ChildGraph.Connections, new GraphConnectionSnapshot(count.Id, initial.Id, "value", "value")]
        });
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Dots", ("assetPath", "string", ""), ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", "Shell dust", particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", "Dot texture");
        var procedural = root.Add("ProceduralMaterial", "Dot material", ("blend", "string", "alpha"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");

        var sets = new Builder();
        var file = sets.Add(PointFileCard.NodeKind, "Shell.ply");
        var disk = sets.AddProcedural("ProceduralModel", "Ground disk", new ProceduralRecipe { Shape = 6, Size = [3, .1f, 3], SegmentsU = 32, SegmentsV = 2 });
        foreach (var (source, name) in new[] { (file, PointFileSet), (disk, PointFileGround) })
        {
            var output = sets.Add(PointSetTable.OutputKind, name, ("name", "string", name));
            sets.Wire(source, output, "model", source == file ? "points" : "value");
        }
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph with
        {
            Nodes = [.. sets.Graph.Nodes.Select(node => PointFileCard.Is(node.Kind) ? ShellCard(node) : node)]
        });
        return root.Graph;
    }

    private static GraphNodeSnapshot ShellCard(GraphNodeSnapshot node)
    {
        using var stream = EditorAssets.Open("Samples", Path.GetFileNameWithoutExtension(PointFileAsset), Path.GetExtension(PointFileAsset));
        using var bytes = new MemoryStream();
        stream.CopyTo(bytes);
        var settings = PointFileSettings.Usual(PointFileAsset);
        return PointFileCard.With(PointFileCard.With(node, PointFileAsset, settings), PointFileImport.Import(PointFileAsset, bytes.ToArray(), settings));
    }
}

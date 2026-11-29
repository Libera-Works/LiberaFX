using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

public static class CpuParticleModuleLibrary
{
    public static readonly Guid NormalizeAgeId = Guid.Parse("29000000-0000-4000-8000-000000000009");
    public static readonly Guid DragId = Guid.Parse("29000000-0000-4000-8000-00000000000a");
    public static readonly Guid GravityForceId = Guid.Parse("29000000-0000-4000-8000-00000000000b");
    public static readonly Guid VortexForceId = Guid.Parse("29000000-0000-4000-8000-00000000000c");
    public static readonly Guid RadialVelocityId = Guid.Parse("29000000-0000-4000-8000-00000000000d");

    public static bool TryCreate(Guid id, out GroupAsset asset)
    {
        if (id == NormalizeAgeId)
        {
            asset = new GroupAsset(5, id, "Normalize Age", 1, true, CreateNormalizeAge()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == DragId)
        {
            asset = new GroupAsset(5, id, "Drag", 1, true, CreateDrag()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == GravityForceId)
        {
            asset = new GroupAsset(5, id, "Gravity Force", 1, true, CreateGravityForce()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == VortexForceId)
        {
            asset = new GroupAsset(5, id, "Vortex Force", 1, true, CreateVortexForce()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == RadialVelocityId)
        {
            asset = new GroupAsset(5, id, "Radial Velocity", 1, true, CreateRadialVelocity()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        asset = null!;
        return false;
    }

    private static GraphSnapshot CreateNormalizeAge()
    {
        var b = new Builder("NormalizeAge");
        var age = b.InputFloat("Age", 0d);
        var life = b.InputFloat("Life", 1d);
        var safeLife = b.Node("Max", "Safe Life", ("b", "float", 1e-6));
        b.Connect(life, safeLife, "a");
        var ratio = b.Binary("Divide", age, safeLife, "Age / Life");
        var clamped = b.Node("Clamp", "Clamp 0-1", ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(ratio, clamped, "a");
        b.OutputFloat("Normalized Age", clamped);
        return b.Build();
    }

    private static GraphSnapshot CreateDrag()
    {
        var b = new Builder("Drag");
        var velocity = b.InputVec3("Velocity", new double[] { 0, 0, 0 });
        var drag = b.InputFloat("Drag", 2d);
        var delta = b.InputFloat("Delta", 0d);
        var damping = b.Binary("Multiply", drag, delta, "Drag * Delta");
        var factor = b.Node("Subtract", "1 - Drag * Delta", ("a", "float", 1d));
        b.Connect(damping, factor, "b");
        var clamped = b.Node("Max", "Clamp >= 0", ("b", "float", 0d));
        b.Connect(factor, clamped, "a");
        var scaleVec = b.Unary("ScalarToVector3", clamped, "Scale Vector");
        var outVelocity = b.Binary("MultiplyVector3", velocity, scaleVec, "Damped Velocity");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private static GraphSnapshot CreateGravityForce()
    {
        var b = new Builder("GravityForce");
        var velocity = b.InputVec3("Velocity", new double[] { 0, 0, 0 });
        var gravity = b.InputVec3("Gravity", new double[] { 0, -9.81, 0 });
        var delta = b.InputFloat("Delta", 0d);
        var deltaVec = b.Unary("ScalarToVector3", delta, "Delta Vector");
        var dv = b.Binary("MultiplyVector3", gravity, deltaVec, "Gravity * Delta");
        var outVelocity = b.Binary("AddVector3", velocity, dv, "Velocity + Gravity * Delta");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private static GraphSnapshot CreateVortexForce()
    {
        var b = new Builder("VortexForce");
        var position = b.InputVec3("Position", new double[] { 0, 0, 0 });
        var velocity = b.InputVec3("Velocity", new double[] { 0, 0, 0 });
        var center = b.InputVec3("Center", new double[] { 0, 0, 0 });
        var axis = b.InputVec3("Axis", new double[] { 0, 1, 0 });
        var strength = b.InputFloat("Strength", 3d);
        var delta = b.InputFloat("Delta", 0d);
        var offset = b.Binary("SubtractVector3", position, center, "Position - Center");
        var tangent = b.Binary("CrossVector3", axis, offset, "Tangent");
        var unitTangent = b.Unary("NormalizeVector3", tangent, "Unit Tangent");
        var amount = b.Binary("Multiply", strength, delta, "Strength * Delta");
        var amountVec = b.Unary("ScalarToVector3", amount, "Amount Vector");
        var dv = b.Binary("MultiplyVector3", unitTangent, amountVec, "Vortex Delta Velocity");
        var outVelocity = b.Binary("AddVector3", velocity, dv, "Velocity + Vortex");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private static GraphSnapshot CreateRadialVelocity()
    {
        var b = new Builder("RadialVelocity");
        var position = b.InputVec3("Position", new double[] { 0, 0, 0 });
        var center = b.InputVec3("Center", new double[] { 0, 0, 0 });
        var speed = b.InputFloat("Speed", 3d);
        var direction = b.Binary("SubtractVector3", position, center, "Position - Center");
        var unitDir = b.Unary("NormalizeVector3", direction, "Outward Direction");
        var speedVec = b.Unary("ScalarToVector3", speed, "Speed Vector");
        var outVelocity = b.Binary("MultiplyVector3", unitDir, speedVec, "Radial Velocity");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private sealed class Builder(string scope)
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        private int _x = 80;
        private int _inY = 80;
        private int _outY = 80;

        public Guid InputFloat(string name, double value)
        {
            var id = Node("GroupInputFloat", name, ("value", "float", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 120;
            return id;
        }

        public Guid InputVec3(string name, double[] value)
        {
            var id = Node("GroupInputVector3", name, ("value", "vector3", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 140;
            return id;
        }

        public void OutputFloat(string name, Guid source)
        {
            var id = Node("GroupOutputFloat", name);
            _nodes[^1] = _nodes[^1] with { X = _x + 80, Y = _outY };
            _outY += 120;
            Connect(source, id, null);
        }

        public void OutputVec3(string name, Guid source)
        {
            var id = Node("GroupOutputVector3", name);
            _nodes[^1] = _nodes[^1] with { X = _x + 80, Y = _outY };
            _outY += 120;
            Connect(source, id, null);
        }

        public Guid Node(string kind, string name, params (string Id, string Type, object Value)[] values)
        {
            var def = GraphNodeDefinition.Find(new(kind))!;
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.CpuModule.{scope}.{kind}.{name}")).AsSpan(0, 16), true);
            _nodes.Add(new GraphNodeSnapshot(id, def.Kind, name, _x, 120, def.PortType, def.PortCategory,
                Parameters: values.Select(v => new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value))).ToArray()));
            _x += 220;
            return id;
        }

        public Guid Unary(string kind, Guid a, string name)
        {
            var id = Node(kind, name);
            Connect(a, id, "a");
            return id;
        }

        public Guid Binary(string kind, Guid a, Guid b, string name)
        {
            var id = Node(kind, name);
            Connect(a, id, "a");
            Connect(b, id, "b");
            return id;
        }

        public void Connect(Guid source, Guid target, string? targetPort)
        {
            var sourceNode = _nodes.First(node => node.Id == source);
            var sourcePort = GraphNodeDefinition.Find(sourceNode.Kind)?.OutputPorts?.FirstOrDefault()?.Id;
            _edges.Add(new(source, target, targetPort, sourcePort));
        }

        public GraphSnapshot Build() => new([.. _nodes], [.. _edges]);
    }
}

using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

public static partial class CpuParticleModuleLibrary
{
    public static readonly Guid NormalizeAgeId = Guid.Parse("29000000-0000-4000-8000-000000000009");
    public static readonly Guid DragId = Guid.Parse("29000000-0000-4000-8000-00000000000a");
    public static readonly Guid GravityForceId = Guid.Parse("29000000-0000-4000-8000-00000000000b");
    public static readonly Guid VortexForceId = Guid.Parse("29000000-0000-4000-8000-00000000000c");
    public static readonly Guid RadialVelocityId = Guid.Parse("29000000-0000-4000-8000-00000000000d");
    public static readonly Guid TransformSpawnId = Guid.Parse("29000000-0000-4000-8000-00000000000e");
    public static readonly Guid FollowEmitterId = Guid.Parse("29000000-0000-4000-8000-00000000000f");
    public static readonly Guid SphereLocationId = Guid.Parse("29000000-0000-4000-8000-000000000010");
    public static readonly Guid BoxLocationId = Guid.Parse("29000000-0000-4000-8000-000000000011");
    public static readonly Guid TorusLocationId = Guid.Parse("29000000-0000-4000-8000-000000000012");
    public static readonly Guid ConeLocationId = Guid.Parse("29000000-0000-4000-8000-000000000013");
    public static readonly Guid MeshShellId = Guid.Parse("29000000-0000-4000-8000-000000000014");
    public static readonly Guid WorldCpuParticleId = Guid.Parse("29000000-0000-4000-8000-000000000015");
    public static readonly Guid WorldGpuParticleId = Guid.Parse("29000000-0000-4000-8000-000000000016");
    public static readonly Guid NoiseForceId = Guid.Parse("29000000-0000-4000-8000-000000000017");

    /// <summary>The module as an earlier revision had it; false when there was no such revision.</summary>
    public static bool TryCreateRevision(Guid id, long revision, out GroupAsset asset)
    {
        if (!TryCreate(id, out asset)) return false;
        if (asset.Revision == revision) return true;
        if (id != NoiseForceId || revision != 1) return false;
        asset = asset with { Revision = 1, Graph = CreateNoiseForce(1) };
        return true;
    }

    public static bool TryCreate(Guid id, out GroupAsset asset)
    {
        if (id == NormalizeAgeId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Normalize Age", 1, true, CreateNormalizeAge()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == DragId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Drag", 1, true, CreateDrag()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == GravityForceId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Gravity Force", 1, true, CreateGravityForce()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == NoiseForceId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Noise Force", 2, true, CreateNoiseForce()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == VortexForceId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Vortex Force", 1, true, CreateVortexForce()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == RadialVelocityId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Radial Velocity", 1, true, CreateRadialVelocity()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == TransformSpawnId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Transform Spawn", 1, true, CreateTransformSpawn()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == FollowEmitterId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Follow Emitter", 1, true, CreateFollowEmitter()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == SphereLocationId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Sphere Location", 1, true, CreateSphereLocation()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == BoxLocationId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Box Location", 1, true, CreateBoxLocation()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == TorusLocationId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Torus Location", 1, true, CreateTorusLocation()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == ConeLocationId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Cone Location", 1, true, CreateConeLocation()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == MeshShellId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Mesh Shell", 1, true, CreateMeshShell()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == WorldCpuParticleId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "World CPU Particle", 1, true, CreateWorldCpuParticle()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == WorldGpuParticleId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "World GPU Particle", 1, true, CreateWorldGpuParticle()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        if (id == WaveId)
        {
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, "Wave", 1, true, CreateWave()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        return TryCreateCommon(id, out asset);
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
        var drag = b.InputFloat("Drag", 2d, setting: true);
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
        var gravity = b.InputVec3("Gravity", new double[] { 0, -9.81, 0 }, setting: true);
        var delta = b.InputFloat("Delta", 0d);
        var deltaVec = b.Unary("ScalarToVector3", delta, "Delta Vector");
        var dv = b.Binary("MultiplyVector3", gravity, deltaVec, "Gravity * Delta");
        var outVelocity = b.Binary("AddVector3", velocity, dv, "Velocity + Gravity * Delta");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    // #166: Velocity + CurlNoise(Position * Frequency + Age * Flow Speed, Seed, Octaves, 0.5) * Strength * Delta.
    // Curl noise has an RMS length near 0.5, so Strength is about twice the typical acceleration (m/s^2); the
    // domain flows along the diagonal as the Procedural Field's Noise does. Revision 1 read the node Time, which gave a
    // particle's age until #389.
    private static GraphSnapshot CreateNoiseForce(long revision = 2)
    {
        var b = new Builder("NoiseForce");
        var position = b.InputVec3("Position", new double[] { 0, 0, 0 });
        var velocity = b.InputVec3("Velocity", new double[] { 0, 0, 0 });
        var strength = b.InputFloat("Strength", 2d, setting: true);
        var frequency = b.InputFloat("Frequency", 0.5, setting: true);
        var flow = b.InputFloat("Flow Speed", 0.3, setting: true);
        var octaves = b.InputFloat("Octaves", 3d, setting: true);
        var seed = b.InputFloat("Seed", 0d, setting: true);
        var delta = b.InputFloat("Delta", 0d);
        var frequencyVec = b.Unary("ScalarToVector3", frequency, "Frequency Vector");
        var scaled = b.Binary("MultiplyVector3", position, frequencyVec, "Position * Frequency");
        var age = revision == 1 ? b.Node("Time", "Time") : b.Node("CpuParticleAge", "Particle Age");
        var drift = b.Binary("Multiply", age, flow, revision == 1 ? "Time * Flow Speed" : "Age * Flow Speed");
        var driftVec = b.Unary("ScalarToVector3", drift, "Flow Vector");
        var domain = b.Binary("AddVector3", scaled, driftVec, "Noise Position");
        var curl = b.Node("CurlNoise", "Curl Noise", ("gain", "float", 0.5));
        b.Connect(domain, curl, "position");
        b.Connect(seed, curl, "seed");
        b.Connect(octaves, curl, "octaves");
        var amount = b.Binary("Multiply", strength, delta, "Strength * Delta");
        var amountVec = b.Unary("ScalarToVector3", amount, "Amount Vector");
        var dv = b.Binary("MultiplyVector3", curl, amountVec, "Noise Delta Velocity");
        var outVelocity = b.Binary("AddVector3", velocity, dv, "Velocity + Noise");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private static GraphSnapshot CreateVortexForce()
    {
        var b = new Builder("VortexForce");
        var position = b.InputVec3("Position", new double[] { 0, 0, 0 });
        var velocity = b.InputVec3("Velocity", new double[] { 0, 0, 0 });
        var center = b.InputVec3("Center", new double[] { 0, 0, 0 }, setting: true);
        var axis = b.InputVec3("Axis", new double[] { 0, 1, 0 }, setting: true);
        var strength = b.InputFloat("Strength", 3d, setting: true);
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
        var center = b.InputVec3("Center", new double[] { 0, 0, 0 }, setting: true);
        var speed = b.InputFloat("Speed", 3d, setting: true);
        var direction = b.Binary("SubtractVector3", position, center, "Position - Center");
        var unitDir = b.Unary("NormalizeVector3", direction, "Outward Direction");
        var speedVec = b.Unary("ScalarToVector3", speed, "Speed Vector");
        var outVelocity = b.Binary("MultiplyVector3", unitDir, speedVec, "Radial Velocity");
        b.OutputVec3("Velocity", outVelocity);
        return b.Build();
    }

    private static GraphSnapshot CreateTransformSpawn()
    {
        var b = new Builder("TransformSpawn");
        var localPos = b.InputVec3("Local Position", [0, 0, 0]);
        var localVel = b.InputVec3("Local Velocity", [0, 0, 0]);
        var applyScale = b.InputFloat("Apply Scale", 1.0, setting: true);
        var emitter = b.Node("CpuParticleEmitterInput", "Emitter Input");
        var trMatrix = b.Node("ExtractTRMatrix", "TR Matrix");
        b.Connect(emitter, trMatrix, "matrix", "matrix");
        var posTr = b.Node("TransformPoint", "Transform TR");
        b.Connect(trMatrix, posTr, "matrix", "value");
        b.Connect(localPos, posTr, "point");
        var posFull = b.Node("TransformPoint", "Transform Full");
        b.Connect(emitter, posFull, "matrix", "matrix");
        b.Connect(localPos, posFull, "point");
        var clamped = b.Node("Clamp", "Clamp Scale Weight", ("b", "float", 0d), ("c", "float", 1d));
        b.Connect(applyScale, clamped, "a");
        var wVec = b.Node("ScalarToVector3", "Scale Weight Vector");
        b.Connect(clamped, wVec, "a");
        var diff = b.Binary("SubtractVector3", posFull, posTr, "Scale Offset");
        var scaledDiff = b.Binary("MultiplyVector3", diff, wVec, "Scaled Offset");
        var outPos = b.Binary("AddVector3", posTr, scaledDiff, "World Position");
        var outVel = b.Node("TransformDirection", "World Velocity");
        b.Connect(trMatrix, outVel, "matrix", "value");
        b.Connect(localVel, outVel, "direction");
        b.OutputVec3("Position", outPos);
        b.OutputVec3("Velocity", outVel);
        return b.Build();
    }

    private static GraphSnapshot CreateFollowEmitter()
    {
        var b = new Builder("FollowEmitter");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var weight = b.InputFloat("Follow Weight", 1.0, setting: true);
        var emitter = b.Node("CpuParticleEmitterInput", "Emitter Input");
        var moved = b.Node("TransformPoint", "Apply Delta Matrix");
        b.Connect(emitter, moved, "matrix", "deltaMatrix");
        b.Connect(position, moved, "point");
        var clamped = b.Node("Clamp", "Clamp Follow Weight", ("b", "float", 0d), ("c", "float", 1d));
        b.Connect(weight, clamped, "a");
        var wVec = b.Node("ScalarToVector3", "Weight Vector");
        b.Connect(clamped, wVec, "a");
        var diff = b.Binary("SubtractVector3", moved, position, "Delta Offset");
        var weighted = b.Binary("MultiplyVector3", diff, wVec, "Weighted Offset");
        var outPos = b.Binary("AddVector3", position, weighted, "Followed Position");
        b.OutputVec3("Position", outPos);
        return b.Build();
    }

    private static string? DefaultOutputPort(Builder b, Guid nodeId)
    {
        var node = b.Nodes.Single(n => n.Id == nodeId);
        return GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
    }

    private static Guid Vec3FromScalars(Builder b, Guid x, Guid y, Guid z, string name)
    {
        var v4 = b.Node("ComposeVector4", name + " V4", ("a", "float", 1d));
        b.Connect(x, v4, "r", DefaultOutputPort(b, x));
        b.Connect(y, v4, "g", DefaultOutputPort(b, y));
        b.Connect(z, v4, "b", DefaultOutputPort(b, z));
        var v3 = b.Node("Vector4ToVector3", name);
        b.Connect(v4, v3, "a", "value");
        return v3;
    }

    private static GraphSnapshot CreateSphereLocation()
    {
        var b = new Builder("SphereLocation");
        var radius = b.InputFloat("Radius", 1.0, setting: true);
        var innerRatio = b.InputFloat("Inner Radius Ratio", 0.0, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var dir = b.Node("RandomUnitSphere", "Random Direction", ("sampleIndex", "float", 0d));
        b.Connect(attrs, dir, "seed", "seed");
        var u = b.Node("RandomFloat", "Random Radius Unit", ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, u, "seed", "seed");
        var cbrt = b.Node("Pow", "Volume Distribution", ("b", "float", 1.0 / 3.0));
        b.Connect(u, cbrt, "a", "value");
        var inner = b.Node("Clamp", "Clamp Inner", ("b", "float", 0d), ("c", "float", 1d));
        b.Connect(innerRatio, inner, "a");
        var t = b.Node("Lerp", "Shell Ratio");
        b.Connect(inner, t, "a");
        b.Connect(b.Node("Float", "One", ("value", "float", 1d)), t, "b", null);
        b.Connect(cbrt, t, "c");
        var r = b.Binary("Multiply", t, radius, "Sample Radius");
        var rVec = b.Node("ScalarToVector3", "Radius Vector");
        b.Connect(r, rVec, "a");
        var pos = b.Binary("MultiplyVector3", dir, rVec, "Local Position");
        b.OutputVec3("Position", pos);
        b.OutputVec3("Normal", dir);
        return b.Build();
    }

    private static GraphSnapshot CreateBoxLocation()
    {
        var b = new Builder("BoxLocation");
        var size = b.InputVec3("Size", [1, 1, 1], setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var rx = b.Node("RandomFloat", "Random X", ("sampleIndex", "float", 0d), ("min", "float", -0.5), ("max", "float", 0.5));
        b.Connect(attrs, rx, "seed", "seed");
        var ry = b.Node("RandomFloat", "Random Y", ("sampleIndex", "float", 1d), ("min", "float", -0.5), ("max", "float", 0.5));
        b.Connect(attrs, ry, "seed", "seed");
        var rz = b.Node("RandomFloat", "Random Z", ("sampleIndex", "float", 2d), ("min", "float", -0.5), ("max", "float", 0.5));
        b.Connect(attrs, rz, "seed", "seed");
        var unit = Vec3FromScalars(b, rx, ry, rz, "Unit Box");
        var pos = b.Binary("MultiplyVector3", unit, size, "Local Position");
        var norm = b.Node("NormalizeVector3", "Box Normal");
        b.Connect(pos, norm, "a");
        b.OutputVec3("Position", pos);
        b.OutputVec3("Normal", norm);
        return b.Build();
    }

    private static GraphSnapshot CreateTorusLocation()
    {
        var b = new Builder("TorusLocation");
        var major = b.InputFloat("Major Radius", 1.0, setting: true);
        var minor = b.InputFloat("Minor Radius", 0.25, setting: true);
        var innerRatio = b.InputFloat("Inner Ratio", 0.0, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var theta = b.Node("RandomFloat", "Ring Angle", ("sampleIndex", "float", 0d), ("min", "float", 0d), ("max", "float", Math.PI * 2));
        b.Connect(attrs, theta, "seed", "seed");
        var phi = b.Node("RandomFloat", "Tube Angle", ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", Math.PI * 2));
        b.Connect(attrs, phi, "seed", "seed");
        var u = b.Node("RandomFloat", "Tube Radial", ("sampleIndex", "float", 2d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, u, "seed", "seed");
        var sqrtU = b.Unary("Sqrt", u, "Tube Sqrt");
        var inner = b.Node("Clamp", "Clamp Inner", ("b", "float", 0d), ("c", "float", 1d));
        b.Connect(innerRatio, inner, "a");
        var ratio = b.Node("Lerp", "Tube Ratio");
        b.Connect(inner, ratio, "a");
        b.Connect(b.Node("Float", "One", ("value", "float", 1d)), ratio, "b", null);
        b.Connect(sqrtU, ratio, "c");
        var rTube = b.Binary("Multiply", ratio, minor, "Tube Radius");
        var cosPhi = b.Unary("Cos", phi, "Cos Phi");
        var sinPhi = b.Unary("Sin", phi, "Sin Phi");
        var cosTheta = b.Unary("Cos", theta, "Cos Theta");
        var sinTheta = b.Unary("Sin", theta, "Sin Theta");
        var ringR = b.Binary("Add", major, b.Binary("Multiply", rTube, cosPhi, "Tube Cos"), "Ring Radius");
        var x = b.Binary("Multiply", ringR, cosTheta, "X");
        var z = b.Binary("Multiply", ringR, sinTheta, "Z");
        var y = b.Binary("Multiply", rTube, sinPhi, "Y");
        var pos = Vec3FromScalars(b, x, y, z, "Local Position");
        var nx = b.Binary("Multiply", cosPhi, cosTheta, "NX");
        var nz = b.Binary("Multiply", cosPhi, sinTheta, "NZ");
        var norm = Vec3FromScalars(b, nx, sinPhi, nz, "Local Normal");
        b.OutputVec3("Position", pos);
        b.OutputVec3("Normal", norm);
        return b.Build();
    }

    private static GraphSnapshot CreateConeLocation()
    {
        var b = new Builder("ConeLocation");
        var angleDeg = b.InputFloat("Angle (deg)", 25.0, setting: true);
        var length = b.InputFloat("Length", 2.0, setting: true);
        var innerRatio = b.InputFloat("Inner Ratio", 0.0, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var uLen = b.Node("RandomFloat", "Height Rand", ("sampleIndex", "float", 0d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, uLen, "seed", "seed");
        var tLen = b.Node("Pow", "Cone Height Ratio", ("b", "float", 1.0 / 3.0));
        b.Connect(uLen, tLen, "a", "value");
        var h = b.Binary("Multiply", tLen, length, "Height");
        var theta = b.Node("RandomFloat", "Azimuth", ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", Math.PI * 2));
        b.Connect(attrs, theta, "seed", "seed");
        var uRad = b.Node("RandomFloat", "Radial Rand", ("sampleIndex", "float", 2d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, uRad, "seed", "seed");
        var sqrtRad = b.Unary("Sqrt", uRad, "Radial Sqrt");
        var inner = b.Node("Clamp", "Clamp Inner", ("b", "float", 0d), ("c", "float", 1d));
        b.Connect(innerRatio, inner, "a");
        var rShell = b.Node("Lerp", "Shell Ratio");
        b.Connect(inner, rShell, "a");
        b.Connect(b.Node("Float", "One", ("value", "float", 1d)), rShell, "b", null);
        b.Connect(sqrtRad, rShell, "c");
        var degToRad = b.Node("Float", "DegToRad", ("value", "float", Math.PI / 180.0));
        var radAngle = b.Node("Multiply", "Angle Rad");
        b.Connect(angleDeg, radAngle, "a");
        b.Connect(degToRad, radAngle, "b", null);
        var sinA = b.Unary("Sin", radAngle, "Sin Angle");
        var cosA = b.Node("Max", "Safe Cos", ("b", "float", 0.001));
        b.Connect(b.Unary("Cos", radAngle, "Cos Angle"), cosA, "a");
        var tanA = b.Binary("Divide", sinA, cosA, "Tan Angle");
        var rad = b.Binary("Multiply", b.Binary("Multiply", h, tanA, "Cone Radius"), rShell, "Sample Radius");
        var x = b.Binary("Multiply", rad, b.Unary("Cos", theta, "Cos Theta"), "X");
        var z = b.Binary("Multiply", rad, b.Unary("Sin", theta, "Sin Theta"), "Z");
        var pos = Vec3FromScalars(b, x, h, z, "Local Position");
        var dir = b.Node("NormalizeVector3", "Cone Direction");
        b.Connect(pos, dir, "a");
        b.OutputVec3("Position", pos);
        b.OutputVec3("Direction", dir);
        return b.Build();
    }

    private static GraphSnapshot CreateMeshShell()
    {
        var b = new Builder("MeshShell");
        var surfPos = b.InputVec3("Surface Position", [0, 0, 0]);
        var surfNorm = b.InputVec3("Surface Normal", [0, 1, 0]);
        var thickMin = b.InputFloat("Thickness Min", -0.1, setting: true);
        var thickMax = b.InputFloat("Thickness Max", 0.0, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var t = b.Node("RandomFloat", "Shell Rand", ("sampleIndex", "float", 0d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, t, "seed", "seed");
        var offset = b.Node("Lerp", "Thickness Offset");
        b.Connect(thickMin, offset, "a");
        b.Connect(thickMax, offset, "b");
        b.Connect(t, offset, "c");
        var offVec = b.Node("ScalarToVector3", "Offset Vector");
        b.Connect(offset, offVec, "a");
        var delta = b.Binary("MultiplyVector3", surfNorm, offVec, "Normal Offset");
        var outPos = b.Binary("AddVector3", surfPos, delta, "Shell Position");
        b.OutputVec3("Position", outPos);
        return b.Build();
    }

    private static GraphSnapshot CreateWorldCpuParticle() => CreateWorldParticle(isGpu: false);

    private static GraphSnapshot CreateWorldGpuParticle() => CreateWorldParticle(isGpu: true);

    private static GraphSnapshot CreateWorldParticle(bool isGpu)
    {
        var scope = isGpu ? "WorldGpuParticle" : "WorldCpuParticle";
        static Guid DeterministicId(string key) =>
            new(SHA256.HashData(Encoding.UTF8.GetBytes(key)).AsSpan(0, 16), true);

        var inputDef = GraphNodeDefinition.Find(new("GroupInputMatrix"))!;
        var identityDef = GraphNodeDefinition.Find(new("MatrixCompose"))!;
        var particleDef = GraphNodeDefinition.Find(new(isGpu ? "GpuParticle" : "CpuParticle"))!;

        var inputId = DeterministicId($"LiberaFx.CpuModule.{scope}.EmitterMatrix");
        var identityId = DeterministicId($"LiberaFx.CpuModule.{scope}.IdentityMatrix");
        var particleId = DeterministicId($"LiberaFx.CpuModule.{scope}.{particleDef.Kind.Value}");

        var inputNode = new GraphNodeSnapshot(inputId, inputDef.Kind, "Emitter Matrix", 40, 80,
            inputDef.PortType, inputDef.PortCategory);
        var identityNode = new GraphNodeSnapshot(identityId, identityDef.Kind, "World Space (Identity)", 40, 240,
            identityDef.PortType, identityDef.PortCategory);
        var gpuBaseNode = new GraphNodeSnapshot(particleId, particleDef.Kind, "GPU Particle", 360, 120,
            particleDef.PortType, particleDef.PortCategory);
        var particleNode = isGpu
            ? gpuBaseNode with
            {
                Parameters =
                [
                    new NodeParameterSnapshot(
                        Gpu.GpuParticleEditorService.ParameterId,
                        "gpuState",
                        JsonSerializer.SerializeToElement(
                            Gpu.GpuParticleEditorService.ReadState(gpuBaseNode),
                            Gpu.GpuParticleEditorService.Json))
                ]
            }
            : new GraphNodeSnapshot(particleId, particleDef.Kind, "CPU Particle", 360, 120,
                particleDef.PortType, particleDef.PortCategory,
                ChildGraph: CpuParticleSchema.CreateChild(particleDef.Kind));

        return Project.SnapshotLayout.ArrangeAll(new GraphSnapshot(
            [inputNode, identityNode, particleNode],
            [
                new GraphConnectionSnapshot(inputId, particleId, "emitterMatrix",
                    inputDef.OutputPorts?.FirstOrDefault()?.Id),
                new GraphConnectionSnapshot(identityId, particleId, "drawMatrix", "value")
            ]));
    }

    private sealed class Builder(string scope)
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        public IReadOnlyList<GraphNodeSnapshot> Nodes => _nodes;
        private readonly List<GraphConnectionSnapshot> _edges = [];
        private int _x = 80;
        private int _inY = 80;
        private int _outY = 80;

        // From here on, new nodes belong to this block (#358). A name used before goes on with that block.
        public void Block(string title, string text = "") => _blocks.Begin(title, text);
        private readonly Project.GraphBlocks _blocks = new(name =>
            new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.CpuModule.{scope}.Blocks.{name}")).AsSpan(0, 16), true));

        public Guid InputFloat(string name, double value, bool setting = false)
        {
            var id = Node("GroupInputFloat", name, ("value", "float", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 120;
            if (setting) ExposeSetting(id, name);
            return id;
        }

        public Guid InputVec3(string name, double[] value, bool setting = false)
        {
            var id = Node("GroupInputVector3", name, ("value", "vector3", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 140;
            if (setting) ExposeSetting(id, name);
            return id;
        }

        /// <summary>A choice that is set on each use and has no pin.</summary>
        public Guid Setting(string name, Guid enumType)
        {
            var id = Node(GraphEnumBranchSchema.ValueKind(enumType), name, ("value", GraphEnumBranchSchema.EnumPortType(enumType), 0));
            ExposeSetting(id, name);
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
            _nodes.Add(RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, def.Kind, name, _x, 120, def.PortType, def.PortCategory,
                Parameters: values.Select(v => new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value))).ToArray())));
            _blocks.Take(id);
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

        public void Connect(Guid source, Guid target, string? targetPort, string? sourcePortOverride = null)
        {
            var sourceNode = _nodes.First(node => node.Id == source);
            var sourcePort = sourcePortOverride ?? GraphNodeDefinition.Find(sourceNode.Kind)?.OutputPorts?.FirstOrDefault()?.Id;
            _edges.Add(new(source, target, targetPort, sourcePort));
        }

        private readonly List<GroupExposedItem> _exposed = [];

        public Guid InputVec2(string name, double[] value, bool setting = false)
        {
            var id = Node("GroupInputVector2", name, ("value", "vector2", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 140;
            if (setting) ExposeSetting(id, name);
            return id;
        }

        public Guid InputColor(string name, double[] value, bool setting = false)
        {
            var id = Node("GroupInputColor", name, ("value", "color", value));
            _nodes[^1] = _nodes[^1] with { X = 40, Y = _inY };
            _inY += 140;
            if (setting) ExposeSetting(id, name);
            return id;
        }

        public void OutputVec2(string name, Guid source)
        {
            var id = Node("GroupOutputVector2", name);
            _nodes[^1] = _nodes[^1] with { X = _x + 80, Y = _outY };
            _outY += 120;
            Connect(source, id, null);
        }

        public void OutputColor(string name, Guid source)
        {
            var id = Node("GroupOutputColor", name);
            _nodes[^1] = _nodes[^1] with { X = _x + 80, Y = _outY };
            _outY += 120;
            Connect(source, id, null);
        }

        // #170: a module setting (not a particle value) is an exposed parameter, so an instance of the locked module
        // sets it in the Inspector (Group instance values) without wiring a constant.
        private void ExposeSetting(Guid node, string name)
        {
            var item = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.CpuModule.{scope}.Setting.{name}")).AsSpan(0, 16), true);
            _exposed.Add(new GroupExposedItem(item, name, "", "Settings", _exposed.Count, "parameter", [new GroupExposedTarget(node, "value")]));
        }

        // A Float F-Curve exposed on the module as a curve parameter (#170): editable on the group instance.
        public Guid ExposedCurve(Guid itemId, string name, string description, params (double Time, double Value)[] keys)
        {
            var id = Node("FloatFCurve", name);
            var curveKeys = keys.Select((key, index) => new FCurveKey(
                new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.CpuModule.{scope}.{name}.key{index}")).AsSpan(0, 16), true),
                key.Time, key.Value, 0, 0, CurveInterpolation.Linear)).ToArray();
            _nodes[^1] = _nodes[^1] with { Curve = new FCurveSnapshot(curveKeys) };
            _exposed.Add(new GroupExposedItem(itemId, name, description, "Curve", _exposed.Count, "curve", [new GroupExposedTarget(id, null)]));
            return id;
        }

        public GraphSnapshot Build() => _blocks.Build(_nodes, _edges) with { ExposedItems = _exposed.Count == 0 ? null : [.. _exposed] };
    }
}

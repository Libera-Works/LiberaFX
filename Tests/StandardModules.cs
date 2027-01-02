using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

/// <summary>The bundled modules that tests name (Editor/Assets/Modules, with manifest.json), the exposed items and types of some.</summary>
internal static class StandardModules
{
    public static readonly Guid NormalizeAgeId = new("29000000-0000-4000-8000-000000000009");
    public static readonly Guid DragId = new("29000000-0000-4000-8000-00000000000a");
    public static readonly Guid GravityForceId = new("29000000-0000-4000-8000-00000000000b");
    public static readonly Guid VortexForceId = new("29000000-0000-4000-8000-00000000000c");
    public static readonly Guid RadialVelocityId = new("29000000-0000-4000-8000-00000000000d");
    public static readonly Guid TransformSpawnId = new("29000000-0000-4000-8000-00000000000e");
    public static readonly Guid FollowEmitterId = new("29000000-0000-4000-8000-00000000000f");
    public static readonly Guid SphereLocationId = new("29000000-0000-4000-8000-000000000010");
    public static readonly Guid BoxLocationId = new("29000000-0000-4000-8000-000000000011");
    public static readonly Guid TorusLocationId = new("29000000-0000-4000-8000-000000000012");
    public static readonly Guid ConeLocationId = new("29000000-0000-4000-8000-000000000013");
    public static readonly Guid MeshShellId = new("29000000-0000-4000-8000-000000000014");
    public static readonly Guid WorldCpuParticleId = new("29000000-0000-4000-8000-000000000015");
    public static readonly Guid WorldGpuParticleId = new("29000000-0000-4000-8000-000000000016");
    public static readonly Guid NoiseForceId = new("29000000-0000-4000-8000-000000000017");
    public static readonly Guid InitializeParticleId = new("29000000-0000-4000-8000-000000000018");
    public static readonly Guid AddVelocityId = new("29000000-0000-4000-8000-000000000019");
    public static readonly Guid AddVelocityFromPointId = new("29000000-0000-4000-8000-00000000001a");
    public static readonly Guid SizeOverLifeId = new("29000000-0000-4000-8000-00000000001b");
    public static readonly Guid ColorOverLifeId = new("29000000-0000-4000-8000-00000000001c");
    public static readonly Guid AlphaOverLifeId = new("29000000-0000-4000-8000-00000000001d");
    public static readonly Guid VelocityOverLifeId = new("29000000-0000-4000-8000-00000000001e");
    public static readonly Guid RotationOverLifeId = new("29000000-0000-4000-8000-00000000001f");
    public static readonly Guid RotationRateId = new("29000000-0000-4000-8000-000000000020");
    public static readonly Guid SizeBySpeedId = new("29000000-0000-4000-8000-000000000021");
    public static readonly Guid ColorBySpeedId = new("29000000-0000-4000-8000-000000000022");
    public static readonly Guid LimitVelocityId = new("29000000-0000-4000-8000-000000000023");
    public static readonly Guid InheritVelocityId = new("29000000-0000-4000-8000-000000000024");
    public static readonly Guid SpawnPerUnitDistanceId = new("29000000-0000-4000-8000-000000000025");
    public static readonly Guid PointAttractionForceId = new("29000000-0000-4000-8000-000000000026");
    public static readonly Guid KillInSphereId = new("29000000-0000-4000-8000-000000000027");
    public static readonly Guid KillInBoxId = new("29000000-0000-4000-8000-000000000028");
    public static readonly Guid CameraOffsetId = new("29000000-0000-4000-8000-000000000029");
    public static readonly Guid OneByOneId = new("29000000-0000-4000-8000-00000000002b");
    public static readonly Guid EndInWaterId = new("29000000-0000-4000-8000-00000000002c");
    public static readonly Guid StayOnWaterId = new("39900000-0000-4000-8000-000000000001");
    public static readonly Guid KeepHeightId = new("29000000-0000-4000-8000-00000000002d");
    public static readonly Guid FadeByDistanceId = new("29000000-0000-4000-8000-00000000002e");
    public static readonly Guid TwinkleId = new("29000000-0000-4000-8000-00000000002f");
    public static readonly Guid FlatOnGroundId = new("29000000-0000-4000-8000-000000000030");
    public static readonly Guid StretchBySpeedId = new("29000000-0000-4000-8000-000000000031");
    public static readonly Guid ModelLookAtId = new("29000000-0000-4000-8000-000000000032");
    public static readonly Guid WaveId = new("29000000-0000-4000-8000-00000000002a");
    public static readonly Guid BillboardId = new("b17b0000-0000-4000-8000-000000000004");
    public static readonly Guid SnowCrystalId = new("54200000-0000-4000-8000-000000000001");
    public static readonly Guid SnowCrystalLookId = new("54200000-0000-4000-8000-000000000002");
    public static readonly Guid ToonShadingId = new("34600000-0000-4000-8000-000000000001");

    /// <summary>The enum WaveShape (Editor/Assets/Enums/WaveShape.json): Sine, Triangle, Square, Saw.</summary>
    public static readonly Guid WaveShapeType = new("e9778c40-209b-4ce8-918d-35c000000160");

    /// <summary>Exposed items: the curves of Size, Color and Alpha over Life, and the colors of Color over Life.</summary>
    public static readonly Guid SizeCurveItemId = new("291bffff-0000-4000-8000-000000000001");
    public static readonly Guid ColorAlphaCurveItemId = new("291cffff-0000-4000-8000-000000000001");
    public static readonly Guid ColorKeysItemId = new("291cffff-0000-4000-8000-000000000002");
    public static readonly Guid ColorBetweenItemId = new("291cffff-0000-4000-8000-000000000003");
    public static readonly Guid AlphaCurveItemId = new("291dffff-0000-4000-8000-000000000001");

    /// <summary>The modules of #170.</summary>
    public static readonly IReadOnlyList<Guid> Common =
    [
        InitializeParticleId, AddVelocityId, AddVelocityFromPointId, SizeOverLifeId, ColorOverLifeId, AlphaOverLifeId, VelocityOverLifeId,
        RotationOverLifeId, RotationRateId, SizeBySpeedId, ColorBySpeedId, LimitVelocityId, InheritVelocityId, SpawnPerUnitDistanceId,
        PointAttractionForceId, KillInSphereId, KillInBoxId, CameraOffsetId, OneByOneId, EndInWaterId, FlatOnGroundId, StretchBySpeedId,
        ModelLookAtId, KeepHeightId, FadeByDistanceId, TwinkleId, StayOnWaterId
    ];

    public static GroupAsset Load(Guid id) => new StandardGroupAssetLibrary().Load(id);

    /// <summary>A use of a module, with values of its own by name.</summary>
    public static StandardModuleInstance Place(Guid id, string? name, params (string Setting, object Value)[] settings) =>
        StandardModuleInstance.Create(Load(id), Guid.NewGuid(), name, 0, 0, settings);
}

namespace LiberaFx.Models.Graph;

public static class CpuParticleNodeCatalog
{
    public static Dictionary<Guid, string> WithBuiltInIds(Dictionary<Guid, string> ids)
    {
        var entries = new (string Suffix, string Name)[]
        {
            ("001", "CpuParticle"), ("002", "CpuParticleSpawn"), ("003", "CpuParticleUpdate"),
            ("004", "CpuParticleSpriteDraw"), ("005", "CpuParticleStageEvent"),
            ("080", "CpuParticleModelDraw"), ("081", "CpuParticleMetaballRenderer"), ("082", "CpuParticleDecalRenderer"),
            ("083", "CpuParticleLightRenderer"), ("085", "CpuParticleRadialBlurRenderer"),
            ("0e0", "CpuParticleSetMaterial"), // 0e1 to 0e3 were its vector types: the numbers are not given to another node.
            ("010", "CpuParticlePosition"), ("011", "CpuParticleVelocity"), ("012", "CpuParticleColor"),
            ("013", "CpuParticleSize"), ("014", "CpuParticleLife"), ("015", "CpuParticleAge"),
            ("016", "CpuParticleId"), ("017", "CpuParticleSeed"),
            ("018", "CpuParticleStepDelta"), ("019", "CpuParticleCustomRead"),
            ("01a", "CpuParticleReadByIdScalar"), ("01b", "CpuParticleReadByIdVec2"),
            ("01c", "CpuParticleReadByIdVec3"), ("01d", "CpuParticleReadByIdColor"),
            ("020", "CpuParticleSetPosition"), ("021", "CpuParticleSetVelocity"),
            ("022", "CpuParticleSetColor"), ("023", "CpuParticleSetSize"), ("024", "CpuParticleSetLife"),
            ("025", "CpuParticleMove"), ("026", "CpuParticleSetAge"), ("027", "CpuParticleCustomWrite"),
            // #359: the cards that name an attribute; the two numbered ones above are what they lower to.
            ("0f0", "CpuParticleReadAttribute"), ("0f1", "CpuParticleSetAttribute"),
            ("028", "CpuParticleEmitEvent"), ("029", "CpuParticleSpawnIndex"),
            ("030", "CpuParticleInputFloat"), ("031", "CpuParticleOutputFloat"),
            ("032", "CpuParticleInputVector3"), ("033", "CpuParticleOutputVector3"),
            ("034", "CpuParticleInputVector4"), ("035", "CpuParticleOutputVector4"),
            ("036", "CpuParticleInputSignal"), ("037", "CpuParticleOutputSignal"),
            ("038", "CpuParticleInputBool"), ("039", "CpuParticleOutputBool"),
            ("040", "EmitterRate"), // 041 was the Emitter Burst: the number is not given to another node.
            // The formulas that Emit from Shape lowers to for a bare Box, Sphere and Circle (#192).
            ("042", "CpuParticleEmitterRuntimeBox"),
            ("043", "CpuParticleEmitterRuntimeSphere"), ("044", "CpuParticleEmitterRuntimeCircle"),
            ("050", "CpuParticleAttributesInput"), ("051", "CpuParticleAttributesOutput"),
            ("052", "CpuParticleReadById"), ("053", "CpuParticleIntegrateMotion"),
            ("054", "CpuParticleEmitterInput"),
            // 05b was the CPU Particle Burst (now the Emission stage): the number is not given to another node.
            ("05c", "CpuParticleEmitterRuntimeDeltaRow0"), ("05d", "CpuParticleEmitterRuntimeDeltaRow1"), // what Delta Matrix lowers to
            ("05e", "CpuParticleEmitterRuntimeDeltaRow2"), ("05f", "CpuParticleEmitterRuntimeDeltaRow3"),
            ("060", "CpuParticleDeltaPosition"),
            ("063", "CpuParticleInputMaterial"), ("073", "CpuParticleInputModel"),
            ("066", "CpuParticleNeighbors"), ("067", "CpuParticleNeighborScalar"), ("068", "CpuParticleNeighborVec3"), ("069", "CpuParticleNeighborBool"), ("06a", "CpuParticleReadByIdBool"),
            ("06b", "CpuParticlePathScalar"), ("06c", "CpuParticlePathBool"), ("06d", "CpuParticlePathPosition"),
            
            // Point Sets: the nodes a user places, then the runtime nodes they lower to.
            ("0a0", "PointSetSample"), ("0a1", "PointSetRead"), ("0a2", "PointSetInfo"),
            ("0a3", "PointSetCurveSample"), ("0a4", "PointSetCurveFollow"), ("0a5", "PointSetReadAttribute"),
            ("0a6", "EmitFromShape"),
            ("090", "CpuParticlePointSetRuntimeSample"), ("092", "CpuParticlePointSetRuntimeRead2"),
            ("093", "CpuParticlePointSetRuntimeRead3"), ("094", "CpuParticlePointSetRuntimeRead4"),
            ("095", "CpuParticlePointSetRuntimeReadColor"), ("096", "CpuParticlePointSetRuntimeCount"),
            ("097", "CpuParticleLocationRuntimeRead"), ("098", "CpuParticleLocationRuntimeWrite"),
            ("099", "CpuParticlePointSetRuntimeCurveLocation"), ("09a", "CpuParticlePointSetRuntimeRead1"),
            ("09b", "CpuParticlePointSetRuntimeCurveNumberLocation"),
            ("070", "CpuParticleWorldFieldScalar"), ("071", "CpuParticleWorldField"), ("072", "CpuParticleWorldFieldVec3"),
            ("075", "CpuParticleWorldFieldColor"), // the next three: the same at a place that the graph gives (#562)
            ("077", "CpuParticleWorldFieldScalarAt"), ("078", "CpuParticleWorldFieldVec3At"), ("079", "CpuParticleWorldFieldColorAt"),
            // #175 Collide Scene Depth: a Collision node that reads the engine's scene depth (CPU particle op 0x76).
            ("076", "CollideSceneDepth"),
            // Particle Goal (#99, docs/design/particle-goal.md): compile-time nodes lowered to math and custom channels.
            ("0b0", "CpuParticleSpring"), ("0b1", "CpuParticleArrive"),
            // Constraint System (#108, docs/design/constraints.md): the cards of a particle's Constraint.
            ("0c0", "CpuParticleConstraintSolver"), ("0c3", "CpuParticleConstraintShape")
        };
        foreach (var (suffix, name) in entries)
        {
            ids.Add(Guid.Parse("7c7e1000-2521-4bdb-b8a0-210000000" + suffix), name);
        }
        return ids;
    }
}

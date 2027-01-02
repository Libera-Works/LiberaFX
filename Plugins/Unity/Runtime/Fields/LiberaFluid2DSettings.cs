using System;

namespace LiberaFx.Unity
{
    // A cell-force graph node (liberafx/engine/Fields/LbFluid2D.h Fluid2DForceNode); inputs are 1-based earlier nodes, 0 = none.
    internal sealed class LiberaFluid2DForceNode
    {
        internal int kind;
        internal float x, y, strength = 1, frequency = 1, roughness = .5f, animationSpeed;
        internal int seed, octaves = 3;
        internal int inputA, inputB;
        internal uint eachPlay;
    }
    /// <summary>Statistics for the most recent simulation call.</summary>
    public struct LiberaFluid2DFrameStats
    {
        public int Substeps { get; internal set; }
        public double DiscardedDelta { get; internal set; }
    }

    // Fluid 2D settings (liberafx/engine/Fields/LbFluid2D.h Fluid2DSettings) as Core read and checked them
    // (libera_gpu_payload_fluid2d_settings). Core plans and steps them (Native(), Fields.h).
    internal sealed class LiberaFluid2DSettings
    {
        public int version = 1, width, height, pressureIterations, maximumSubsteps;
        public float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation;
        public bool sourceEnabled;
        public bool sourceSetsSpeed = true;
        public float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy;
        public float colorR, colorG, colorB, colorA;
        public float vorticity;
        // How much of the camera's exposure is taken out again (docs/design/fluid-3d.md §5.3):
        // the draw's shader takes out URP's Post Exposure (_LiberaExposure).
        public float exposureCompensation;
        // As a Field: how thick it is across its plane, in domain metres (0: any distance).
        public float fieldDepth;
        // The ring that the source pours on (0: a circle), and the drain (strength 0: none).
        public float sourceRing, drainX = .5f, drainY = .5f, drainRadius = .1f, drainStrength;
        public float gravity = 9.81f, initialWaterDepth = .25f, maximumWaterSpeed = 4, fuelBurnRate = 4;
        public float ignitionTemperature = .5f, heatYield = 2, coolingRate = 1, sourceTemperature = 1;
        // 0 Smoke, 1 FreeSurface, 2 ShallowWater, 3 Combustion.
        internal int ModelId;
        internal LiberaFluid2DForceNode[] forces = Array.Empty<LiberaFluid2DForceNode>();
        // The Field that pushes the fluid (its index in the Field table, -1 for none), and its place among the fluids of its effect.
        internal int pushedBy = -1;
        internal uint stepOrder, inLoop;

        /// <summary>The settings as Core reads them (Fields.h LiberaFluid2DSettings). The seed of the effect instance is for a noise
        /// with another pattern at each play.</summary>
        internal unsafe NativeFluid2DSettings Native(uint instanceSeed = 0)
        {
            var forceNodes = forces ?? Array.Empty<LiberaFluid2DForceNode>();
            if (forceNodes.Length > 8)
                throw new InvalidOperationException("Fluid 2D has more than 8 force nodes.");
            var s = new NativeFluid2DSettings
            {
                structSize = (uint)sizeof(NativeFluid2DSettings), version = (uint)version, width = (uint)width, height = (uint)height,
                domainWidth = domainWidth, domainHeight = domainHeight, pressureIterations = (uint)pressureIterations,
                maximumStep = maximumStep, maximumSubsteps = (uint)maximumSubsteps, velocityDissipation = velocityDissipation,
                densityDissipation = densityDissipation, sourceEnabled = sourceEnabled ? (byte)1 : (byte)0,
                sourceSetsSpeed = sourceSetsSpeed ? (byte)1 : (byte)0, sourceX = sourceX,
                sourceY = sourceY, sourceRadius = sourceRadius, sourceDensity = sourceDensity, sourceVelocityX = sourceVelocityX,
                sourceVelocityY = sourceVelocityY, buoyancy = buoyancy, vorticity = vorticity, model = (uint)ModelId,
                gravity = gravity, initialWaterDepth = initialWaterDepth, maximumWaterSpeed = maximumWaterSpeed,
                fuelBurnRate = fuelBurnRate, ignitionTemperature = ignitionTemperature, heatYield = heatYield,
                coolingRate = coolingRate, sourceTemperature = sourceTemperature, forceCount = (uint)forceNodes.Length,
                pushedBy = pushedBy, stepOrder = stepOrder, inLoop = inLoop, colorR = colorR, colorG = colorG, colorB = colorB, colorA = colorA,
                exposureCompensation = exposureCompensation, fieldDepth = fieldDepth,
                sourceRing = sourceRing, drainX = drainX, drainY = drainY, drainRadius = drainRadius, drainStrength = drainStrength,
                instanceSeed = instanceSeed
            };
            for (var index = 0; index < forceNodes.Length; ++index)
            {
                var node = forceNodes[index];
                var w = (uint*)(&s.forces0 + index);
                w[0] = (uint)node.kind; w[1] = U(node.x); w[2] = U(node.y); w[3] = U(node.strength); w[4] = U(node.frequency);
                w[5] = (uint)node.seed; w[6] = (uint)node.octaves; w[7] = (uint)node.inputA; w[8] = (uint)node.inputB;
                w[9] = U(node.roughness); w[10] = U(node.animationSpeed); w[11] = node.eachPlay;
            }
            return s;
        }

        internal static unsafe LiberaFluid2DSettings FromCore(NativeGpuFluid2DSettings s)
        {
            var settings = new LiberaFluid2DSettings
            {
                version = (int)s.version, width = (int)s.width, height = (int)s.height,
                pressureIterations = (int)s.pressureIterations, maximumSubsteps = (int)s.maximumSubsteps,
                domainWidth = s.domainWidth, domainHeight = s.domainHeight, maximumStep = s.maximumStep,
                velocityDissipation = s.velocityDissipation, densityDissipation = s.densityDissipation,
                sourceEnabled = s.sourceEnabled != 0, sourceSetsSpeed = s.sourceSetsSpeed != 0, sourceX = s.sourceX, sourceY = s.sourceY, sourceRadius = s.sourceRadius,
                sourceDensity = s.sourceDensity, sourceVelocityX = s.sourceVelocityX, sourceVelocityY = s.sourceVelocityY,
                buoyancy = s.buoyancy, vorticity = s.vorticity, gravity = s.gravity, initialWaterDepth = s.initialWaterDepth,
                maximumWaterSpeed = s.maximumWaterSpeed, fuelBurnRate = s.fuelBurnRate,
                ignitionTemperature = s.ignitionTemperature, heatYield = s.heatYield, coolingRate = s.coolingRate,
                sourceTemperature = s.sourceTemperature, colorR = s.colorR, colorG = s.colorG, colorB = s.colorB,
                colorA = s.colorA, exposureCompensation = s.exposureCompensation, fieldDepth = s.fieldDepth,
                sourceRing = s.sourceRing, drainX = s.drainX, drainY = s.drainY, drainRadius = s.drainRadius, drainStrength = s.drainStrength, ModelId = (int)s.model,
                pushedBy = s.pushedBy, stepOrder = s.stepOrder, inLoop = s.inLoop,
                forces = new LiberaFluid2DForceNode[s.forceCount]
            };
            var forces = &s.forces0;
            for (var index = 0; index < settings.forces.Length; ++index)
            {
                var w = (uint*)(forces + index);
                settings.forces[index] = new LiberaFluid2DForceNode
                {
                    kind = (int)w[0], x = F(w[1]), y = F(w[2]), strength = F(w[4]), frequency = F(w[5]),
                    seed = (int)w[6], octaves = (int)w[7], inputA = (int)w[8], inputB = (int)w[9],
                    roughness = F(w[10]), animationSpeed = F(w[11]), eachPlay = w[12]
                };
            }
            return settings;
        }

        internal static float F(uint word) => BitConverter.Int32BitsToSingle((int)word);
        internal static uint U(float value) => (uint)BitConverter.SingleToInt32Bits(value);
    }
}

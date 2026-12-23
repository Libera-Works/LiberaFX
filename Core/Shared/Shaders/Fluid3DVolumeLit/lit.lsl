        // The light at this step: a coarse grid, read once, and only where there is smoke.
        if (stepAlpha > 0.0001)
        {
            float3 towards = LIBERA_CONST(SunDirection).xyz;
            float4 lightHere = LIBERA_SAMPLE_LEVEL(LightGrid, position / LIBERA_CONST(Domain).xyz, 0.0);
            float phase = LiberaFluid3DLightingPhase(dot(direction, towards), LIBERA_CONST(SunDirection).w);
            float3 smoke = model == 1u ? LIBERA_CONST(SmokeColor).xyz : LIBERA_CONST(Color).xyz;
            colour = smoke * LiberaFluid3DLightingAt(lightHere, phase, LIBERA_CONST(Sun), LIBERA_CONST(Ambient).xyz, LIBERA_CONST(ShadowColor).xyz);
        }

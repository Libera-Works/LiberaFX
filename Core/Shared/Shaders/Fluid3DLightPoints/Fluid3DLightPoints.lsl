// Fills the light grid of a lit Fluid 3D that lights of Light Renderers reach (docs/design/fluid-3d-light.md section 9, #349): as
// Fluid3DLight.lsl, and adds those lights to the rgb of the grid.
LIBERA_DECLARATIONS
LIBERA_KERNELS

// Only for combustion with fire light.
void EmbersMain(uint3 id)
{
    if (LiberaFluid3DLightInside(int3(id))) LIBERA_STORE(EmbersOut, id, LiberaFluid3DLightEmbersAt(int3(id)));
}

void LightMain(uint3 id)
{
    if (!LiberaFluid3DLightInside(int3(id))) return;
    float3 position = LiberaFluid3DLightMiddle(int3(id));
    // Half the diagonal of a cell.
    float nearest = 0.5 * length(LIBERA_CONST(Domain).xyz / LIBERA_CONST(LightCells).xyz);
    float3 arrives = LiberaFluid3DLightPoint(position, LIBERA_CONST(Place0), LIBERA_CONST(Color0).xyz, nearest) +
        LiberaFluid3DLightPoint(position, LIBERA_CONST(Place1), LIBERA_CONST(Color1).xyz, nearest) +
        LiberaFluid3DLightPoint(position, LIBERA_CONST(Place2), LIBERA_CONST(Color2).xyz, nearest) +
        LiberaFluid3DLightPoint(position, LIBERA_CONST(Place3), LIBERA_CONST(Color3).xyz, nearest);
    LIBERA_STORE(LightGrid, id, LiberaFluid3DLightCell(position) + float4(arrives, 0.0));
}

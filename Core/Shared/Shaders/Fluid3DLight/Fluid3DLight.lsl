// Fills the light grid of a lit Fluid 3D (Fluid3DLightGrid.lsl, docs/design/fluid-3d-light.md, #349).
LIBERA_DECLARATIONS
LIBERA_KERNELS

// Only for combustion with fire light.
void EmbersMain(uint3 id)
{
    if (LiberaFluid3DLightInside(int3(id))) LIBERA_STORE(EmbersOut, id, LiberaFluid3DLightEmbersAt(int3(id)));
}

void LightMain(uint3 id)
{
    if (LiberaFluid3DLightInside(int3(id))) LIBERA_STORE(LightGrid, id, LiberaFluid3DLightCell(LiberaFluid3DLightMiddle(int3(id))));
}

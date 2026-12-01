#pragma once

#include "Render/LibraPrivateCpuRibbonScene.h"

namespace LibraCpuDirect
{
    bool validTransform(const FMatrix& matrix);
    bool validGeometry(TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices,
        TConstArrayView<uint32> indices);
    void startup();
    void shutdown();
}

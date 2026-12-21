#include "Render/LiberaPostProcessViewBlocks.h"

#include "RenderingThread.h"

void FLiberaPostProcessViewBlocks::Submit(uint32 ViewKey, bool bActive, const float Block[16])
{
    check(IsInGameThread());
    if (ViewKey == 0)
    {
        return;
    }
    if (bActive)
    {
        GameThreadActive.Add(ViewKey);
    }
    else if (GameThreadActive.Remove(ViewKey) == 0)
    {
        return;
    }
    TStaticArray<float, 16> values;
    for (int32 index = 0; index < 16; ++index)
    {
        values[index] = Block[index];
    }
    ENQUEUE_RENDER_COMMAND(LiberaPostProcessViewBlock)(
        [Self = AsShared(), ViewKey, bActive, values](FRHICommandListImmediate&)
        {
            if (bActive)
            {
                Self->RenderThreadBlocks.Add(ViewKey, values);
            }
            else
            {
                Self->RenderThreadBlocks.Remove(ViewKey);
            }
        });
}

bool FLiberaPostProcessViewBlocks::Find(uint32 ViewKey, float OutBlock[16]) const
{
    check(IsInRenderingThread());
    const auto* values = RenderThreadBlocks.Find(ViewKey);
    if (!values)
    {
        return false;
    }
    for (int32 index = 0; index < 16; ++index)
    {
        OutBlock[index] = (*values)[index];
    }
    return true;
}

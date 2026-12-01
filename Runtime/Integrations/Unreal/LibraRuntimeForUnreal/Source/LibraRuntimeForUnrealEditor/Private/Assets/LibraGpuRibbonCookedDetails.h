#pragma once

#include "IDetailCustomization.h"

class FLibraGpuRibbonCookedDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};

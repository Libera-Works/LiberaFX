#pragma once

#include "IDetailCustomization.h"

// Explicit GPU diagnostic controls only; never installs material approval.
class FLibraGpuRibbonComponentDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};

#pragma once

#include "IDetailCustomization.h"

class ULibraEffectComponent;
namespace LibraCpuRibbonDiagnosticUI
{
    bool CheckSelectedComponent(ULibraEffectComponent* component, FString& error);
}

class FLibraCpuRibbonComponentDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& builder) override;
};

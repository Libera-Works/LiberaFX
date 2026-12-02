#pragma once

#include "IDetailCustomization.h"

class ULibraEffectComponent;
class ULibraRibbonProjectAuthority;
class ULibraSpawnableAsset;
namespace LibraCpuRibbonComponentUI
{
    bool HasAuthoredMaterial(const ULibraEffectComponent* component);
    bool FindUniqueApprovedProject(const ULibraSpawnableAsset& source, const FGuid& readyProject,
        TConstArrayView<ULibraRibbonProjectAuthority*> candidates,
        ULibraRibbonProjectAuthority*& result, FString& error);
}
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

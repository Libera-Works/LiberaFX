// #300 (docs/design/shared-materials.md): effects of one template draw with one material instance. Equal parents and
// values give the same instance, any different value another; an own copy has the values and is not shared; the last user
// gone, the garbage collector takes the instance.
#include "Render/LiberaSharedMaterials.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedMaterialTest, "Libera.Render.SharedMaterials",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSharedMaterialTest::RunTest(const FString&)
{
    auto* parent = UMaterial::GetDefaultMaterial(MD_Surface);
    const auto make = [parent](float value)
    {
        auto* made = UMaterialInstanceDynamic::Create(parent, GetTransientPackage());
        made->SetScalarParameterValue(TEXT("LiberaSharedTest"), value);
        made->SetVectorParameterValue(TEXT("LiberaSharedTint"), FLinearColor(value, 0, 0, 1));
        return LiberaSharedMaterials::Share(made);
    };
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    const auto before = LiberaSharedMaterials::Count();
    auto first = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.25f));
    auto second = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.25f));
    auto other = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.5f));
    TestTrue(TEXT("Equal values share one instance"), first.Get() == second.Get());
    TestTrue(TEXT("A different value is another instance"), first.Get() != other.Get());
    TestEqual(TEXT("Two shared instances"), LiberaSharedMaterials::Count(), before + 2);

    auto own = TStrongObjectPtr<UMaterialInstanceDynamic>(LiberaSharedMaterials::Own(first.Get(), *GetTransientPackage()));
    TestTrue(TEXT("An own copy is another object"), own.IsValid() && own.Get() != first.Get());
    TestEqual(TEXT("An own copy has the values"), own->K2_GetScalarParameterValue(TEXT("LiberaSharedTest")), 0.25f);
    own->SetScalarParameterValue(TEXT("LiberaSharedTest"), 1.0f);
    TestEqual(TEXT("Changing the copy leaves the shared one"), first->K2_GetScalarParameterValue(TEXT("LiberaSharedTest")), 0.25f);
    TestTrue(TEXT("The shared instance is still found"), make(0.25f) == first.Get());

    first.Reset();
    second.Reset();
    other.Reset();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestEqual(TEXT("Unused instances are collected"), LiberaSharedMaterials::Count(), before);
    return true;
}
#endif

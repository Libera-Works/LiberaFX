#include "LiberaLightCard.h"
#include "LiberaEffectPlay.h"
#include "LiberaSceneLight.h"
#include "Engine/World.h"
#include "SceneInterface.h"

using liberafx::draw::LightMode;

bool FLiberaLightCard::Input(const FLiberaEffectPlay& owner, liberafx::draw::LightCardInput& out)
{
    const auto* world = owner.GetWorld();
    if (!world || !world->Scene) return false;
    out.noFake = LiberaFakeLights::Unsupported(world->Scene->GetShaderPlatform(), world->GetFeatureLevel());
    out.unitsPerMetre = owner.EffectCoordinateBasis().unitsPerMetre;
    out.world = LiberaLightWorld(owner);
    out.play = LiberaLightPlay(owner);
    return true;
}

LiberaFakeLights::FSet* FLiberaLightCard::Show(FLiberaEffectPlay& owner)
{
    if (const auto* notice = Card->notice()) UE_LOG(LogTemp, Warning, TEXT("%s"), UTF8_TO_TCHAR(notice));
    const auto units = owner.EffectCoordinateBasis().unitsPerMetre;
    const auto mode = Card->mode();
    if (mode == LightMode::Engine && !Engine) Engine = MakeUnique<FLiberaEngineLights>(owner);
    if (Engine)
    {
        if (mode == LightMode::Engine) Engine->Show(Card->lights());
        else Engine->Show({});
    }
    if (mode == LightMode::Fake)
    {
        if (!Fake) Fake = MakeUnique<LiberaFakeLights::FSet>(owner.GetWorld()->Scene, units);
        return Fake.Get();
    }
    if (Fake) Fake->Hide();
    return nullptr;
}

void FLiberaLightCard::Hide()
{
    if (Card) Card->hide();
    if (Fake) Fake->Hide();
    if (Engine) Engine->Show({});
}

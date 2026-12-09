#pragma once

#include "LiberaSkeletalPoseTargetComponent.h"

#include <cstdint>
#include <memory>
#include <string>

namespace liberafx { enum class Result : std::uint8_t; class SpawnableHost; }
class AActor;
class UActorComponent;
class USkinnedMeshComponent;

struct FLiberaSkeletalPoseSource
{
    FGuid SourceNodeId;
    FString Key;
    FString BonePath;
    FString MatrixPort;
    FString ValidityPort;
    uint8 Target = 0;
    uint8 Space = 0;
    FLiberaSkeletalPoseRegistration Registration;
    bool bBound = false;
    bool bInvalid = false;
};

class FLiberaSkeletalPoseRuntime final
{
public:
    bool Initialize(const liberafx::SpawnableHost& host, UActorComponent& consumer);
    auto Publish(liberafx::SpawnableHost& host, UActorComponent& consumer) -> liberafx::Result;
    void RemoveTickPrerequisites(UActorComponent& component) const;
    bool HasSources() const { return Sources.Num() != 0; }

private:
    static bool TryParse(const std::string& name, FLiberaSkeletalPoseSource& source,
        bool& isValidity);
    bool Bind(FLiberaSkeletalPoseSource& source, UActorComponent& consumer);
    bool AddPosePrerequisite(USkinnedMeshComponent& pose, UActorComponent& consumer);
    bool TryCapture(FLiberaSkeletalPoseSource& source, UActorComponent& consumer,
        std::array<double, 16>& matrix);
    TArray<FLiberaSkeletalPoseSource> Sources;
    TArray<TWeakObjectPtr<UActorComponent>> TickPrerequisites;
};

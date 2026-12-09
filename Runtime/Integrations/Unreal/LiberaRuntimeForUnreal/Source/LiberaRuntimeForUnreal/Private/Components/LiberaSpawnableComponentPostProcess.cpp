#include "Components/LiberaSpawnableComponent.h"

#include "liberafx/LbPostProcess.h"
#include "liberafx/LbSpawnableHost.h"

#include <array>

// #112 Post Process (docs/design/post-process.md): the host evaluates the Screens and their falloffs for the camera.
bool ULiberaSpawnableComponent::CollectPostProcess(const double CameraToWorld[16], double FovY, double Aspect,
    TArray<liberafx::post_process::Entry>& Out) const
{
    if (!NativeHost) return false;
    auto entries = std::array<liberafx::post_process::Entry, 16>{};
    auto count = std::size_t{};
    if (NativeHost->postProcessEntries(CameraToWorld, FovY, Aspect, entries.data(), entries.size(), count) != liberafx::Result::Ok)
        return false;
    for (auto index = std::size_t{}; index < count; ++index) Out.Add(entries[index]);
    return count != 0;
}

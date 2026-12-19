#include "LiberaProjectShaders.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

#include <atomic>

FString LiberaProjectShaderDirectory()
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("LiberaFx"), TEXT("Shaders")));
}

bool LiberaMapProjectShaders()
{
    static std::atomic<bool> GMapped{false};
    if (GMapped.load() || !IsInGameThread()) return GMapped.load();
    const auto directory = LiberaProjectShaderDirectory();
    auto& files = IFileManager::Get();
    if (!files.DirectoryExists(*directory)) return false;
    // "Generated" is the engine's own folder name under every mapping; it asserts when it finds one on disk.
    if (files.DirectoryExists(*FPaths::Combine(directory, TEXT("Generated"))))
    {
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s may not have a folder named Generated; /LiberaProject is not mapped."), *directory);
        return false;
    }
    if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/LiberaProject")))
        AddShaderSourceDirectoryMapping(TEXT("/LiberaProject"), directory);
    GMapped = true;
    return true;
}

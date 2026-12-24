#pragma once

#include "CoreMinimal.h"

class UTexture2D;

/** #450 (docs/design/fluid-images.md section 7): a PNG that LIBERA FX has written into this project's folder as a texture. */
namespace LiberaPictureImport
{
/** The asset is /Game/LiberaPictures/<name of the file>. The same file again brings it up to date and keeps the settings that the
    user changed. Null with a reason: no PNG of this project, or an asset of that name that came from another file. */
UTexture2D* Import(const FString& file, FString& error);
}

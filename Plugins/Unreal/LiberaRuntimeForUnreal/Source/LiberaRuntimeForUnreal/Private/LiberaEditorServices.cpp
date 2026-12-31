#include "LiberaEditorServices.h"

#if WITH_EDITOR
static ILiberaEditorServices* GLbEditorServices = nullptr;

ILiberaEditorServices* ILiberaEditorServices::Get()
{
    return GLbEditorServices;
}

void ILiberaEditorServices::Set(ILiberaEditorServices* services)
{
    GLbEditorServices = services;
}
#endif

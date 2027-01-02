"""Where the Unreal plugin has the wrapper of a Core source, and the other way round. Tools/Write-CoreWrappers.py writes them."""
import re

CORE = 'Core/Source'
UNREAL = 'Plugins/Unreal/LiberaRuntimeForUnreal/Source'
PREVIEW = 'Live/Preview'                                # Core's live preview library: a shipping game does not get it
RUNTIME_FOLDER, PREVIEW_FOLDER = f'{UNREAL}/LiberaRuntimeCore/Private', f'{UNREAL}/LiberaLivePreview/Private'


def wrapper_of(source: str) -> str:
    """Core/Source/Vm/LbDelayNode.cpp -> <LiberaRuntimeCore>/Private/Vm/LbUnrealDelayNode.cpp; '' for the C ABI, which is for the
    native library: the Unreal module calls Core directly."""
    folder, _, name = source.removeprefix(f'{CORE}/').rpartition('/')
    if name.startswith('LbInterop'):
        return ''
    if f'{folder}/'.startswith(f'{PREVIEW}/'):
        place = PREVIEW_FOLDER + '/Core' + folder.removeprefix(PREVIEW)
    else:
        place = f'{RUNTIME_FOLDER}/{folder}'.rstrip('/')
    return f"{place}/LbUnreal{name.removeprefix('Lb')}"


def sources_of(wrapper: str) -> list[str]:
    """The Core sources that wrapper_of gives this path: two, as it drops the Lb of a name and some sources have none."""
    for place, folder in ((f'{PREVIEW_FOLDER}/Core', f'{CORE}/{PREVIEW}'), (RUNTIME_FOLDER, CORE)):
        if found := re.fullmatch(re.escape(place) + r'/(.*/)?LbUnreal([^/]+\.cpp)', wrapper):
            return [f"{folder}/{found[1] or ''}{prefix}{found[2]}" for prefix in ('Lb', '')]
    return []

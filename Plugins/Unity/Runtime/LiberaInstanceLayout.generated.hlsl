// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// The rows of a drawn instance, 16 bytes each (docs/design/shared-plugin-code.md, 2.9).
#ifndef LIBERA_IMPORT_INSTANCELAYOUT_GENERATED
#define LIBERA_IMPORT_INSTANCELAYOUT_GENERATED
// The rows of an instance.
#define LiberaInstance_ROWS 4u
// model to host, a column vector from the right, the translation in w. Three rows of zeros: nothing is drawn.
#define LiberaInstance_Transform0 0u
#define LiberaInstance_Transform1 1u
#define LiberaInstance_Transform2 2u
// the colour of the Render Graph (a sprite's channels 0 to 3).
#define LiberaInstance_Color 3u
// The rows of the second buffer of a sprite.
#define LiberaSpriteChannels_ROWS 4u
// channels 4 to 7: the flipbook's rectangle.
#define LiberaSpriteChannels_RectCurrent 0u
// channels 8 to 11: the next one.
#define LiberaSpriteChannels_RectNext 1u
// channels 12 to 15: blend, frame position, frame count, phase.
#define LiberaSpriteChannels_Flipbook 2u
// channels 16 to 19: age, normalized age, lifetime, random.
#define LiberaSpriteChannels_Particle 3u
#endif

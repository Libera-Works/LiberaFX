# Plugins

What you put into a game engine to play LIBERA FX effects:

- [Unreal](Unreal): install it with `Install-LiberaRuntimeForUnreal.py`.
- [Unity](Unity)
- [Godot](Godot)

They are **reference implementations**. The effect itself is computed by [Core](../Core/README.md); a plugin gives it the
time, the camera and the engine's resources, and draws the result. You can change one, or write your own.

How to install and use them: [Engine integration](../docs/site/engine-integration.md).

Something that is added to the *editor* is an extension, not a plugin: see [SDK](../SDK/README.md).

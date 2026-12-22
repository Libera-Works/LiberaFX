# SDK

What an extension of the editor is built against. These libraries do not need the editor's source.

- [LiberaFx.Extensions.Abstractions](LiberaFx.Extensions.Abstractions): commands, chat and version control.
- [LiberaFx.Inspector.Abstractions](LiberaFx.Inspector.Abstractions): your own editor for a value in the inspector.
- [LiberaFx.Nodes.Abstractions](LiberaFx.Nodes.Abstractions): GPU nodes of a project that C# code builds from the built-in ones, when an effect is
  converted ([how](../docs/site/gpu-particles.md#own-code-nodes)).
- [LiberaFx.Shaders.Abstractions](LiberaFx.Shaders.Abstractions) and [LiberaFx.Shaders.Backends](LiberaFx.Shaders.Backends):
  the shader language and the engines it is generated for.

[Samples](../Samples/README.md) has extensions to start from.

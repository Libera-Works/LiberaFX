# Converter

Turns an effect (`.lfxproj`) into the package a game plays (`.lfxp`).

- [Compiler](Compiler): the library `LiberaFx.Compiler`, used by the editor and by the command-line converter. It holds all of `Cpu` and the files of
  `Editor/` that [EditorFiles.props](Compiler/EditorFiles.props) names, and knows no user interface.
- [Cpu](Cpu): graphs that run on the CPU, and the package itself.
- [Gpu](Gpu) and [Gpu.Nodes](Gpu.Nodes): GPU particles, and the definitions of the GPU nodes.
- [Ir](Ir): the instructions that a graph becomes before it is a packet, and the passes over them. It knows neither the CPU nor the GPU.
- [Cli](Cli): the command-line converter. It also generates the shaders of the engines (`shaders`).
- [UnrealExport](UnrealExport): GPU programs written out for Unreal.

The package is read by [Core](../Core/README.md). A change to its format changes both.

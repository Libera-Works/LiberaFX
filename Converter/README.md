# Converter

Turns an effect (`.lfxproj`) into the package a game plays (`.lfxp`).

- [Cpu](Cpu): graphs that run on the CPU, and the package itself. The editor compiles these files too.
- [Gpu](Gpu) and [Gpu.Nodes](Gpu.Nodes): GPU particles, and the definitions of the GPU nodes.
- [Cli](Cli): the command-line converter. It also generates the shaders of the engines (`shaders`).
- [UnrealExport](UnrealExport): GPU programs written out for Unreal.

The package is read by [Core](../Core/README.md). A change to its format changes both.

# Samples

Extensions of the editor to start from. Effect samples are in [Editor/Assets/Samples](../Editor/Assets/Samples).

## Node pack

`NodePack.Studio` is a project with three GPU nodes of its own, two effects that use them and no code to build.
[Your own nodes](../docs/site/node-packs.md) explains it. It also ships in the release download, in `Editor/Samples`.

Its effects are written by `Tests/NodePackSampleTests.cs`: `--node-pack-sample Samples/NodePack.Studio/effects` writes them again.

`NodePack.Studio.Handler` is the C# project of a second pack for it, with one node that code makes. Its build folder is the finished pack:

```powershell
dotnet build Samples\NodePack.Studio.Handler -c Release
```

[The same page](../docs/site/node-packs.md#code-sample) says where the pack and its effect go, and how to allow the DLL. The effect is written by
`Tests/NodePackHandlerSampleTests.cs`: `--node-pack-handler-sample Samples/NodePack.Studio.Handler` writes it again.

## An own engine in C#

`OwnEngine.CSharp` is a console program that loads `liberafx_native`, plays an effect for two seconds and prints how many particles are
alive. It uses one file of declarations, generated from Core's C headers, and nothing of Unity:

```powershell
dotnet run --project Samples\OwnEngine.CSharp -p:LiberaFxNative=<path to liberafx_native.dll> -- <effect>.lfxp
```

[Integrate into your own engine](../docs/site/custom-engine.md) says what else an engine does.

## Standalone inspector examples

`Inspector.ColorRgb` and `Inspector.ColorHsv` reference only `LiberaFx.Inspector.Abstractions`
and Avalonia UI packages. They do not reference the LIBERA FX application or its
ViewModels. Build each project independently, then add its output folder from
Settings → Plugins → Inspectors. The output folder contains `liberafx-inspector.json`,
the plugin DLL, dependency DLLs and the dependency manifest.

```powershell
dotnet build Samples\Inspector.ColorRgb\Inspector.ColorRgb.csproj
dotnet build Samples\Inspector.ColorHsv\Inspector.ColorHsv.csproj
```

The sample inspectors edit the four-component Color JSON value through the SDK
context; the host validates and records each edit in the document's existing
undo history. The samples target .NET 10, Inspector SDK API 1 and Avalonia 12.1.6.

## Matching the editor appearance

Controls inside the editor inherit its Avalonia theme. For custom inspector or
extension UI, opt into the shared styles with `Classes="editor-card"` (section
border), `editor-heading` / `editor-label` (text), `editor-tool` (button), or
`editor-field` (text box). These use the active color scheme and retain the
standard control focus, hover, and disabled states. Standalone previews without
the editor styles can still use the standard Avalonia controls.

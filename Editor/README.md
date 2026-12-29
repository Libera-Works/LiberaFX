# Editor

The LIBERA FX editor (.NET, Avalonia). Start it with `dotnet run --project Editor/LiberaFx.csproj -c Release`.

- [Views](Views) and [ViewModels](ViewModels): the windows and what they show.
- [Models](Models): the graph, the project file and undo.
- [Services](Services): files, engine connections, live preview, MCP and AI Chat.
- [Assets](Assets): node definitions, modules, samples, translations and limits. They ship with the editor as `Assets`.
- [Extensions](Extensions): the extensions that ship with the editor. Yours are built against [SDK](../SDK/README.md).

The code that turns a graph into a package is in [Converter](../Converter/README.md). Some files of
`Models` and `Services` belong to its library `LiberaFx.Compiler` and not to the editor: `Converter/Compiler/EditorFiles.props` names them. They cannot use
a view or a service of the editor.

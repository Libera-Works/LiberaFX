# Conversion

Opens projects and groups of earlier versions: a chain of steps, each from one version to the next, on the raw JSON (#564).
The design with all rules: [docs/design/file-conversion.md](../docs/design/file-conversion.md).

| Folder | What it is |
| --- | --- |
| `LiberaFx.Conversion.Contracts` | What a step is built against: `IConversionStep`, `GraphLevel` |
| `LiberaFx.Conversion` | The frame: the list of steps, the walk through a file, sealed cards, the report |
| `Steps/<Name>` | One step, one DLL `LiberaFx.Conversion.<Name>`, with its test files in `Pairs`. None before the first release: format versions stay 1 |

Nothing here references the editor or the converter. The tests: `CommentImageSmokeTests --conversion-chain`.

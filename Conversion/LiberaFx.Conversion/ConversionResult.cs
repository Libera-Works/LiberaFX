namespace LiberaFx.Conversion;

/// <summary>A line of the report. <paramref name="Path"/>: the names from the top graph down to the node.</summary>
public sealed record ConversionNote(ConversionNoteKind Kind, string Step, Guid NodeId, string Path, string Text);

/// <summary><paramref name="Changed"/> is false when the graph was already in today's form, also when a sealed card was tried again
/// without success.</summary>
public sealed record ConversionResult(bool Changed, IReadOnlyList<ConversionNote> Notes);

/// <summary><paramref name="Bytes"/> are the bytes that came in when nothing changed.</summary>
public sealed record ConvertedFile(ReadOnlyMemory<byte> Bytes, int FromVersion, ConversionResult Result);

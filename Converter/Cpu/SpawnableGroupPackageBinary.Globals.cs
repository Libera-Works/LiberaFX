using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #290 (docs/design/global-game-io.md §3): the global ports of a package, header flag 1024.
//   i32 count (1..256), then per global, in ascending port order:
//     i32  port      index into the Game I/O ports
//     u8[16] id      as every GUID of the package
//     string name    the last known name (as every string of the package)
//     u8   type      Property Value Type 0..7 (Float, Vector2, Vector3, Vector4, Color, Matrix, Bool, WorldPosition); 255: a Signal without a value
//     u8   flags     0. Kept for the Position record of an Output Signal (§7): a reader refuses a bit it does not know
//     f64 × width    the initial value of an Input Property; a Signal has none
public static partial class SpawnableGroupPackageBinary
{
    private const byte NoGlobalType = 255;

    private static void WriteGlobals(BinaryWriter writer, IReadOnlyList<PackageGlobal> globals, IReadOnlyList<GameIoPort> ports)
    {
        RequireGlobals(globals, ports);
        WriteCount(writer, globals.Count);
        foreach (var global in globals)
        {
            writer.Write(global.Port);
            WriteGuid(writer, global.Id);
            WriteString(writer, global.Name);
            writer.Write((byte)(global.Type ?? NoGlobalType));
            writer.Write((byte)0);
            foreach (var lane in global.Initial) writer.Write(lane);
        }
    }

    private static IReadOnlyList<PackageGlobal> ReadGlobals(BinaryReader reader, IReadOnlyList<GameIoPort> ports)
    {
        var globals = new PackageGlobal[ReadCount(reader)];
        for (var index = 0; index < globals.Length; index++)
        {
            var port = reader.ReadInt32();
            if (port < 0 || port >= ports.Count) throw new InvalidDataException("Invalid global Game I/O port.");
            var id = ReadGuid(reader);
            var name = ReadString(reader);
            var type = reader.ReadByte();
            if (type is > GlobalGameIo.WorldPositionType and not NoGlobalType || reader.ReadByte() != 0)
                throw new InvalidDataException("Unsupported global Game I/O port.");
            var initial = new double[ports[port].Kind == GameIoPortKind.InputProperty && type != NoGlobalType ? GlobalGameIo.WidthOf(type) : 0];
            for (var lane = 0; lane < initial.Length; lane++) initial[lane] = reader.ReadDouble();
            globals[index] = new(port, id, name, type == NoGlobalType ? null : type, initial);
        }
        RequireGlobals(globals, ports);
        return Array.AsReadOnly(globals);
    }

    private static void RequireGlobals(IReadOnlyList<PackageGlobal> globals, IReadOnlyList<GameIoPort> ports)
    {
        var last = -1;
        if (globals.Count == 0) throw new InvalidDataException("Invalid global Game I/O table.");
        foreach (var global in globals)
        {
            var port = global.Port > last && global.Port < ports.Count ? ports[global.Port] : throw new InvalidDataException("Invalid global Game I/O port.");
            last = global.Port;
            var property = port.Kind == GameIoPortKind.InputProperty;
            var width = global.Type is { } type ? GlobalGameIo.WidthOf(type) : 0;
            if (global.Id == Guid.Empty || global.Name.Length == 0 || !port.Name.StartsWith(GlobalGameIoCard.ReservedPrefix, StringComparison.Ordinal) ||
                port.Kind is not (GameIoPortKind.InputProperty or GameIoPortKind.InputSignal or GameIoPortKind.OutputSignal) ||
                property && port.Width != width || global.Initial.Count != (property ? width : 0) || global.Initial.Any(lane => !double.IsFinite(lane)) ||
                !property && width > 0 && (global.Port + 1 >= ports.Count || ports[global.Port + 1].Name != port.Name || ports[global.Port + 1].Width != width))
                throw new InvalidDataException($"Invalid global Game I/O port '{global.Name}'.");
        }
    }
}

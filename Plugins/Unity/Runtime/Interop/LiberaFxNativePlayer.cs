namespace LiberaFx.Unity
{
    // liberafx/Player.h: what start, stop and an error do, the frame of all effects and the order of their events are Core's.
    internal static unsafe class NativePlayer
    {
        internal static string LastError(ulong player)
        {
            if (LiberaNative.libera_player_last_error(player, null, 0, out var size) != NativeResult.Ok || size == 0) return "";
            var text = new byte[size + 1];
            fixed (byte* destination = text)
                return LiberaNative.libera_player_last_error(player, destination, (ulong)text.Length, out size) == NativeResult.Ok
                    ? System.Text.Encoding.UTF8.GetString(text, 0, (int)size) : "";
        }

        internal static string EventMessage(ulong stage)
        {
            if (LiberaNative.libera_stage_event_message(stage, null, 0, out var size) != NativeResult.Ok || size == 0) return "";
            var text = new byte[size + 1];
            fixed (byte* destination = text)
                return LiberaNative.libera_stage_event_message(stage, destination, (ulong)text.Length, out size) == NativeResult.Ok
                    ? System.Text.Encoding.UTF8.GetString(text, 0, (int)size) : "";
        }

        // A call of the game with the name of an Input Property or an Input Signal: libera_game_call_check and libera_player_refused.
        internal static NativeResult CheckCall(uint kind, LiberaFxName name, double[] values, SpatialValueKind? space, byte[] package)
        {
            fixed (double* numbers = values)
            fixed (byte* bytes = package)
            {
                var call = Call(kind, name, numbers, values, space, bytes, package);
                return LiberaNative.libera_game_call_check(&call);
            }
        }

        /// <summary>What the log has to say; empty: nothing.</summary>
        internal static string Refused(ulong player, uint kind, LiberaFxName name, double[] values, SpatialValueKind? space, byte[] package, NativeResult why)
        {
            const int room = 4096;
            var words = stackalloc byte[room];
            fixed (double* numbers = values)
            fixed (byte* bytes = package)
            fixed (byte* text = LiberaFxPackageNames.Text(name.Text, default, System.Text.Encoding.UTF8))
            {
                var call = Call(kind, name, numbers, values, space, bytes, package);
                call.text = text;
                return LiberaNative.libera_player_refused(player, &call, why, words, room, out var size) == NativeResult.Ok
                    ? System.Text.Encoding.UTF8.GetString(words, (int)System.Math.Min(size, room - 1)) : "";
            }
        }

        private static NativeGameCall Call(uint kind, LiberaFxName name, double* numbers, double[] values, SpatialValueKind? space, byte* bytes, byte[] package) =>
            new NativeGameCall
            {
                structSize = (uint)sizeof(NativeGameCall), kind = kind, name = name.Id, values = numbers, width = (uint)(values?.Length ?? 0),
                space = space.HasValue ? (int)space.Value : -1, package = bytes, packageBytes = (ulong)(package?.Length ?? 0)
            };
    }
}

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
    }
}

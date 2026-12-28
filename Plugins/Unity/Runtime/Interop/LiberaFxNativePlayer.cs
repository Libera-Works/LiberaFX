namespace LiberaFx.Unity
{
    // liberafx/Player.h: what start, stop and an error do, the frame of all effects and the order of their events are Core's.
    internal static unsafe class NativePlayer
    {
        internal const uint State = 0, Instance = 1, Signal = 2, Property = 3, GlobalSignal = 4, Error = 5, Finished = 6; // LIBERA_PLAYER_EVENT_*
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

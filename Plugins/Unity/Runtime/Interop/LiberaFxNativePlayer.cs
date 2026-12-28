using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // liberafx/Player.h: what start, stop and an error do, the frame of all effects and the order of their events are Core's.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativePlayerState
    {
        internal uint structSize, state, paused, play; // state: LiberaFxEffectState
        internal ulong effectId, host;
        internal double effectTime, realTime;
        internal NativeResult lastResult;
        internal uint reserved;
        internal ulong reserved2;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeStageOptions
    {
        internal uint structSize, withoutScopes;
        internal ulong signals, globals;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeStageAdd
    {
        internal ulong player;
        internal double delta, timeScale;
        internal ulong scene;
        internal uint flags, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeStageItem
    {
        internal ulong player, user, host;
        internal double time, delta;
        internal NativeResult result;
        internal uint play;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeStageScope
    {
        internal ulong player, user;
        internal uint play, slot, began, reserved;
        internal NativeSpawnableHostEvent lifecycle;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativePlayerEvent
    {
        internal uint structSize, kind;
        internal ulong player, user, effectId, instanceNumber;
        internal uint play, state, reason, playsAgain;
        internal NativeResult result;
        internal uint reserved;
        internal ulong host;
        internal NativeGameIoEvent gameIo;
        internal NativeGlobalSignal global;
        internal NativeSpawnableHostEvent lifecycle;
    }

    internal static unsafe class NativePlayer
    {
        internal const uint State = 0, Instance = 1, Signal = 2, Property = 3, GlobalSignal = 4, Error = 5, Finished = 6; // LIBERA_PLAYER_EVENT_*
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif

        internal static void ValidateLayout()
        {
            if (Marshal.SizeOf<NativePlayerState>() != 64 || Marshal.SizeOf<NativeStageOptions>() != 24 ||
                Marshal.SizeOf<NativeStageAdd>() != 40 || Marshal.SizeOf<NativeStageItem>() != 48 ||
                Marshal.SizeOf<NativeStageScope>() != 104 || Marshal.SizeOf<NativePlayerEvent>() != 568 ||
                Marshal.OffsetOf<NativeStageScope>(nameof(NativeStageScope.lifecycle)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativePlayerEvent>(nameof(NativePlayerEvent.gameIo)).ToInt32() != 72 ||
                Marshal.OffsetOf<NativePlayerEvent>(nameof(NativePlayerEvent.global)).ToInt32() != 280 ||
                Marshal.OffsetOf<NativePlayerEvent>(nameof(NativePlayerEvent.lifecycle)).ToInt32() != 496)
                throw new TypeLoadException("The structs of LiberaFx's player do not match the native library.");
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_create(ref NativeStageOptions options, out ulong stage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_set_globals(ulong stage, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_find_player(ulong stage, ulong effectId, out ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_release(ulong stage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_create(ulong stage, ulong user, out ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_release(ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_set_heard(ulong player, uint kinds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_play(ulong player, out uint needsHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_begin(ulong player, ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_fail(ulong player, NativeResult why, byte* message);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_stop(ulong player, byte* signalName);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_finish(ulong player, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_set_paused(ulong player, uint paused);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_drop_events(ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_hold(ulong player, uint on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_state(ulong player, ref NativePlayerState state);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_player_last_error(ulong player, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_add(ulong stage, ulong world, ref NativeStageAdd add);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_begin_frame(ulong stage, ulong world, double worldDelta,
            out NativeStageItem* items, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_begin_step(ulong stage, ulong world, ulong* players, uint playerCount, double delta,
            uint flags, out NativeStageItem* items, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_advance(ulong stage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_gather(ulong stage, ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_scopes(ulong stage, ulong player, out NativeStageScope* scopes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_next_event(ulong stage, ref NativePlayerEvent playerEvent, out uint has);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_event_property(ulong stage, byte* name, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_event_message(ulong stage, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_stage_end_frame(ulong stage);

        internal static string LastError(ulong player)
        {
            if (libera_player_last_error(player, null, 0, out var size) != NativeResult.Ok || size == 0) return "";
            var text = new byte[size + 1];
            fixed (byte* destination = text)
                return libera_player_last_error(player, destination, (ulong)text.Length, out size) == NativeResult.Ok
                    ? System.Text.Encoding.UTF8.GetString(text, 0, (int)size) : "";
        }

        internal static string EventMessage(ulong stage)
        {
            if (libera_stage_event_message(stage, null, 0, out var size) != NativeResult.Ok || size == 0) return "";
            var text = new byte[size + 1];
            fixed (byte* destination = text)
                return libera_stage_event_message(stage, destination, (ulong)text.Length, out size) == NativeResult.Ok
                    ? System.Text.Encoding.UTF8.GetString(text, 0, (int)size) : "";
        }
    }
}

using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    /// <summary>#352 (docs/design/sound.md §2): what happened to an effect. There may be more later: ignore what you do not know.
    /// The numbers are the same in every engine.</summary>
    public enum LiberaFxStateSignalType
    {
        /// <summary>It is over. This comes once, and nothing with its ID comes after it.</summary>
        Gone = 0,
        /// <summary>The game or the budget hides the whole effect.</summary>
        Hidden = 1,
        /// <summary>It is drawn again.</summary>
        Shown = 2,
        /// <summary>Its own time stands still: paused, or frozen by a game tag. Not when the whole game is paused.</summary>
        Paused = 3,
        /// <summary>Its time goes on.</summary>
        Resumed = 4
    }

    /// <summary>#352: why an effect or an instance of it is gone. There may be more later.</summary>
    public enum LiberaFxGoneReason
    {
        /// <summary>It is not a <see cref="LiberaFxStateSignalType.Gone"/>.</summary>
        None = 0,
        /// <summary>It ended by itself.</summary>
        Ended = 1,
        /// <summary>Stopped, restarted, or another package.</summary>
        Stopped = 2,
        /// <summary>Its object or scene is gone or switched off.</summary>
        OwnerGone = 3,
        /// <summary>It could not go on.</summary>
        Failed = 4,
        /// <summary>Only an instance: quality, distance or the budget switched it off.</summary>
        SwitchedOff = 5
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeStateSignal
    {
        internal uint structSize, type, reason, reserved;
        internal ulong effectId, instanceNumber;
    }

    // liberafx/StateSignals.h
    internal static class NativeStateSignals
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_create(out ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_release(ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_set_heard(ulong signals, uint heard);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_collect(ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_next_state(ulong signals, ref NativeStateSignal signal, out uint has);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_next_gone(ulong signals, ref NativeStateSignal signal, out uint has);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_state_signals_find(ulong signals, ulong effectId, out ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_effect_id(ulong host, out ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_state_signals(ulong host, ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_owner_state(ulong host, uint ownerHidden, uint paused);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_end_play(ulong host, uint reason);
    }
}

namespace LiberaFx.Unity.Timeline
{
    /// <summary>Why a clip ended (docs/design/clips.md §2). The same names in every engine.</summary>
    public enum LiberaFxClipEndReason
    {
        /// <summary>Timeline does not say. Never a guess.</summary>
        Unknown = 0,
        /// <summary>The Timeline played to the end of the clip.</summary>
        ReachedEnd = 1,
        /// <summary>For animations that fade out; Timeline has no such end.</summary>
        BlendingOut = 2,
        /// <summary>The director was stopped inside the clip.</summary>
        Interrupted = 3,
        /// <summary>The time of the director went somewhere else.</summary>
        Jumped = 4,
        /// <summary>The effect or the director is going away.</summary>
        OwnerGone = 5
    }

    /// <summary>What a clip knows about its end.</summary>
    public readonly struct LiberaFxClipEnd
    {
        internal LiberaFxClipEnd(LiberaFxClipEndReason reason, float progress)
        {
            Reason = reason;
            Progress = progress;
        }

        public LiberaFxClipEndReason Reason { get; }

        /// <summary>How far the clip had played, 0 to 1.</summary>
        public float Progress { get; }
    }
}

using LiberaFx.Services.Preview;



// #113: loop count, the pass display and the promise that effect time never rewinds on a wrap.
internal static class PlaybackLoopTests
{
    public static void Run()
    {
        using var playback = new EditorPlayback();
        playback.Loop = true;
        playback.Play();
        Require(playback.LoopProgressText == "1 / ∞", "Infinite loop shows 1 / ∞: " + playback.LoopProgressText);
        playback.Advance(5);            // range is 120 frames at 60 fps = 2 s; 5 s = 2 wraps
        Require(playback.LoopCount == 2 && Math.Abs(playback.ForwardSeconds - 5) < 1e-9 && playback.IsPlaying,
            $"Wrapping keeps effect time running: {playback.LoopCount} {playback.ForwardSeconds}");
        Require(Math.Abs(playback.Frame - 60) < 1e-6, "The timeline wraps back into the range: " + playback.Frame);

        playback.StopCommand.Execute(null);
        playback.LoopLimit = 3;
        playback.Play();
        Require(playback.LoopProgressText == "1 / 3", "Limited loop shows 1 / 3: " + playback.LoopProgressText);
        playback.Advance(2.5);
        Require(playback.LoopProgressText == "2 / 3" && playback.IsPlaying, "Second pass: " + playback.LoopProgressText);
        playback.Advance(10);
        Require(!playback.IsPlaying && playback.Frame == playback.RangeEnd && playback.LoopCount == 3 &&
                Math.Abs(playback.ForwardSeconds - 6) < 1e-9 && playback.LoopProgressText == "3 / 3",
            $"After N passes playback stops on the last frame and effect time ends with it: {playback.Frame} {playback.ForwardSeconds}");
        playback.Play();
        Require(playback.IsPlaying && playback.Frame == playback.RangeStart && playback.LoopCount == 0 && playback.ForwardSeconds == 0,
            "Playing again restarts from the first pass.");

        playback.LoopLimitText = "-1";
        Require(playback.LoopLimit == 3, "A negative loop count is refused.");
        playback.Loop = false;
        Require(playback.LoopProgressText == "", "No pass display when Loop is off.");
        Console.WriteLine("Playback loop count and forward effect time passed.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}

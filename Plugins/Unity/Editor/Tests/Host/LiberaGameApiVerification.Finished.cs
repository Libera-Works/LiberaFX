using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #290: the Finished event and what happens to the object then. The same rows as Unreal's Libera.Runtime.FinishedEvent and
    // Godot's finished_event_smoke. RootGameIo.lfxp plays until it is stopped; StartSignalOver.lfxp sends one Signal and is over.
    public static partial class LiberaGameApiVerification
    {
        static readonly List<string> ends = new List<string>();

        static byte[] ShortEffect() => File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), "StartSignalOver.lfxp"));

        static void PlaceHeard(byte[] bytes, bool shared = false)
        {
            Place(bytes);
            Set(effect, "useSharedSimulation", shared);
            ends.Clear();
            var heard = effect;
            heard.SignalReceived += _ => ends.Add("signal");
            heard.Finished += reason => ends.Add(reason + " " + heard.State);
        }

        static void Heard(string when, params string[] expected) =>
            Require(ends.SequenceEqual(expected), when + ": " + string.Join(", ", ends) + ", not " + string.Join(", ", expected));

        static IEnumerator<object> TellsItsEnd()
        {
            PlaceHeard(gameIo);
            Play();
            for (var frame = 0; frame < 5; ++frame) yield return null;
            Heard("An effect without an end tells nothing");
            Require(Ok(effect.Stop()), "Stop.");
            Heard("Not inside the call");
            yield return null;
            Heard("Stopped", "Stopped Idle");
            Require(Ok(effect.Stop()), "Stop again.");
            yield return null;
            Heard("Once", "Stopped Idle");

            ends.Clear();
            Play();
            yield return null;
            Require(Ok(effect.Restart()), "Restart.");
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Heard("Restart ends the play before it, and the new one goes on", "Stopped Playing");

            foreach (var shared in new[] { false, true })
            {
                PlaceHeard(ShortEffect(), shared);
                Play();
                for (var frame = 0; frame < 4; ++frame) yield return null;
                Heard("It ran out: after its Signal, once", "signal", "Ended Finished");
                Require(Ok(effect.Stop()), "Stop of a finished effect.");
                yield return null;
                Heard("It has told its end", "signal", "Ended Finished");
            }

            PlaceHeard(null);
            Require(!Ok(effect.Play()) && errors.Count == 1, "Nothing to play.");
            Heard("A failed start, not inside the call");
            yield return null;
            Heard("A failed start", "Failed Failed");
            PlaceHeard(gameIo);
            Play();
            yield return null;
            Set(effect, "timeScale", -1f); // the next frame cannot go on
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Heard("An error while it plays", "Failed Failed");
            effect.TimeScale = 1;

            foreach (var destroyed in new[] { false, true })
            {
                PlaceHeard(gameIo);
                Play();
                yield return null;
                if (destroyed) Object.DestroyImmediate(effect.gameObject);
                else effect.gameObject.SetActive(false);
                for (var frame = 0; frame < 2; ++frame) yield return null;
                Heard("An object that goes tells nothing");
            }
        }

        // The handler destroys its own object and that of the effect beside it, or plays again.
        static IEnumerator<object> EndsInAHandler()
        {
            foreach (var shared in new[] { false, true })
            {
                PlaceHeard(ShortEffect(), shared);
                var first = effect;
                var second = Object.Instantiate(first.gameObject).GetComponent<LiberaFxEffect>();
                second.Finished += _ => ends.Add("second");
                first.Finished += _ => { Object.DestroyImmediate(first.gameObject); Object.DestroyImmediate(second.gameObject); };
                first.Finished += _ => ends.Add("after it is destroyed");
                Play();
                Require(Ok(second.Play()), "Play the second.");
                for (var frame = 0; frame < 4; ++frame) yield return null;
                Heard("Destroyed in the handler", "signal", "Ended Finished");
                Require(!first && !second, "Both objects are gone.");
            }

            PlaceHeard(ShortEffect());
            var again = 0;
            effect.Finished += _ => { if (++again < 3) Require(Ok(effect.Play()), "Play in the handler."); };
            Play();
            for (var frame = 0; frame < 12; ++frame) yield return null;
            Heard("Played again in the handler", "signal", "Ended Finished", "signal", "Ended Finished", "signal", "Ended Finished");

            PlaceHeard(null);
            effect.Finished += _ => effect.Play(); // it fails again each time
            effect.Play();
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(ends.Count >= 2 && ends.Count <= 4, "One end a frame, and the frames go on: " + ends.Count);
        }

        static IEnumerator<object> WhenFinished()
        {
            PlaceHeard(ShortEffect());
            Require(effect.WhenFinished == LiberaFxWhenFinished.None, "Nothing, unless it is chosen.");
            effect.WhenFinished = LiberaFxWhenFinished.Disable;
            Play();
            for (var frame = 0; frame < 4; ++frame) yield return null;
            Require(effect && !effect.gameObject.activeSelf, "Disable switches the object off.");
            effect.gameObject.SetActive(true);
            Play();
            for (var frame = 0; frame < 4; ++frame) yield return null;
            Heard("It plays again when it is switched on", "signal", "Ended Finished", "signal", "Ended Finished");

            PlaceHeard(gameIo);
            effect.WhenFinished = LiberaFxWhenFinished.Destroy;
            Play();
            yield return null;
            Require(Ok(effect.Restart()), "Restart.");
            for (var frame = 0; frame < 3; ++frame) yield return null;
            Require(effect && effect.IsPlaying, "A Restart does not destroy the object.");
            Require(Ok(effect.Stop()), "Stop.");
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(!effect, "Destroy, after Stop too.");
        }
    }
}

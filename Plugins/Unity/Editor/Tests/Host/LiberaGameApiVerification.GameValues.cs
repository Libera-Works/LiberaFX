using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #290 (docs/design/game-api.md §11): SetProperty before Play, and how long its value stays. The same rows as Unreal's
    // Libera.Runtime.GameValues and Godot's game_values_smoke. InitialValues.lfxp: Heard is what the effect reads of Rate (0.25).
    // BornWith.lfxp: three particles of a burst at time 0 send the Power (4) that they were born with.
    public static partial class LiberaGameApiVerification
    {
        static byte[] Beside(string name) => File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), name));

        static bool HeardBirth(double power) =>
            signals.Count >= 3 && signals.All(item => item.Values[0] == power);

        static IEnumerator<object> GameValues()
        {
            Place(Beside("BornWith.lfxp"));
            Require(Ok(effect.SetProperty("Power", 8f)), "Before Play: " + effect.LastError);
            Play();
            yield return null;
            Require(HeardBirth(8), "A burst at time 0 has the value: " + string.Join(" ", signals.Select(item => item.Values[0])));
            Require(Ok(effect.Finish(0)), "Finish.");
            for (var frame = 0; frame < 3 && effect.State != LiberaFxEffectState.Finished; ++frame) yield return null;
            Is(LiberaFxEffectState.Finished, "Finish(0)");
            Require(Ok(effect.SetProperty("Power", 16f)), "Between Finish and Play: " + effect.LastError);
            signals.Clear();
            Play();
            yield return null;
            Require(HeardBirth(16), "The next Play has it at time 0.");

            Place(Beside("InitialValues.lfxp"));
            Require(Ok(effect.SetInitialProperty("Rate", .75f)) && Ok(effect.SetProperty("Rate", 2f)), "Both before Play.");
            Play();
            yield return null;
            Require(Read("Heard") == 2, "The game's value goes before the start value: " + Read("Heard"));
            Require(Ok(effect.SetProperty("Rate", 3f)) && Ok(effect.Restart()), "Set while it plays, and Restart.");
            yield return null;
            Require(Read("Heard") == 3, "It stays over Restart.");
            Require(Ok(effect.Stop()), "Stop.");
            Play();
            yield return null;
            Require(Read("Heard") == 3, "It stays over Stop and Play.");
            Require(Ok(effect.Stop()) && Ok(effect.ClearProperty("Rate")), "Clear while nothing plays.");
            Play();
            yield return null;
            Require(Read("Heard") == .75f, "Cleared: the start value again.");
            Require(Ok(effect.SetProperty("Rate", 5f)) && Ok(effect.SetProperty("Lit", false)) && Ok(effect.ClearProperties()), "Clear all.");
            yield return null;
            Require(Read("Heard") == .75f && Read("Lit") == 1, "All of them are cleared.");

            // The plugin reuses the native effect of a stopped object; another object must not meet its values.
            Require(Ok(effect.SetProperty("Rate", 9f)) && Ok(effect.SetProperty("Target", new Vector3(1, 2, 3))) && Ok(effect.Stop()), "A value, then Stop.");
            Place(Beside("InitialValues.lfxp"));
            Play();
            yield return null;
            Require(Read("Heard") == .25f, "A new object starts with the package's value: " + Read("Heard"));

            Require(Ok(effect.Stop()), "Stop.");
            errors.Clear();
            Require(effect.SetProperty("rate", 1f) == NativeResult.NodeNotFound && effect.SetProperty("Heard", 1f) == NativeResult.NodeNotFound &&
                effect.SetProperty("Rate", new Vector3(1, 2, 3)) == NativeResult.InvalidValueType && effect.LastError.Contains("Rate") &&
                effect.LastError.Contains("Float") && effect.LastError.Contains("Vector3"), "Before Play too, a wrong name or type is refused, with the types: " + effect.LastError);
            Require(effect.ClearProperty("rate") == NativeResult.NodeNotFound, "Clear knows the names.");
            var where = new Vector3(3, -4, 5);
            Require(Ok(effect.SetProperty("Target", where)), "A place in the world before Play.");
            Play();
            yield return null;
            Require(effect.TryGetProperty("Target", out Vector3 place) && Vector3.Distance(place, where) < 1e-4f, "It is that place: " + place);

            // Without a package nobody knows the names yet.
            var package = effect.Package;
            Place(null);
            Require(Ok(effect.SetProperty("Rate", 2f)) && Ok(effect.SetProperty("Size", 1f)) && Ok(effect.SetProperty("Nobody", 1f)), "Taken without a package.");
            effect.Package = package;
            var warnings = new List<string>();
            void Hear(string text, string stack, LogType type) { if (type == LogType.Warning) warnings.Add(text); }
            Application.logMessageReceived += Hear;
            Play();
            yield return null;
            var heard = Read("Heard");
            Require(Ok(effect.Restart()), "Restart.");
            Application.logMessageReceived -= Hear;
            Require(heard == 2 && warnings.Count(text => text.Contains("Nobody")) == 1 &&
                warnings.Count(text => text.Contains("Size") && text.Contains("Vector2") && text.Contains("Float")) == 1,
                "What fits is given, and each of the others is told once: " + string.Join("; ", warnings));
        }
    }
}

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #424: what an effect in the scene gives its Input Properties to start with: the ports with the package's Initial values, the
    // Inspector, and the values in play. InitialValues.lfxp: Tests/InitialValueTests.cs. Unreal's Libera.Runtime.InitialValues and
    // Godot's initial_values_smoke check the same.
    public static partial class LiberaGameApiVerification
    {
        static float Read(string name) => effect.TryGetProperty(name, out float value) ? value : -1;

        static IEnumerator<object> InitialValues()
        {
            Place(File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), "InitialValues.lfxp")));
            var ports = effect.GetGameIoPorts().Where(port => port.InitialValue != null).ToList();
            var text = string.Join(" ", ports.Select(port => port.Name + port.Width + (port.IsBool ? "b" : "") + (port.IsColor ? "c" : "")));
            Require(text == "Rate1 Lit1b Tint4c Size2 Offset3 Weights4 Plain1", "The Input Properties before Play: " + text);
            Require(Ok(effect.SetInitialProperty("Rate", .5f)), "A value of its own before Play: " + effect.LastError);
            Require(!Ok(effect.SetInitialProperty("rate", .5f)) && !Ok(effect.SetInitialProperty("Target", new double[] { 1, 2, 3 })) &&
                !Ok(effect.SetInitialProperty("Rate", new double[] { 1, 2 })), "Another name, a place in the world and another type are refused.");
            Play();
            yield return null;
            Require(Read("Heard") == .5f && Read("Lit") == 1, "The effect starts with it, the others with the package's: " + Read("Heard"));
            Require(Ok(effect.SetProperty("Rate", 2f)) && Ok(effect.SetInitialProperty("Rate", .75f)), "Set both.");
            yield return null;
            Require(Read("Heard") == 2, "The game's value counts first.");
            Require(Ok(effect.ClearProperty("Rate")), "Clear.");
            yield return null;
            Require(Read("Heard") == .75f, "Cleared: the effect's own value again.");
            Require(Ok(effect.Stop()), "Stop.");
            Play();
            yield return null;
            Require(Read("Heard") == .75f, "It stays over Stop and Play.");

            // The Inspector, with two effects.
            var first = effect;
            var other = UnityEngine.Object.Instantiate(effect.gameObject).GetComponent<LiberaFxEffect>();
            other.Stop();
            var editor = (LiberaFxEffectEditor)UnityEditor.Editor.CreateEditor(new UnityEngine.Object[] { first, other }, typeof(LiberaFxEffectEditor));
            try
            {
                var rate = editor.Ports().Single(port => port.Name == "Rate");
                Require(editor.Ports().Count == 7 && editor.Own(rate, out var mixed)?[0] == .75 && !mixed, "The Inspector shows the value, and a copy has it too.");
                other.ClearInitialProperty("Rate");
                editor.Own(rate, out mixed);
                Require(mixed, "Two effects with two values.");
                editor.Store(rate, new double[] { .5 });
                yield return null;
                Require(editor.Own(rate, out mixed)?[0] == .5 && !mixed && Read("Heard") == .5f, "Edited: both have it, and the playing effect follows: " + Read("Heard"));
                editor.Store(rate, new double[] { .25 });
                Require(editor.Own(rate, out mixed) == null && !mixed, "The package's own value is no value of the effect.");
                yield return null;
                Require(Read("Heard") == .25f, "Reset: the package's Initial value again.");
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(editor);
                UnityEngine.Object.Destroy(other.gameObject);
            }
        }
    }
}

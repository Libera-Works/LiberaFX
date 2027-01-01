using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #290 (docs/design/game-api.md §9.1), each row of its table: handlers bound to one Signal, and the Output Properties they
    // read. SignalBindings.lfxp: Tests/SignalPropertyTests.cs says what it does. An exception of a handler is only logged, so the
    // handlers note what they read and the script checks it.
    public static partial class LiberaGameApiVerification
    {
        static float Number(LiberaFxGameIoEvent item, string name) => item.TryGetProperty(name, out float value) ? value : -1;

        static void PlaceBindings(string file = "SignalBindings.lfxp") =>
            Place(File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(Fixture("LIBERAFX_UNITY_GAME_API_FIXTURE")), file)));

        static IEnumerator<object> BindsSignals()
        {
            foreach (var part in new[] { ReadsItsStep(), CallsInOrder(), ReadsEveryType(), StopsAndRestarts(), HearsInstances(), HearsParticles() })
                while (part.MoveNext()) yield return null;
        }

        static IEnumerator<object> ReadsItsStep()
        {
            PlaceBindings();
            var ages = new List<float>();
            void Age(LiberaFxGameIoEvent item) => ages.Add(Number(item, "Age"));
            var warnings = new List<string>();
            void Log(string text, string trace, LogType type) { if (type == LogType.Warning) warnings.Add(text); }
            Application.logMessageReceived += Log;
            try
            {
                // Before the package plays any name is taken; the start warns about the one that it does not have.
                Require(Ok(effect.BindSignal("One", Age)) && Ok(effect.BindSignal("Two", Age)) && Ok(effect.BindSignal("Nope", Age)), "Bind before Play: " + effect.LastError);
                Require(effect.BindSignal("One", null) == NativeResult.InvalidArgument, "No handler.");
                Play();
            }
            finally { Application.logMessageReceived -= Log; }
            Require(warnings.Count(text => text.Contains("'Nope'")) == 1, "One warning for a name that is not there: " + string.Join(" ", warnings));
            yield return null;
            Require(ages.Count == 2 && Math.Abs(ages[0] - 1 / 120f) < 1e-6 && Math.Abs(ages[1] - 2 / 120f) < 1e-6,
                "Two steps in one frame: each Signal reads the value of its own step: " + string.Join(", ", ages));
        }

        static IEnumerator<object> CallsInOrder()
        {
            PlaceBindings();
            var order = "";
            void First(LiberaFxGameIoEvent item) => order += "a";
            void Late(LiberaFxGameIoEvent item) => order += "c";
            void Second(LiberaFxGameIoEvent item)
            {
                order += "b";
                effect.UnbindSignal("Pong", First);
                effect.BindSignal("Pong", Late);
            }
            effect.SignalReceived += item => { if (item.Name == "Pong") order += "."; };
            Play();
            Require(Ok(effect.BindSignal("Pong", First)) && Ok(effect.BindSignal("Pong", Second)) && Ok(effect.BindSignal("Pong", First)), "Two handlers, one of them bound twice.");
            Require(effect.BindSignal("pong", First) == NativeResult.NodeNotFound && string.IsNullOrEmpty(effect.LastError), "A name that the effect does not have is a mistake of the caller, and no error of the effect: " + effect.LastError);
            Require(Ok(effect.SendSignal("Ping")) && order == "", "No handler inside the game's call.");
            yield return null;
            Require(order == "ab.", "In the order of binding, then SignalReceived; each once: " + order);
            order = "";
            effect.SendSignal("Ping");
            yield return null;
            Require(order == "bc.", "What a handler binds and unbinds counts from the next event: " + order);
            Require(effect.UnbindSignal("Pong", First) == NativeResult.NodeNotFound && Ok(effect.UnbindSignal("Pong", Late)), "Unbind.");
            order = "";
            Require(Ok(effect.Restart()) && Ok(effect.SendSignal("Ping")), "Restart: " + effect.LastError);
            yield return null;
            Require(order == "b.", "A binding stays over Restart: " + order);
        }

        static IEnumerator<object> ReadsEveryType()
        {
            PlaceBindings();
            var color = new Color(0.25f, 0.5f, 0.75f, 1);
            var place = new Vector3(1, 2, 3);
            var frame = Matrix4x4.TRS(new Vector3(4, 5, 6), Quaternion.Euler(0, 90, 0), new Vector3(1, 2, 3));
            var read = "";
            LiberaFxGameIoEvent kept = null;
            Play();
            Require(Ok(effect.BindSignal("Pong", item =>
            {
                kept = item;
                read = (Number(item, "levelOut") == 2.5f ? "level " : "") +
                    (item.TryGetProperty("onOut", out bool on) && on ? "on " : "") +
                    (item.TryGetProperty("tintOut", out Color tint) && tint == color ? "tint " : "") +
                    (item.TryGetProperty("placeOut", out Vector3 at) && at == place ? "place " : "") +
                    (item.TryGetProperty("frameOut", out Matrix4x4 matrix) && Enumerable.Range(0, 16).All(index => Math.Abs(matrix[index] - frame[index]) < 1e-4f) ? "frame " : "") +
                    (item.TryGetProperty("tintOut", out double[] values) && values.Length == 4 ? "numbers " : "") +
                    (item.TryGetProperty("tintOut", out float _) ? "" : "type ") + (item.TryGetProperty("Nope", out float _) ? "" : "name");
            })), "Bind.");
            Require(Ok(effect.SetProperty("level", 2.5f)) && Ok(effect.SetProperty("on", true)) && Ok(effect.SetProperty("tint", color)) &&
                Ok(effect.SetProperty("place", place)) && Ok(effect.SetProperty("frame", frame)), "Set each type: " + effect.LastError);
            yield return null;
            effect.SendSignal("Ping");
            yield return null;
            Require(read == "level on tint place frame numbers type name", "Each type, another type and no such name: " + read);
            Require(!kept.TryGetProperty("levelOut", out float _), "Nothing after the handler has returned.");
            var old = kept; // the handler keeps the next event too
            var later = "";
            effect.SignalReceived += item =>
            {
                if (item.Name == "Pong") later += (old.TryGetProperty("levelOut", out float _) ? "old " : "") + (Number(item, "levelOut") == 2.5f ? "new" : "");
            };
            effect.SendSignal("Ping");
            yield return null;
            Require(later == "new" && !ReferenceEquals(old, kept), "An old event reads nothing in a later handler, and SignalReceived reads the new one: " + later);
        }

        static IEnumerator<object> StopsAndRestarts()
        {
            PlaceBindings();
            var seen = new List<float>();
            void Stops(LiberaFxGameIoEvent item)
            {
                effect.Stop();
                seen.Add(Number(item, "levelOut"));
            }
            void Reads(LiberaFxGameIoEvent item) => seen.Add(Number(item, "levelOut"));
            Play();
            effect.SetProperty("level", 4f);
            yield return null;
            effect.BindSignal("Pong", Stops);
            effect.BindSignal("Pong", Reads);
            effect.SendSignal("Ping");
            effect.SendSignal("Ping");
            yield return null;
            Is(LiberaFxEffectState.Idle, "Stopped in a handler");
            Require(seen.SequenceEqual(new[] { 4f, 4f }), "After Stop the event still has its values, and the Signal that waited is dropped: " + string.Join(", ", seen));

            // Restart in the handler: the event belongs to the play before, and keeps its values until the handler returns.
            effect.UnbindSignal("Pong", Stops);
            effect.UnbindSignal("Pong", Reads);
            seen.Clear();
            var restarted = NativeResult.NotReady;
            effect.BindSignal("Pong", item =>
            {
                restarted = effect.Restart();
                seen.Add(Number(item, "levelOut"));
            });
            Play();
            effect.SendSignal("Ping");
            yield return null;
            Require(Ok(restarted) && effect.IsPlaying && seen.Count == 1 && seen[0] >= 0, "After Restart the event still has its values: " + restarted + " " + string.Join(", ", seen));
            yield return null;
        }

        // #402, ParticleSignals.lfxp (Tests/ParticleSignalTests.cs): three particles send in one step, each from its own place.
        static IEnumerator<object> HearsParticles()
        {
            errors.Clear();
            PlaceBindings("ParticleSignals.lfxp");
            var heard = new List<LiberaFxGameIoEvent>();
            effect.BindSignal("Hit", heard.Add);
            Play();
            for (var frame = 0; frame < 3; ++frame) yield return null;
            heard.Sort((a, b) => a.Values[0].CompareTo(b.Values[0]));
            Require(heard.Count == 3, "Three Signals of particles: " + heard.Count);
            for (var index = 0; index < 3; ++index)
                Require(heard[index].Values[0] == 2 * (index + 1) && Math.Abs(Vector3.Distance(At(heard[index]), At(heard[0])) - index) < 1e-3f,
                    "Each has the value and the place of its particle: " + heard[index].Values[0] + " at " + At(heard[index]));
        }

        static Vector3 At(LiberaFxGameIoEvent item) => new Vector3((float)item.Position[0], (float)item.Position[1], (float)item.Position[2]);

        static IEnumerator<object> HearsInstances()
        {
            PlaceBindings();
            var heats = new List<float>();
            Play();
            Require(Ok(effect.BindSignal("Report", item => { if (item.InstanceId != 0) heats.Add(Number(item, "Heat")); })), "The Signal of a Spawnable Group: " + effect.LastError);
            effect.SendSignal("Go", 7f);
            effect.SendSignal("Go", 8f);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            effect.SendSignal("Ask");
            var property = 0;
            void Changed(LiberaFxGameIoEvent item) => property = item.TryGetProperty("Age", out float _) ? 2 : 1;
            effect.PropertyChanged += Changed;
            yield return null;
            Require(heats.SequenceEqual(new[] { 7f, 8f }), "Each instance's Signal reads its own value: " + string.Join(", ", heats));
            Require(property == 1, "The event of a property brings no others: " + property);

            // The effect goes in a handler: no crash, and the handlers after it are not called.
            var others = 0;
            effect.BindSignal("Pong", item => UnityEngine.Object.DestroyImmediate(effect.gameObject));
            effect.BindSignal("Pong", item => ++others);
            effect.SendSignal("Ping");
            yield return null;
            Require(!effect && others == 0 && errors.Count == 0, "Destroying the effect in a handler ends its events: " + others + " " + string.Join(" ", errors));
        }
    }
}

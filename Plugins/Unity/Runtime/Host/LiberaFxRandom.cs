using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>Where the random numbers of the game's effects are now. Put it into a save game or a replay and set it again: from
    /// there on the effects look the same.</summary>
    [Serializable]
    public struct LiberaFxRandomState : IEquatable<LiberaFxRandomState>
    {
        public uint gameSeed;
        /// <summary>How many seeds the shared source has given since the game seed was set.</summary>
        public uint counter;
        /// <summary>The same for Truly Random plays while Repeat Everything is on.</summary>
        public uint repeatedCounter;

        public readonly bool Equals(LiberaFxRandomState other) => gameSeed == other.gameSeed && counter == other.counter && repeatedCounter == other.repeatedCounter;
        public override readonly bool Equals(object other) => other is LiberaFxRandomState state && Equals(state);
        public override readonly int GetHashCode() => HashCode.Combine(gameSeed, counter, repeatedCounter);
        public override readonly string ToString() => $"seed {gameSeed}, {counter}, {repeatedCounter}";
    }

    /// <summary>
    /// #416 (docs/design/game-seed.md §4): the random numbers that the effects of the running game share. An effect whose Use Seed is
    /// off and whose Random from is Shared takes the next seed at the Play that starts it. No other effect takes one, and neither
    /// does one with Override Seed. So the same game seed and the same plays in the same order give the same looks. Each run of the
    /// game starts from the same seed until the game sets one. Main thread.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static class LiberaFxRandom
    {
        private static LiberaFxRandomState state;
        private static bool hasSeed, hasStart, toldSource;
        private static Func<uint> source;
        private static uint start, trulyRandomCounter; // of the truly random plays of this process; nothing sets them back

        /// <summary>Truly Random plays come from the game seed too, so that a recording or a bug repeats completely. They still do
        /// not move the shared source.</summary>
        public static bool RepeatEverything { get; set; }

        /// <summary>Starts from this seed: at the start of a match, a level or a replay, before the first effect plays.</summary>
        public static void SetGameSeed(uint seed) => State = new LiberaFxRandomState { gameSeed = seed };

        /// <summary>Set it to go on from a state of before.</summary>
        public static LiberaFxRandomState State
        {
            get
            {
                if (!hasSeed) SetGameSeed(LiberaNative.libera_random_initial_game_seed());
                return state;
            }
            set
            {
                state = value;
                hasSeed = true;
            }
        }

        /// <summary>A random number generator of the game that gives the seeds of the Shared effects, one for each play that asks, in
        /// place of the shared source; null (the default): the shared source, which goes on where it was. Give the effects a generator
        /// of their own: each play moves it. If it throws, that is told once and the shared source gives the seed. A Play call in it
        /// returns Busy. <see cref="State"/> does not contain it: the game saves it.</summary>
        public static Func<uint> Source
        {
            get => source;
            set
            {
                source = value;
                toldSource = false;
            }
        }

        /// <summary>Whether <see cref="Source"/> is being asked now: an effect that it starts would ask it again.</summary>
        internal static bool Asking { get; private set; }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void Begin()
        {
            RepeatEverything = hasSeed = Asking = false;
            Source = null;
        }

        internal static uint NextShared()
        {
            if (source != null)
            {
                Asking = true;
                try
                {
                    return source();
                }
                catch (Exception error)
                {
                    if (!toldSource) Debug.LogWarning("LIBERA FX: LiberaFxRandom.Source gave no seed. The shared source gives the seeds that it does not. " + error);
                    toldSource = true;
                }
                finally
                {
                    Asking = false;
                }
            }
            var now = State;
            var seed = LiberaNative.libera_random_play_seed(now.gameSeed, now.counter);
            unchecked { ++now.counter; }
            state = now;
            return seed;
        }

        internal static uint NextTrulyRandom()
        {
            if (RepeatEverything)
            {
                var now = State;
                var seed = LiberaNative.libera_random_truly_random_seed(now.gameSeed, now.repeatedCounter);
                unchecked { ++now.repeatedCounter; }
                state = now;
                return seed;
            }
            if (!hasStart)
            {
                hasStart = true;
                start = BitConverter.ToUInt32(Guid.NewGuid().ToByteArray(), 0);
                Debug.Log("LIBERA FX: Truly Random starts from " + start + ".");
            }
            return LiberaNative.libera_random_truly_random_seed(start, unchecked(trulyRandomCounter++));
        }
    }
}

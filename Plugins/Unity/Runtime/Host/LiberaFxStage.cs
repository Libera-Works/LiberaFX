using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#574 (docs/design/playback-object.md): the engine's part of a frame of all effects: their inputs, their draws and the calls of the
    /// game's handlers. When they play, end and tell something is decided by Core's stage. The game has one; previews and what is
    /// stepped by hand have another, which tells no State Signals and knows no globals. Main thread.</summary>
    internal sealed unsafe class LiberaFxStage
    {
        private static LiberaFxStage game, preview;
        private static bool drawing; // from the inputs to the draws: no other step begins

        private ulong handle;
        private bool retired;
        private LiberaFxEffect[] effects = new LiberaFxEffect[16]; // by the number that Core knows them by; 0 is nobody
        private readonly Stack<uint> free = new Stack<uint>();
        private uint used = 1;
        private int players;
        private ulong toldWorld; // while handlers run
        private int telling;
        private readonly List<(ulong player, uint user)> leaving = new List<(ulong player, uint user)>();
        private NativeStageItem[] items = new NativeStageItem[16];
        private NativeStageScope[] scopes;
        private int scopeCalls;

        internal static LiberaFxStage Game => game ??= Make(LiberaFxGlobals.States(), LiberaFxGlobals.StoreInUse);
        internal static LiberaFxStage GameInUse => game;
        internal static LiberaFxStage Preview => preview ??= Make(0, 0);

        internal bool IsUsable => handle != 0 && !retired;

        private static LiberaFxStage Make(ulong signals, ulong globals)
        {
            var options = new NativeStageOptions { structSize = (uint)sizeof(NativeStageOptions), signals = signals, globals = globals };
            NativeInstance.Check(LiberaNative.libera_stage_create(&options, out var made));
            return new LiberaFxStage { handle = made };
        }

        /// <summary>The game is over: what still plays tells nothing more, and the stage goes with its last effect.</summary>
        internal static void EndGame()
        {
            var old = game;
            game = null;
            if (old == null) return;
            old.retired = true;
            old.ReleaseWhenEmpty();
        }

        private void ReleaseWhenEmpty()
        {
            if (players != 0 || handle == 0 || !retired && this != preview || drawing || telling != 0) return;
            LiberaNative.libera_stage_release(handle);
            handle = 0;
            if (this == preview) preview = null;
        }

        internal void SetGlobals(ulong globals) => NativeInstance.Check(LiberaNative.libera_stage_set_globals(handle, globals));

        // ---- The effects ----

        internal NativeResult CreatePlayer(LiberaFxEffect effect, out ulong player, out uint user)
        {
            user = free.Count != 0 ? free.Pop() : used++;
            var result = LiberaNative.libera_player_create(handle, user, out player);
            if (result != NativeResult.Ok)
            {
                free.Push(user);
                user = 0;
                return result;
            }
            if (user >= effects.Length) Array.Resize(ref effects, effects.Length * 2);
            effects[user] = effect;
            ++players;
            return result;
        }

        /// <summary>Destroy switches an object off inside the call. From a handler its Gone comes with the next frame, as in every engine.</summary>
        internal void ReleasePlayer(ulong player, uint user)
        {
            if (telling == 0) { Release(player, user); return; }
            LiberaNative.libera_player_drop_events(player);
            leaving.Add((player, user));
        }

        private void ReleaseLeaving()
        {
            if (telling != 0 || leaving.Count == 0) return;
            foreach (var (player, user) in leaving) Release(player, user);
            leaving.Clear();
        }

        private void Release(ulong player, uint user)
        {
            LiberaNative.libera_player_release(player);
            effects[user] = null;
            free.Push(user);
            --players;
            if (leaving.Count == 0) ReleaseWhenEmpty();
        }

        // Null: released since, also when somebody else has the number now.
        private LiberaFxEffect Of(ulong user, ulong player)
        {
            var effect = player != 0 && user < (ulong)effects.Length ? effects[user] : null;
            return effect is object && effect.Player == player ? effect : null;
        }

        internal LiberaFxEffect Find(ulong effectId)
        {
            if (!IsUsable || LiberaNative.libera_stage_find_player(handle, effectId, out var player) != NativeResult.Ok || player == 0) return null;
            foreach (var effect in effects)
                if (effect && effect.Player == player) return effect;
            return null;
        }

        // ---- The frame ----

        internal NativeResult Add(ulong world, LiberaFxEffect effect, double delta, double timeScale)
        {
            var add = new NativeStageAdd { player = effect.Player, delta = delta, timeScale = timeScale };
            return LiberaNative.libera_stage_add(handle, world, &add);
        }

        /// <summary>A frame of the game: also when nothing plays, as it tells what waits.</summary>
        internal NativeResult Frame(ulong world, double worldDelta, LiberaFxSharedSimulation simulation)
        {
            if (!IsUsable) return NativeResult.NotReady;
            if (drawing || telling != 0) return NativeResult.Busy;
            var result = LiberaNative.libera_stage_begin_frame(handle, world, worldDelta, out var list, out var count);
            return result == NativeResult.Ok ? Run(world, list, count, simulation) : result;
        }

        /// <summary>Moves only these effects, also paused ones. Inside a handler the world of the frame that it belongs to is used.</summary>
        internal NativeResult Step(ulong world, ulong* chosen, uint chosenCount, double delta)
        {
            if (!IsUsable) return NativeResult.NotReady;
            if (drawing) return NativeResult.Busy;
            if (telling != 0) world = toldWorld;
            var result = LiberaNative.libera_stage_begin_step(handle, world, chosen, chosenCount, delta, 0, out var list, out var count);
            return result == NativeResult.Ok ? Run(world, list, count, null) : result;
        }

        internal int ItemCount { get; private set; }
        internal LiberaFxEffect ItemEffect(int index) => Of(items[index].user, items[index].player);

        // The game's code can run at each place where Unity's objects are touched (a component beside the effect, a render pipeline), so an
        // effect of the list can be stopped, started again, switched off or gone at each turn: Of and the effect itself look again.
        private NativeResult Run(ulong world, NativeStageItem* list, uint count, LiberaFxSharedSimulation simulation)
        {
            var result = NativeResult.Ok;
            try
            {
                drawing = true;
                try { result = AdvanceAndDraw(list, (int)count, simulation); }
                finally { drawing = false; }
                Tell(world);
            }
            finally
            {
                if (handle != 0) LiberaNative.libera_stage_end_frame(handle);
                ReleaseLeaving();
                ReleaseWhenEmpty();
            }
            return result;
        }

        private NativeResult AdvanceAndDraw(NativeStageItem* list, int count, LiberaFxSharedSimulation simulation)
        {
            if (items.Length < count) items = new NativeStageItem[Math.Max(count, items.Length * 2)];
            for (var index = 0; index < count; ++index) items[index] = list[index];
            ItemCount = count;
            for (var index = 0; index < count; ++index) ItemEffect(index)?.WriteInputs(items[index]);
            if (count != 0) simulation?.BeforeAdvance(this);
            NativeResult result;
            using (LiberaFxEffect.AdvanceMarker.Auto()) result = LiberaNative.libera_stage_advance(handle);
            if (result == NativeResult.Ok)
                for (var index = 0; index < count; ++index) items[index].result = list[index].result;
            if (count != 0) simulation?.AfterAdvance(this, result);
            if (count != 0 && simulation) LiberaFxCpuSpriteBatches.Begin(count > 1); // #265: built once after all of them (End)
            try
            {
                LiberaGpuPool.BeginScope(); // #278: each pool chunk steps once per kernel for all
                try
                {
                    ApplyScopes();
                    if (result == NativeResult.Ok)
                        for (var index = 0; index < count; ++index) ItemEffect(index)?.CompleteFrame(items[index], count);
                }
                finally { LiberaGpuPool.EndScope(); }
            }
            finally
            {
                if (count != 0 && simulation) LiberaFxCpuSpriteBatches.End();
            }
            return result;
        }

        /// <summary>Makes and removes what is drawn for Spawnable instances. player: also what a call has ended just now.</summary>
        internal void ApplyScopes(ulong player = 0)
        {
            if (LiberaNative.libera_stage_scopes(handle, player, out var list, out var count) != NativeResult.Ok || count == 0) return;
            // Core's list ends with the next call of the stage, which what is made here can cause.
            var taken = scopes ?? new NativeStageScope[16];
            scopes = null;
            if (taken.Length < count) taken = new NativeStageScope[Math.Max((int)count, taken.Length * 2)];
            for (var index = 0; index < count; ++index) taken[index] = list[index];
            var call = ++scopeCalls;
            try
            {
                for (var index = 0; index < count; ++index) Of(taken[index].user, taken[index].player)?.ScopeChanged(taken[index], call != scopeCalls);
            }
            finally { scopes = taken; }
        }

        /// <summary>What a step of the debugger brings is told with the next frame.</summary>
        internal void Gather(ulong player) => LiberaNative.libera_stage_gather(handle, player);

        // ---- The handlers of the game ----

        internal bool IsTelling => telling != 0;

        /// <summary>The event that Core gave last is with its handlers: its Output Properties can be read.</summary>
        internal ulong Delivery { get; private set; }
        private ulong deliveries;

        // A handler may do anything: destroy any object, end the game, step an effect by hand. So nothing is kept over it.
        private void Tell(ulong world)
        {
            var item = new NativePlayerEvent { structSize = (uint)sizeof(NativePlayerEvent) };
            var outerWorld = toldWorld;
            var outer = Delivery;
            toldWorld = world;
            ++telling;
            try
            {
                while (IsUsable && LiberaNative.libera_stage_next_event(handle, ref item, out var has) == NativeResult.Ok && has != 0)
                {
                    Delivery = ++deliveries;
                    try { Tell(item); }
                    catch (Exception error) { Debug.LogException(error); }
                    finally { Delivery = 0; }
                }
            }
            finally
            {
                --telling;
                toldWorld = outerWorld;
                Delivery = outer;
            }
        }

        private void Tell(in NativePlayerEvent item)
        {
            var effect = Of(item.user, item.player);
            if (effect is object && !effect)
            {
                LiberaNative.libera_player_drop_events(item.player); // destroyed, and Unity has not told it yet
                effect = null;
            }
            switch (item.kind)
            {
                case LiberaNative.LIBERA_PLAYER_EVENT_STATE: LiberaFxGlobals.TellState(item); break;
                case LiberaNative.LIBERA_PLAYER_EVENT_GLOBAL_SIGNAL: LiberaFxGlobals.TellSignal(item, effect, this); break;
                case LiberaNative.LIBERA_PLAYER_EVENT_INSTANCE: effect?.TellInstance(item); break;
                case LiberaNative.LIBERA_PLAYER_EVENT_SIGNAL:
                case LiberaNative.LIBERA_PLAYER_EVENT_PROPERTY: effect?.TellGameIo(item, this); break;
                case LiberaNative.LIBERA_PLAYER_EVENT_ERROR: effect?.TellError(item, NativePlayer.EventMessage(handle)); break;
                case LiberaNative.LIBERA_PLAYER_EVENT_FINISHED: effect?.TellFinished(item); break;
            }
        }

        internal NativeResult EventProperty(string name, out double[] values)
        {
            values = null;
            if (name == null) return NativeResult.InvalidArgument;
            var lanes = stackalloc double[16];
            uint width;
            NativeResult result;
            fixed (byte* text = LiberaFxPackageNames.Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                result = LiberaNative.libera_stage_event_property(handle, text, lanes, out width);
            if (result != NativeResult.Ok) return result;
            values = new double[Math.Min(width, 16u)];
            for (var index = 0; index < values.Length; ++index) values[index] = lanes[index];
            return result;
        }
    }
}

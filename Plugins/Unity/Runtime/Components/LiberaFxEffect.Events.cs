using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // #290: a Signal or a changed Output Property, after the frame that sent it.
        internal void TellGameIo(in NativePlayerEvent told, LiberaFxStage from)
        {
            if (told.kind == LiberaNative.LIBERA_PLAYER_EVENT_PROPERTY && PropertyChanged == null) return;
            var sender = host;
            if (sender == null || sender.HandleOrZero != told.host)
            {
                sender = new NativeSpawnableHost(told.host); // of a play that a handler has ended
                sender.GiveToPlayer();
            }
            // Nobody listens: only a script action of the effect itself that is not bound has something to say.
            if (told.kind == LiberaNative.LIBERA_PLAYER_EVENT_SIGNAL && SignalReceived == null && (signalBindings == null || signalBindings.Count == 0) &&
                (told.gameIo.instanceId != 0 || sender.GetEventPort(told.gameIo, out var port) == NativeResult.Ok && !IsScriptAction(port.Text))) return;
            var result = sender.MakeEvent(told.gameIo, out var item);
            if (result != NativeResult.Ok)
            {
                Report(result, "Native Game I/O event read failed: " + result + ".");
                return;
            }
            item.Effect = this;
            item.EffectId = told.effectId;
            item.InstanceNumber = told.instanceNumber;
            item.Stage = from;
            item.Delivery = from.Delivery;
            item.Basis = sender.CoordinateBasis;
            InvokeScriptAction(item);
            if (!this) return;
            InvokeSignalBindings(item);
            InvokeGameIoEvent(item);
        }

        internal void TellInstance(in NativePlayerEvent told)
        {
            if (HostEventReceived != null) InvokeHostEvent(NativeInstance.NativeSpawnableHostBase.MakeEvent(told.lifecycle));
        }

        // What the engine's part found wrong says more than Core's name of the result.
        internal void TellError(in NativePlayerEvent told, string message) =>
            InvokeError(told.result, told.play == PlayState.play && !string.IsNullOrEmpty(LastError) ? LastError : message);

        // Local Field: a live scope by template (null = the root) and instance id.
        private LiberaFxRenderScope FindLiveScope(string container, ulong instance)
        {
            if (container == null) return rootRenderScope;
            var template = new LiberaFxTemplateKey(Guid.Parse(container));
            foreach (var scope in instanceScopes)
                if (scope != null && scope.InstanceId == instance && new LiberaFxTemplateKey(scope.ContainerIdBytes).Equals(template)) return scope;
            return null;
        }

        private int InstanceScopeCount
        {
            get
            {
                var count = 0;
                foreach (var scope in instanceScopes) if (scope != null) ++count;
                return count;
            }
        }

        // An instance began or ended, in the order in which they did. late: the game has called something since the list was made.
        internal void ScopeChanged(in NativeStageScope change, bool late)
        {
            var current = host;
            if (current == null || rootFinished || PlayState.play != change.play) return;
            var slot = (int)change.slot;
            try
            {
                if (slot < instanceScopes.Count) ReleaseScope(slot);
                if (change.began == 0) return;
                var scope = MakeScope(current, change.@event, late);
                if (scope == null) return;
                if (host != current)
                {
                    scope.Dispose();
                    return;
                }
                while (instanceScopes.Count <= slot) instanceScopes.Add(null);
                instanceScopes[slot] = scope;
            }
            catch (Exception error)
            {
                if (host == current) FailPlayback(NativeResult.InternalError, "Could not create or retire render scope: " + error.Message);
            }
        }

        private unsafe LiberaFxRenderScope MakeScope(NativeSpawnableHost current, NativeSpawnableHostEvent item, bool late)
        {
            var templateId = new LiberaFxTemplateKey(new ReadOnlySpan<byte>(item.containerId, 16));
            if (!prepared.templates.TryGetValue(templateId, out var definition))
                throw new InvalidOperationException("Spawn event references unknown template " + templateId + ".");
            if (late && current.ReadScopeEmissionEnd(definition.containerId, item.instanceId, out _) == NativeResult.InvalidHandle) return null; // gone since
            var scope = PlayAgain(definition, item.instanceId, item.time, item.parentInstanceId, current) ?? LiberaFxRenderScope.CreatePending(transform, definition, false,
                definition.containerId, item.instanceId, item.time, item.seed, suppressPreviewDebugDraw,
                renderStatistics, current.CoordinateBasis, item.parentInstanceId, FindLiveScope, current, gpuFrames, playedPackage);
            if (scope == null) return null;
            try
            {
                scope.Initialize(current);
                CountMissingRenderers(current, definition); // #302
                return scope;
            }
            catch
            {
                scope.Dispose();
                throw;
            }
        }

        private static bool IsWholeEffect(byte[] containerId, ulong instanceId)
        {
            if (instanceId != 0 || containerId == null || containerId.Length != 16)
            {
                return false;
            }
            foreach (var value in containerId)
            {
                if (value != 0)
                {
                    return false;
                }
            }
            return true;
        }

        private unsafe void UpdateRenderScopes(NativeSpawnableHost current, double time)
        {
            var frames = gpuFrames; // the game can stop or restart the effect meanwhile
            if (frames == null || rootRenderScope == null) return;
            var frame = frames.Take(current);
            try
            {
                // What came back from the graphics card goes to the host first, with where its systems stand now: then their steps ask again.
                rootRenderScope?.PlaceSources(current);
                foreach (var scope in instanceScopes) scope?.PlaceSources(current);
                NativeInstance.Check(current.Core.PublishGpuSources());
                drawVisibility.BeginFrame((ulong)Time.frameCount, skipUnseenDraws);
                rootRenderScope?.SetVisibility(drawVisibility, skipUnseenDraws);
                rootRenderScope?.Update(current, time, frame);
                for (var slot = 0; host == current && slot < instanceScopes.Count; ++slot)
                {
                    var scope = instanceScopes[slot];
                    if (scope == null) continue;
                    scope.SetVisibility(drawVisibility, skipUnseenDraws);
                    scope.Update(current, time, frame);
                }
            }
            finally { frames.Give(frame); }
        }

        // The play cannot begin or go on. The Error event comes with the frame, and then the end.
        private unsafe NativeResult FailPlayback(NativeResult result, string message, NativeSpawnableHost candidate = null)
        {
            candidate ??= host;
            KeepPreviewReport(candidate, result);
            LeaveDebugger();
            fixed (byte* text = LiberaFxPackageNames.Text(message ?? "", default, System.Text.Encoding.UTF8))
                LiberaNative.libera_player_fail(player, result, text);
            LastError = message ?? NativePlayer.LastError(player);
            waitingForLibraries = false;
            DropPlayback();
            DropRestingScopes(); // what failed is made again
            if (candidate != null && !candidate.IsLent) candidate.Dispose();
            Debug.LogError("LIBERA FX " + name + " does not play: " + LastError, this);
            return result;
        }

        // What the engine made for the play. Core has its host.
        private void DropPlayback()
        {
            LeaveDebugger();
            if (host != null) LiberaFxGameTags.Forget(this); // #289
            host = null;
            pauseAfterDebug = null;
            pausedInDebug = false;
            rootFinished = effectForced = false;
            ReleaseAllScopes();
            ReleaseDefinitions();
        }

        // #439: what Core described and copied for this play is native memory. The scopes that read it are gone.
        private void ReleaseDefinitions()
        {
            prepared?.Dispose();
            prepared = null;
        }

        private LiberaGpuFrames gpuFrames; // while there are scopes; without a GPU system it stays for the next play

        // #388: the scopes that have ended and can play again (LiberaFxRenderScope.Rest), by what they were made of: an object that plays one
        // effect after the other makes them once. They go with the object, or when it plays other draws.
        private readonly Dictionary<LiberaFxPreparedScope, Stack<LiberaFxRenderScope>> restingScopes = new Dictionary<LiberaFxPreparedScope, Stack<LiberaFxRenderScope>>();
        private LiberaFxPreparedDraws restingOf;

        internal int RestingScopesForTest
        {
            get
            {
                var count = 0;
                foreach (var scopes in restingScopes.Values) count += scopes.Count;
                return count;
            }
        }

        private void EndScope(LiberaFxRenderScope scope)
        {
            if (scope == null) return;
            if (!inGame || prepared == null || !scope.Rest())
            {
                scope.Dispose();
                return;
            }
            restingOf ??= prepared.Lease();
            if (!restingScopes.TryGetValue(scope.Definition, out var scopes)) restingScopes.Add(scope.Definition, scopes = new Stack<LiberaFxRenderScope>());
            scopes.Push(scope);
        }

        // Null: there is none.
        private LiberaFxRenderScope PlayAgain(LiberaFxPreparedScope definition, ulong instance, double time, ulong parentInstance, NativeSpawnableHost current)
        {
            if (!restingScopes.TryGetValue(definition, out var scopes)) return null;
            while (scopes.Count != 0)
            {
                var scope = scopes.Pop();
                try
                {
                    if (scope.PlayAgain(instance, time, parentInstance, current)) return scope;
                }
                catch
                {
                    scope.Dispose();
                    throw;
                }
                scope.Dispose();
            }
            return null;
        }

        private void DropRestingScopes()
        {
            foreach (var scopes in restingScopes.Values)
                foreach (var scope in scopes) scope.Dispose();
            restingScopes.Clear();
            restingOf?.Dispose();
            restingOf = null;
        }

        private void ReleaseAllScopes()
        {
            var root = rootRenderScope;
            rootRenderScope = null;
            EndScope(root);
            for (var slot = 0; slot < instanceScopes.Count; ++slot) ReleaseScope(slot);
            if (gpuFrames == null || gpuFrames.Unused) return;
            gpuFrames.Dispose();
            gpuFrames = null;
        }

        private void ReleaseScope(int slot)
        {
            var scope = instanceScopes[slot];
            instanceScopes[slot] = null;
            EndScope(scope);
        }

        // A call was refused, and the effect goes on.
        private NativeResult Report(NativeResult result, string message)
        {
            Debug.LogWarning("LIBERA FX " + name + ": " + message, this);
            return result;
        }

        private void InvokeHostEvent(SpawnableHostEvent item)
        {
            var handlers = HostEventReceived;
            if (handlers == null) return;
            foreach (Action<SpawnableHostEvent> handler in handlers.GetInvocationList())
            {
                try { handler(item); }
                catch (Exception error) { Debug.LogException(error, this); }
            }
        }

        private void InvokeGameIoEvent(LiberaFxGameIoEvent item)
        {
            var handlers = item.Kind == OutputSignalKind ? SignalReceived : PropertyChanged;
            if (handlers == null) return;
            foreach (Action<LiberaFxGameIoEvent> handler in handlers.GetInvocationList())
            {
                if (!this) return; // a handler destroyed the effect
                try { handler(item); }
                catch (Exception error) { Debug.LogException(error, this); }
            }
        }

        private void InvokeError(NativeResult result, string message)
        {
            var handlers = Error;
            if (handlers == null) return;
            foreach (Action<NativeResult, string> handler in handlers.GetInvocationList())
            {
                try { handler(result, message); }
                catch (Exception error) { Debug.LogException(error, this); }
            }
        }
    }
}

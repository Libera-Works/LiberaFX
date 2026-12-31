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
                var scope = MakeScope(current, NativeInstance.NativeSpawnableHostBase.MakeEvent(change.@event), late);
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

        private LiberaFxRenderScope MakeScope(NativeSpawnableHost current, SpawnableHostEvent item, bool late)
        {
            var templateId = new LiberaFxTemplateKey(item.ContainerId);
            if (!templateDefinitions.TryGetValue(templateId, out var definition))
                throw new InvalidOperationException("Spawn event references unknown template " + templateId + ".");
            if (late && current.ReadScopeEmissionEnd(item.ContainerId, item.InstanceId, out _) == NativeResult.InvalidHandle) return null; // gone since
            // InvalidHandle means the scope is gone; NodeNotFound and other
            // errors remain visible when Initialize reads the actual binding.
            foreach (var gpu in definition.gpuPrograms)
            {
                if (gpu.spawnRateNodeBytes == null) continue;
                var state = current.ReadChildValue(item.ContainerId, item.InstanceId,
                    gpu.spawnRateNodeBytes, out _);
                if (state == NativeResult.InvalidHandle) return null;
                if (state != NativeResult.Ok)
                    throw new InvalidOperationException("GPU spawn rate source could not be read: " + state + ".");
            }
            var scope = LiberaFxRenderScope.CreatePending(transform, definition, false,
                item.ContainerId, item.InstanceId, item.Time, item.Seed, suppressPreviewDebugDraw,
                renderStatistics, current.CoordinateBasis, item.ParentInstanceId, FindLiveScope, current);
            try
            {
                scope.QualityTier = GpuQualityTier();
                scope.Initialize(current, EffectTime);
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

        private void UpdateRenderScopes(NativeSpawnableHost current, double time)
        {
            // What came back from the graphics card goes to the host first, with where its systems stand now: then their steps ask again.
            rootRenderScope?.PlaceSources(current);
            foreach (var scope in instanceScopes) scope?.PlaceSources(current);
            NativeInstance.Check(current.Core.PublishGpuSources());
            var tier = GpuQualityTier();
            if (rootRenderScope != null)
            {
                rootRenderScope.QualityTier = tier;
                rootRenderScope.SetVisibility(drawVisibility, skipUnseenDraws);
            }
            rootRenderScope?.Update(current, time);
            for (var slot = 0; host == current && slot < instanceScopes.Count; ++slot)
            {
                var scope = instanceScopes[slot];
                if (scope == null) continue;
                scope.QualityTier = tier;
                scope.SetVisibility(drawVisibility, skipUnseenDraws);
                scope.Update(current, time);
            }
        }

        // #109: the tier GPU Scalability reads, as the CPU nodes read it: a Known tier, otherwise -1 (High).
        private int GpuQualityTier()
        {
            var snapshot = ReadHostQuality();
            if (snapshot.Availability == HostQualityAvailability.Known) return (int)snapshot.Tier;
            return host?.QualityTier() ?? -1; // #146: the project's default tier baked into the package, else High
        }

        // The play cannot begin or go on. The Error event comes with the frame, and then the end.
        private unsafe NativeResult FailPlayback(NativeResult result, string message, NativeSpawnableHost candidate = null)
        {
            LastError = message;
            candidate ??= host;
            KeepPreviewReport(candidate, result);
            LeaveDebugger();
            fixed (byte* text = LiberaFxPackageNames.Text(message, default, System.Text.Encoding.UTF8))
                LiberaNative.libera_player_fail(player, result, text);
            waitingForLibraries = false;
            DropPlayback();
            if (candidate != null && !candidate.IsLent) candidate.Dispose();
            Debug.LogError("LiberaFx playback failed: " + message, this);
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
            rootDefinition?.procedural?.Dispose();
            foreach (var template in templateDefinitions.Values) template.procedural?.Dispose();
            rootDefinition = null;
            templateDefinitions.Clear();
        }

        private void ReleaseAllScopes()
        {
            var root = rootRenderScope;
            rootRenderScope = null;
            root?.Dispose();
            for (var slot = 0; slot < instanceScopes.Count; ++slot) ReleaseScope(slot);
        }

        private void ReleaseScope(int slot)
        {
            var scope = instanceScopes[slot];
            instanceScopes[slot] = null;
            scope?.Dispose();
        }

        private NativeResult Report(NativeResult result, string message)
        {
            LastError = message;
            Debug.LogError("LiberaFx playback error: " + message, this);
            InvokeError(result, message);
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

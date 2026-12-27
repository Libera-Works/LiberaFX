using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // FinishFrame sets it: what a handler caused in an effect's last frame has no further advance to come with.
        private bool lastGameIoWaits;

        /// <summary>Reads Core's events. #290: Output Signals and changed Output Properties reach the game after an advance, never
        /// inside one of the game's own calls. Until then they stay in Core's queue: an event's Output Properties can be read
        /// only up to the first advance after it was popped.</summary>
        private void DrainEvents(NativeSpawnableHost current, bool afterAdvance = false)
        {
            if (!current.HasDeliveries)
            {
                if (eventDrainDepth == 0) cancelledBatchScopes.Clear();
                return;
            }
            ++eventDrainDepth;
            try
            {
                DrainEventBatch(current);
                if (afterAdvance) DeliverGameIo(current);
            }
            finally
            {
                if (--eventDrainDepth == 0) cancelledBatchScopes.Clear();
            }
        }

        private void DrainEventBatch(NativeSpawnableHost current)
        {
            List<SpawnableHostEvent> events = null; // most frames have none; not shared, as handlers can come back here
            while (host == current)
            {
                var result = current.PopEvent(out var item);
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Native lifecycle event read failed: " + result + ".", current);
                    return;
                }
                if (item == null) break;
                (events ??= new List<SpawnableHostEvent>()).Add(item);
            }
            if (events != null) ProcessHostEventBatch(current, events);
        }

        // The batch is complete before the first handler runs: what a handler causes comes after the next advance.
        private void DeliverGameIo(NativeSpawnableHost current)
        {
            List<LiberaFxGameIoEvent> batch = null;
            while (host == current && !effectForced)
            {
                var result = current.PopGameIoEvent(out var ioEvent);
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Native Game I/O event read failed: " + result + ".", current);
                    return;
                }
                if (ioEvent == null) break;
                (batch ??= new List<LiberaFxGameIoEvent>()).Add(ioEvent);
            }
            if (batch == null) return;
            if (inGame) LiberaFxGlobals.DeliverStates(); // #352: that it is hidden or paused comes before its Signals
            if (host != current) return;
            var outer = deliveringHost;
            deliveringHost = current;
            ++deliveryDepth;
            try
            {
                foreach (var item in batch)
                {
                    if (host != current || effectForced) return;
                    // A handler forced this instance: that takes back what it has sent, as in Core's own queue.
                    if (cancelledBatchScopes.Count != 0 && cancelledBatchScopes.Contains(new LiberaFxScopeKey(item.ContainerId, item.InstanceId))) continue;
                    item.Reader = current;
                    item.Effect = this;
                    item.EffectId = item.Native.EffectId;
                    item.InstanceNumber = item.Native.InstanceNumber;
                    try
                    {
                        InvokeScriptAction(item, current);
                        if (host != current || effectForced) return;
                        InvokeSignalBindings(item);
                        InvokeGameIoEvent(item);
                    }
                    finally { item.Reader = null; }
                }
            }
            finally
            {
                deliveringHost = outer;
                if (--deliveryDepth == 0) DropHeldHost();
            }
        }

        private void DeliverAfterFinish(NativeSpawnableHost current)
        {
            if (!lastGameIoWaits) return;
            lastGameIoWaits = false;
            LiberaFxGlobals.HandOver(current);
            DrainEvents(current, true);
        }

        private void ProcessHostEventBatch(NativeSpawnableHost current, List<SpawnableHostEvent> events)
        {
            HashSet<LiberaFxScopeKey> terminalScopes = null; // only a batch in which an instance ends has them
            var wholeEffectTerminated = false;
            try
            {
                foreach (var item in events)
                    if (item.Kind == ForceTerminatedEvent && IsWholeEffect(item))
                        wholeEffectTerminated = true;
                    else if (item.Kind == StopEvent || item.Kind == DestroyEvent || item.Kind == ForceTerminatedEvent)
                        (terminalScopes ??= new HashSet<LiberaFxScopeKey>()).Add(new LiberaFxScopeKey(item.ContainerId, item.InstanceId));
            }
            catch (Exception error)
            {
                FailPlayback(NativeResult.InternalError,
                    "Could not identify a native render scope: " + error.Message, current);
                return;
            }

            foreach (var item in events)
            {
                if (host != current) return;
                if (item.Kind != ForceTerminatedEvent &&
                    (effectForced || cancelledBatchScopes.Contains(new LiberaFxScopeKey(item.ContainerId, item.InstanceId))))
                    continue;
                try
                {
                    var skipSpawn = item.Kind == SpawnEvent &&
                        (wholeEffectTerminated || terminalScopes != null && terminalScopes.Contains(new LiberaFxScopeKey(item.ContainerId, item.InstanceId)));
                    ProcessHostEvent(current, item, skipSpawn);
                }
                catch (Exception error)
                {
                    FailPlayback(NativeResult.InternalError,
                        "Could not create or retire render scope: " + error.Message, current);
                    return;
                }
                if (host != current) return;
                InvokeHostEvent(item);
                if (host != current) return;
            }
        }

        // Local Field: a live scope by template (null = the root) and instance id.
        private LiberaFxRenderScope FindLiveScope(string container, ulong instance)
        {
            if (container == null) return rootRenderScope;
            var key = new LiberaFxScopeKey(new LiberaFxTemplateKey(Guid.Parse(container)), instance);
            return instanceScopes.TryGetValue(key, out var scope) ? scope : null;
        }

        private void ProcessHostEvent(NativeSpawnableHost current, SpawnableHostEvent item, bool skipSpawn)
        {
            if (item.Kind == ForceTerminatedEvent && IsWholeEffect(item))
            {
                effectForced = rootFinished = true;
                ReleaseAllScopes(); // includes every GPU owner
                return;
            }
            if (item.Kind == SignalEvent) return;
            var scopeKey = new LiberaFxScopeKey(item.ContainerId, item.InstanceId);
            if (item.Kind == SpawnEvent)
            {
                if (skipSpawn) return;
                var templateId = new LiberaFxTemplateKey(item.ContainerId);
                if (!templateDefinitions.TryGetValue(templateId, out var definition))
                    throw new InvalidOperationException("Spawn event references unknown template " + templateId + ".");
                // The events are read after the advance: a native child that ended in it can be finalized before its
                // Spawn is read here.
                // InvalidHandle means the scope is gone; NodeNotFound and other
                // errors remain visible when Initialize reads the actual binding.
                foreach (var gpu in definition.gpuPrograms)
                {
                    if (gpu.spawnRateNodeBytes == null) continue;
                    var state = current.ReadChildValue(item.ContainerId, item.InstanceId,
                        gpu.spawnRateNodeBytes, out _);
                    if (state == NativeResult.InvalidHandle) return;
                    if (state != NativeResult.Ok)
                        throw new InvalidOperationException("GPU spawn rate source could not be read: " + state + ".");
                }
                if (instanceScopes.ContainsKey(scopeKey))
                    throw new InvalidOperationException("Duplicate active Spawn event for instance " + item.InstanceId + ".");
                var scope = LiberaFxRenderScope.CreatePending(transform, definition, false,
                    item.ContainerId, item.InstanceId, item.Time, item.Seed, suppressPreviewDebugDraw,
                    renderStatistics, current.CoordinateBasis, item.ParentInstanceId, FindLiveScope, current);
                try
                {
                    scope.QualityTier = GpuQualityTier();
                    scope.Initialize(current, elapsed);
                    instanceScopes.Add(scopeKey, scope);
                    CountMissingRenderers(current, definition); // #302
                }
                catch
                {
                    scope.Dispose();
                    throw;
                }
            }
            else if (item.Kind == StopEvent || item.Kind == DestroyEvent || item.Kind == ForceTerminatedEvent)
            {
                // Stop values may already be finalized; release without reading them.
                // Destroy is a natural completion notification, not a synthetic Stop.
                if (item.Kind == ForceTerminatedEvent) cancelledBatchScopes.Add(scopeKey);
                ReleaseChildScope(scopeKey);
            }
            else throw new InvalidOperationException("Unknown native lifecycle event kind " + item.Kind + ".");
        }

        private static bool IsWholeEffect(SpawnableHostEvent item) =>
            IsWholeEffect(item.ContainerId, item.InstanceId);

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

        private void UpdateRenderScopes(NativeSpawnableHost current)
        {
            var tier = GpuQualityTier();
            if (rootRenderScope != null)
            {
                rootRenderScope.QualityTier = tier;
                rootRenderScope.SetVisibility(drawVisibility, skipUnseenDraws);
            }
            rootRenderScope?.Update(current, elapsed);
            if (host != current) return;
            if (instanceScopes.Count == 0) return;
            // An update may start or end instances, so it goes through a copy; the list is kept for the next frame (#388).
            var scopes = updatedScopes ?? new List<LiberaFxRenderScope>();
            updatedScopes = null;
            foreach (var pair in instanceScopes) scopes.Add(pair.Value);
            try
            {
                foreach (var scope in scopes)
                {
                    if (host != current) return;
                    scope.QualityTier = tier;
                    scope.SetVisibility(drawVisibility, skipUnseenDraws);
                    scope.Update(current, elapsed);
                }
            }
            finally
            {
                scopes.Clear();
                updatedScopes = scopes;
            }
        }
        private List<LiberaFxRenderScope> updatedScopes;

        // #109: the tier GPU Scalability reads, as the CPU nodes read it: a Known tier, otherwise -1 (High).
        private int GpuQualityTier()
        {
            var snapshot = ReadHostQuality();
            if (snapshot.Availability == HostQualityAvailability.Known) return (int)snapshot.Tier;
            return host?.QualityTier() ?? -1; // #146: the project's default tier baked into the package, else High
        }

        private NativeResult FailPlayback(NativeResult result, string message,
            NativeInstance.NativeSpawnableHostBase candidate)
        {
            LastError = message;
            failed = true;
            KeepPreviewReport(candidate, result);
            ClosePlay(LiberaFxFinishReason.Failed);
            if (candidate != null)
            {
                if (candidate == host && debugging)
                {
                    candidate.DetachDebugger();
                    debugging = debugPending = false;
                }
                LiberaFxGlobals.EndPlay(candidate, LiberaFxGoneReason.Failed); // #352
                for (var attempt = 0; attempt < 16; ++attempt)
                {
                    var stop = candidate.Stop();
                    if (stop != NativeResult.QueueRejected) break;
                }
            }
            if (host == candidate) host = null;
            LiberaFxGlobals.Leave(candidate);
            ReleaseAllScopes();
            candidate?.Dispose();
            ReleaseDefinitions();
            rootFinished = false;
            effectForced = false;
            elapsed = 0;
            Debug.LogError("LiberaFx playback failed: " + message, this);
            InvokeError(result, message);
            return result;
        }

        private void ReleasePlayback(NativeInstance.NativeSpawnableHostBase current)
        {
            if (host == current)
            {
                host = null;
                debugging = debugPending = false;
                LiberaFxGameTags.Forget(this); // #289
            }
            ReleaseAllScopes();
            ReleaseDefinitions();
            KeepPreviewReport(current, NativeResult.Ok);
            ClosePlay(EndReason);
            ReleaseHost(current);
            elapsed = 0;
            rootFinished = false;
            effectForced = false;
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
            var children = new List<LiberaFxRenderScope>(instanceScopes.Values);
            rootRenderScope = null;
            instanceScopes.Clear();
            root?.Dispose();
            foreach (var child in children) child.Dispose();
        }

        private void ReleaseChildScope(LiberaFxScopeKey key)
        {
            if (!instanceScopes.TryGetValue(key, out var scope)) return;
            instanceScopes.Remove(key);
            scope.Dispose();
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

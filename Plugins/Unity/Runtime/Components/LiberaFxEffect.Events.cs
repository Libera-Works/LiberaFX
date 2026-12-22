using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // #290: Output Signals and Output Properties reach the game with a completed advance, never inside one of the game's
        // own calls. They wait here and not in Core's queue: a full queue there rejects a Signal in the middle of its graph.
        private const int MaxWaitingGameIo = 8192;
        private Queue<(long order, LiberaFxGameIoEvent item)> waitingGameIo = new Queue<(long, LiberaFxGameIoEvent)>();
        private long gameIoOrder;

        /// <summary>Reads Core's events. completedAdvance: an advance has completed, so the game gets what waits.</summary>
        private void DrainEvents(NativeSpawnableHost current, bool completedAdvance = false)
        {
            ++eventDrainDepth;
            try
            {
                DrainEventBatch(current);
                if (completedAdvance) DeliverGameIo(current);
            }
            finally
            {
                if (--eventDrainDepth == 0) cancelledBatchScopes.Clear();
            }
        }

        private void DrainEventBatch(NativeSpawnableHost current)
        {
            var events = new List<SpawnableHostEvent>();
            while (host == current)
            {
                var result = current.PopEvent(out var item);
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Native lifecycle event read failed: " + result + ".", current);
                    return;
                }
                if (item == null) break;
                events.Add(item);
            }
            ProcessHostEventBatch(current, events);
            if (host != current) return;
            while (host == current && !effectForced && waitingGameIo.Count < MaxWaitingGameIo)
            {
                var result = current.PopGameIoEvent(out var ioEvent);
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Native Game I/O event read failed: " + result + ".", current);
                    return;
                }
                if (ioEvent == null) break;
                waitingGameIo.Enqueue((gameIoOrder++, ioEvent));
            }
        }

        // What a handler causes gets a later number and comes with the next completed advance.
        private void DeliverGameIo(NativeSpawnableHost current)
        {
            var end = gameIoOrder;
            while (host == current && !effectForced && waitingGameIo.Count != 0 && waitingGameIo.Peek().order < end)
            {
                var item = waitingGameIo.Dequeue().item;
                InvokeScriptAction(item, current);
                if (host != current || effectForced) break;
                InvokeGameIoEvent(item);
            }
            if (host == current && effectForced) waitingGameIo.Clear(); // as Core empties its own queue
        }

        // A finished effect has no further advance: what its last Signals sent comes in the next frame.
        private void DeliverAfterFinish(NativeSpawnableHost current)
        {
            if (waitingGameIo.Count != 0) DrainEvents(current, true);
        }

        // A force takes back what the instance has sent and the game has not got yet, as in Core.
        private void ForgetGameIoOf(string scopeKey)
        {
            if (waitingGameIo.Count == 0) return;
            var kept = new Queue<(long, LiberaFxGameIoEvent)>();
            foreach (var entry in waitingGameIo)
                if (ScopeKey(entry.item.ContainerId, entry.item.InstanceId) != scopeKey) kept.Enqueue(entry);
            waitingGameIo = kept;
        }

        private void ProcessHostEventBatch(NativeSpawnableHost current, List<SpawnableHostEvent> events)
        {
            var terminalScopes = new HashSet<string>(StringComparer.Ordinal);
            var wholeEffectTerminated = false;
            try
            {
                foreach (var item in events)
                    if (item.Kind == ForceTerminatedEvent && IsWholeEffect(item))
                        wholeEffectTerminated = true;
                    else if (item.Kind == StopEvent || item.Kind == DestroyEvent || item.Kind == ForceTerminatedEvent)
                        terminalScopes.Add(ScopeKey(item.ContainerId, item.InstanceId));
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
                    (effectForced || cancelledBatchScopes.Contains(ScopeKey(item.ContainerId, item.InstanceId))))
                    continue;
                try
                {
                    var skipSpawn = item.Kind == SpawnEvent &&
                        (wholeEffectTerminated || terminalScopes.Contains(ScopeKey(item.ContainerId, item.InstanceId)));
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
            var template = Guid.Parse(container);
            foreach (var scope in instanceScopes.Values)
                if (scope.InstanceId == instance && Guid.TryParse(GuidFromBigEndian(scope.ContainerIdBytes), out var id) && id == template)
                    return scope;
            return null;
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
            var scopeKey = ScopeKey(item.ContainerId, item.InstanceId);
            if (item.Kind == SpawnEvent)
            {
                if (skipSpawn) return;
                var templateId = GuidFromBigEndian(item.ContainerId);
                if (!templateDefinitions.TryGetValue(templateId, out var definition))
                    throw new InvalidOperationException("Spawn event references unknown template " + templateId + ".");
                // A bounded event queue can split Spawn and Stop across batches.
                // The native child can already be finalized before its Stop is read.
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
                    renderStatistics, current.CoordinateBasis, item.ParentInstanceId, FindLiveScope);
                try
                {
                    scope.QualityTier = GpuQualityTier();
                    scope.Initialize(current, elapsed);
                    instanceScopes.Add(scopeKey, scope);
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
                if (item.Kind == ForceTerminatedEvent)
                {
                    cancelledBatchScopes.Add(scopeKey);
                    ForgetGameIoOf(scopeKey);
                }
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
            var scopes = new List<LiberaFxRenderScope>(instanceScopes.Values);
            foreach (var scope in scopes)
            {
                if (host != current) return;
                scope.QualityTier = tier;
                scope.SetVisibility(drawVisibility, skipUnseenDraws);
                scope.Update(current, elapsed);
            }
        }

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
            if (candidate != null)
            {
                if (candidate == host && debugging)
                {
                    candidate.DetachDebugger();
                    debugging = debugPending = false;
                }
                for (var attempt = 0; attempt < 16; ++attempt)
                {
                    var stop = candidate.Stop();
                    if (stop != NativeResult.QueueRejected) break;
                }
            }
            if (host == candidate)
            {
                host = null;
                waitingGameIo.Clear();
            }
            ReleaseAllScopes();
            candidate?.Dispose();
            templateDefinitions.Clear();
            skeletalPoseSources.Clear();
            sourceInitialAdvancePending = false;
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
                waitingGameIo.Clear();
                LiberaFxGameTags.Forget(this); // #289
            }
            ReleaseAllScopes();
            templateDefinitions.Clear();
            skeletalPoseSources.Clear();
            sourceInitialAdvancePending = false;
            current?.Dispose();
            elapsed = 0;
            rootFinished = false;
            effectForced = false;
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

        private void ReleaseChildScope(string key)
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

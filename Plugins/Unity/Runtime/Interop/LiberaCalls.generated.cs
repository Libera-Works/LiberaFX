// Generated from Core/include/liberafx by Tools/Write-CSharpDeclarations.py. DO NOT EDIT.
// The checked calls of Tools/liberatools/csharp_calls.py, for the Unity package: arrays and texts instead of pointers. A call that is
// asked for in every frame takes nothing from the managed heap.
using System;
using System.Text;

namespace LiberaFx.Unity
{
    internal readonly unsafe partial struct NativeHostCalls
    {
        private static Span<byte> Text(string text, Span<byte> room) => text == null ? default : LiberaFxPackageNames.Text(text, room, Encoding.UTF8);

        internal NativeResult UsesSceneDepth(out uint uses)
        {
            return LiberaNative.libera_spawnable_host_uses_scene_depth(Host, out uses);
        }

        internal NativeResult PostProcessModules(double[] cameraToWorld, double[] projection, NativePostProcessModule[] entries, uint capacity, out uint count)
        {
            count = default;
            if (cameraToWorld != null && cameraToWorld.Length != 16 || projection != null && projection.Length != 4) return NativeResult.InvalidArgument;
            fixed (double* cameraToWorldAt = cameraToWorld)
            fixed (double* projectionAt = projection)
            fixed (NativePostProcessModule* entriesAt = entries)
                return LiberaNative.libera_spawnable_host_post_process_modules(Host, cameraToWorldAt, projectionAt, entriesAt, capacity, out count);
        }

        internal NativeResult RadialBlurPoints(double[] cameraToWorld, double[] projection, NativeRadialBlurPoint[] points, uint capacity, out uint count)
        {
            count = default;
            if (cameraToWorld != null && cameraToWorld.Length != 16 || projection != null && projection.Length != 4) return NativeResult.InvalidArgument;
            fixed (double* cameraToWorldAt = cameraToWorld)
            fixed (double* projectionAt = projection)
            fixed (NativeRadialBlurPoint* pointsAt = points)
                return LiberaNative.libera_spawnable_host_radial_blur_points(Host, cameraToWorldAt, projectionAt, pointsAt, capacity, out count);
        }

        internal NativeResult HasRadialBlurCards(out uint present)
        {
            return LiberaNative.libera_spawnable_host_has_radial_blur_cards(Host, out present);
        }

        internal NativeResult GpuSystemStopped(byte[] containerId, byte[] systemId, out byte stopped)
        {
            stopped = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_gpu_system_stopped(Host, containerIdAt, systemIdAt, out stopped);
        }

        internal NativeResult GpuPrograms(uint featureLevel, uint options, uint[] outKernels, uint count)
        {
            fixed (uint* outKernelsAt = outKernels)
                return LiberaNative.libera_spawnable_host_gpu_programs(Host, featureLevel, options, outKernelsAt, count);
        }

        internal NativeResult UnpreparedText(uint featureLevel, string asset, string call, out byte[] values)
        {
            values = Array.Empty<byte>();
            fixed (byte* assetAt = Text(asset, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (byte* callAt = Text(call, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            {
                var result = LiberaNative.libera_spawnable_host_unprepared_text(Host, featureLevel, assetAt, callAt, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
                if (size == 0) return NativeResult.Ok;
                if (size > int.MaxValue) return NativeResult.OutOfMemory;
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_spawnable_host_unprepared_text(Host, featureLevel, assetAt, callAt, roomAt, size, out size);
                if (result == NativeResult.Ok) values = room;
                return result;
            }
        }

        internal NativeResult WorkerSafe(out uint safe)
        {
            return LiberaNative.libera_spawnable_host_worker_safe(Host, out safe);
        }

        internal NativeResult ExecutionCapabilities(out uint flags)
        {
            return LiberaNative.libera_spawnable_host_execution_capabilities(Host, out flags);
        }

        internal NativeResult SetTimeScale(double ratio)
        {
            return LiberaNative.libera_spawnable_host_set_time_scale(Host, ratio);
        }

        internal NativeResult SetSeed(uint seed)
        {
            return LiberaNative.libera_spawnable_host_set_seed(Host, seed);
        }

        internal NativeResult InstanceSeed(out uint seed)
        {
            return LiberaNative.libera_spawnable_host_instance_seed(Host, out seed);
        }

        internal NativeResult SetTrulyRandomSeed(uint seed)
        {
            return LiberaNative.libera_spawnable_host_set_truly_random_seed(Host, seed);
        }

        internal NativeResult SetSharedSeed(uint seed)
        {
            return LiberaNative.libera_spawnable_host_set_shared_seed(Host, seed);
        }

        internal NativeResult SystemSeed(byte[] systemId, uint instanceSeed, out uint seed)
        {
            seed = default;
            if (systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_system_seed(Host, systemIdAt, instanceSeed, out seed);
        }

        internal NativeResult TimeSnapshot(out NativeEffectTimeSnapshot snapshot)
        {
            return LiberaNative.libera_spawnable_host_time_snapshot(Host, out snapshot);
        }

        internal NativeResult Advance(double time, double frameDelta)
        {
            return LiberaNative.libera_spawnable_host_advance(Host, time, frameDelta);
        }

        internal NativeResult AdvanceBy(double seconds)
        {
            return LiberaNative.libera_spawnable_host_advance_by(Host, seconds);
        }

        internal NativeResult DispatchSignal(byte[] nodeId)
        {
            if (nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_dispatch_signal(Host, nodeIdAt);
        }

        internal NativeResult SetOwnerMatrix(double[] values)
        {
            if (values != null && values.Length != 12) return NativeResult.InvalidArgument;
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_owner_matrix(Host, valuesAt);
        }

        internal NativeResult SetOrigin(double[] hostPosition)
        {
            if (hostPosition != null && hostPosition.Length != 3) return NativeResult.InvalidArgument;
            fixed (double* hostPositionAt = hostPosition)
                return LiberaNative.libera_spawnable_host_set_origin(Host, hostPositionAt);
        }

        internal NativeResult GetOrigin(double* effectOut, double* hostOut, out uint @fixed)
        {
            return LiberaNative.libera_spawnable_host_get_origin(Host, effectOut, hostOut, out @fixed);
        }

        internal NativeResult SetCoordinateBasis(NativeCoordinateBasis* basis)
        {
            return LiberaNative.libera_spawnable_host_set_coordinate_basis(Host, basis);
        }

        internal NativeResult SetQuality(byte availability, byte tier, byte source, ulong frameSerial)
        {
            return LiberaNative.libera_spawnable_host_set_quality(Host, availability, tier, source, frameSerial);
        }

        internal NativeResult QualityTier(out int tier)
        {
            return LiberaNative.libera_spawnable_host_quality_tier(Host, out tier);
        }

        internal NativeResult SetRenderer(string rendererId)
        {
            fixed (byte* rendererIdAt = Text(rendererId, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_set_renderer(Host, rendererIdAt);
        }

        internal NativeResult FeatureLevel(out uint level)
        {
            return LiberaNative.libera_spawnable_host_feature_level(Host, out level);
        }

        internal NativeResult CopyRendererWarning(out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_renderer_warning(Host, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_renderer_warning(Host, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetNodeParameter(byte[] containerId, byte[] nodeId, uint inputSlot, uint component, byte isInt32, int intValue, double floatValue)
        {
            if (containerId != null && containerId.Length != 16 || nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_set_node_parameter(Host, containerIdAt, nodeIdAt, inputSlot, component, isInt32, intValue, floatValue);
        }

        internal NativeResult ApplyParameterDelta(byte[] jsonUtf8)
        {
            fixed (byte* jsonUtf8At = jsonUtf8)
                return LiberaNative.libera_spawnable_host_apply_parameter_delta(Host, jsonUtf8At, (ulong)(jsonUtf8?.Length ?? 0));
        }

        internal NativeResult Finish(double seconds)
        {
            return LiberaNative.libera_spawnable_host_finish(Host, seconds);
        }

        internal NativeResult FinishState(double* outValues)
        {
            return LiberaNative.libera_spawnable_host_finish_state(Host, outValues);
        }

        internal NativeResult Stop()
        {
            return LiberaNative.libera_spawnable_host_stop(Host);
        }

        internal NativeResult ForceTerminate(uint scopeKind, byte[] containerId, ulong instance)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_force_terminate(Host, scopeKind, containerIdAt, instance);
        }

        internal NativeResult ScopeClock(uint scopeKind, byte[] containerId, ulong instance, out NativeScopeClock clock)
        {
            clock = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_scope_clock(Host, scopeKind, containerIdAt, instance, out clock);
        }

        internal NativeResult ScopePause(uint scopeKind, byte[] containerId, ulong instance, out NativeScopePause pause)
        {
            pause = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_scope_pause(Host, scopeKind, containerIdAt, instance, out pause);
        }

        internal NativeResult NotifyEndRequest(uint scopeKind, byte[] containerId, ulong instance, byte[] userSignalNodeId)
        {
            if (containerId != null && containerId.Length != 16 || userSignalNodeId != null && userSignalNodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* userSignalNodeIdAt = userSignalNodeId)
                return LiberaNative.libera_spawnable_host_notify_end_request(Host, scopeKind, containerIdAt, instance, userSignalNodeIdAt);
        }

        internal NativeResult FixedStepInfo(out NativeFixedStepInfo info)
        {
            return LiberaNative.libera_spawnable_host_fixed_step_info(Host, out info);
        }

        internal NativeResult GpuStep(byte[] containerId, ulong instance, uint step, out NativeGpuStep answer)
        {
            answer = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_gpu_step(Host, containerIdAt, instance, step, out answer);
        }

        internal NativeResult SetRenderInterpolation(int on)
        {
            return LiberaNative.libera_spawnable_host_set_render_interpolation(Host, on);
        }

        internal NativeResult RenderInterpolation(out int on)
        {
            return LiberaNative.libera_spawnable_host_render_interpolation(Host, out on);
        }

        internal NativeResult RenderBlend(out double blend)
        {
            return LiberaNative.libera_spawnable_host_render_blend(Host, out blend);
        }

        internal NativeResult FixedStepValue(byte[] containerId, ulong instance, byte[] nodeId, uint step, out LiberaFx.NativeValue value)
        {
            value = default;
            if (containerId != null && containerId.Length != 16 || nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_fixed_step_value(Host, containerIdAt, instance, nodeIdAt, step, out value);
        }

        internal NativeResult GpuBirthSpread(byte[] containerId, ulong instance, byte[] systemId, uint step, float* outRows, out int spread)
        {
            spread = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_gpu_birth_spread(Host, containerIdAt, instance, systemIdAt, step, outRows, out spread);
        }

        internal NativeResult RootValue(byte[] nodeId, out LiberaFx.NativeValue value)
        {
            value = default;
            if (nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_root_value(Host, nodeIdAt, out value);
        }

        internal NativeResult ChildValue(byte[] containerId, ulong instance, byte[] nodeId, out LiberaFx.NativeValue value)
        {
            value = default;
            if (containerId != null && containerId.Length != 16 || nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_child_value(Host, containerIdAt, instance, nodeIdAt, out value);
        }

        internal NativeResult InstanceMatrix(byte[] containerId, ulong instance, double* effectOut)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_instance_matrix(Host, containerIdAt, instance, effectOut);
        }

        internal NativeResult InstancePosition(byte[] containerId, ulong instance, double* hostOut)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_instance_position(Host, containerIdAt, instance, hostOut);
        }

        internal NativeResult ScopeEmissionEnd(uint scopeKind, byte[] containerId, ulong instance, out double endTime)
        {
            endTime = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_scope_emission_end(Host, scopeKind, containerIdAt, instance, out endTime);
        }

        internal NativeResult NextEvent(out NativeSpawnableHostEvent @event, out uint hasEvent)
        {
            return LiberaNative.libera_spawnable_host_next_event(Host, out @event, out hasEvent);
        }

        internal NativeResult ActiveCount(out ulong count)
        {
            return LiberaNative.libera_spawnable_host_active_count(Host, out count);
        }

        internal NativeResult RootFinished(out uint finished)
        {
            return LiberaNative.libera_spawnable_host_root_finished(Host, out finished);
        }

        internal NativeResult TemplateCount(out ulong count)
        {
            return LiberaNative.libera_spawnable_host_template_count(Host, out count);
        }

        internal NativeResult TemplateId(ulong index, byte* outContainerId)
        {
            return LiberaNative.libera_spawnable_host_template_id(Host, index, outContainerId);
        }

        internal NativeResult CopyTemplatePayload(byte[] containerId, uint kind, out byte[] values)
        {
            values = Array.Empty<byte>();
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            {
                var result = LiberaNative.libera_spawnable_host_copy_template_payload(Host, containerIdAt, kind, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
                if (size == 0) return NativeResult.Ok;
                if (size > int.MaxValue) return NativeResult.OutOfMemory;
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_spawnable_host_copy_template_payload(Host, containerIdAt, kind, roomAt, size, out size);
                if (result == NativeResult.Ok) values = room;
                return result;
            }
        }

        internal NativeResult CopyRootPayload(uint kind, out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_root_payload(Host, kind, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_root_payload(Host, kind, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult Budget(out NativeBudgetReport value)
        {
            return LiberaNative.libera_spawnable_host_budget(Host, out value);
        }

        internal NativeResult SetBudgetPriority(int priority, uint overridePriority)
        {
            return LiberaNative.libera_spawnable_host_set_budget_priority(Host, priority, overridePriority);
        }

        internal NativeResult SetSignalValuesPerFrame(uint limit)
        {
            return LiberaNative.libera_spawnable_host_set_signal_values_per_frame(Host, limit);
        }

        internal NativeResult SignalValuesPerFrame(out uint limit)
        {
            return LiberaNative.libera_spawnable_host_signal_values_per_frame(Host, out limit);
        }

        internal NativeResult FireGameSignal(string name)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_fire_game_signal(Host, nameAt);
        }

        internal NativeResult FireGameSignalValue(string name, uint kind, double[] values)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_fire_game_signal_value(Host, nameAt, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult SetGameProperty(string name, double[] values)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_game_property(Host, nameAt, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult GetGameProperty(string name, double* values, out uint width)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_get_game_property(Host, nameAt, values, out width);
        }

        internal NativeResult ClearGameProperty(string name)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_clear_game_property(Host, nameAt);
        }

        internal NativeResult SetStartGameProperty(string name, double[] values)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_start_game_property(Host, nameAt, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult InstanceTarget(byte[] containerId, ulong instance, out ulong generation)
        {
            generation = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_instance_target(Host, containerIdAt, instance, out generation);
        }

        internal NativeResult SetInstanceProperty(ulong generation, byte[] containerId, ulong instance, string name, double[] values)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_instance_property(Host, generation, containerIdAt, instance, nameAt, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult GetInstanceProperty(ulong generation, byte[] containerId, ulong instance, string name, double* values, out uint width)
        {
            width = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_get_instance_property(Host, generation, containerIdAt, instance, nameAt, values, out width);
        }

        internal NativeResult FireInstanceSignal(ulong generation, byte[] containerId, ulong instance, string name)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_fire_instance_signal(Host, generation, containerIdAt, instance, nameAt);
        }

        internal NativeResult FireInstanceSignalValue(ulong generation, byte[] containerId, ulong instance, string name, uint kind, double[] values)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_fire_instance_signal_value(Host, generation, containerIdAt, instance, nameAt, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult CopyInstanceGameIoPortName(byte[] containerId, uint index, out byte[] values)
        {
            values = Array.Empty<byte>();
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            {
                var result = LiberaNative.libera_spawnable_host_copy_instance_game_io_port_name(Host, containerIdAt, index, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
                if (size == 0) return NativeResult.Ok;
                if (size > int.MaxValue) return NativeResult.OutOfMemory;
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_spawnable_host_copy_instance_game_io_port_name(Host, containerIdAt, index, roomAt, size, out size);
                if (result == NativeResult.Ok) values = room;
                return result;
            }
        }

        internal NativeResult SetGameSpatialProperty(string name, uint kind, double[] values)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_game_spatial_property(Host, nameAt, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult Deliveries(out uint marks)
        {
            return LiberaNative.libera_spawnable_host_deliveries(Host, out marks);
        }

        internal NativeResult NextGameIoEvent(out NativeGameIoEvent @event, out uint hasEvent)
        {
            return LiberaNative.libera_spawnable_host_next_game_io_event(Host, out @event, out hasEvent);
        }

        internal NativeResult GameIoEventProperty(NativeGameIoEvent* @event, string name, double* values, out uint width)
        {
            fixed (byte* nameAt = Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_game_io_event_property(Host, @event, nameAt, values, out width);
        }

        internal NativeResult CopyOutputSignalNames(out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_output_signal_names(Host, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_output_signal_names(Host, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult CopyNoGraphicsWarning(out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_no_graphics_warning(Host, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_no_graphics_warning(Host, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult CopyGameIoPortName(uint index, out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_game_io_port_name(Host, index, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_game_io_port_name(Host, index, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult EmissionWindow(uint scopeKind, byte[] containerId, ulong instanceId, double stepStart, double scopeStart, double now, out uint open, out double seconds)
        {
            open = default;
            seconds = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_emission_window(Host, scopeKind, containerIdAt, instanceId, stepStart, scopeStart, now, out open, out seconds);
        }

        internal NativeResult SetGameTags(NativeTagContainer* tags)
        {
            return LiberaNative.libera_spawnable_host_set_game_tags(Host, tags);
        }

        internal NativeResult GameTagCount(out uint count)
        {
            return LiberaNative.libera_spawnable_host_game_tag_count(Host, out count);
        }

        internal NativeResult GameTag(uint index, out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_game_tag(Host, index, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_game_tag(Host, index, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetHidden(uint hidden)
        {
            return LiberaNative.libera_spawnable_host_set_hidden(Host, hidden);
        }

        internal NativeResult SetFrozen(uint frozen)
        {
            return LiberaNative.libera_spawnable_host_set_frozen(Host, frozen);
        }

        internal NativeResult GameState(out uint flags)
        {
            return LiberaNative.libera_spawnable_host_game_state(Host, out flags);
        }

        internal NativeResult StopWithSignal(string signal, out uint outcome)
        {
            fixed (byte* signalAt = Text(signal, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_stop_with_signal(Host, signalAt, out outcome);
        }

        internal NativeResult MatchesGameTags(NativeTagQuery* query, out uint matches)
        {
            return LiberaNative.libera_spawnable_host_matches_game_tags(Host, query, out matches);
        }

        internal NativeResult ApplyGameTagOperation(uint operation, string signal, out uint outcome)
        {
            fixed (byte* signalAt = Text(signal, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_apply_game_tag_operation(Host, operation, signalAt, out outcome);
        }

        internal NativeResult SetGamePropertyById(ulong nameId, double[] values)
        {
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_game_property_by_id(Host, nameId, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult SetGameSpatialPropertyById(ulong nameId, uint kind, double[] values)
        {
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_game_spatial_property_by_id(Host, nameId, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult GetGamePropertyById(ulong nameId, double* values, out uint width)
        {
            return LiberaNative.libera_spawnable_host_get_game_property_by_id(Host, nameId, values, out width);
        }

        internal NativeResult ClearGamePropertyById(ulong nameId)
        {
            return LiberaNative.libera_spawnable_host_clear_game_property_by_id(Host, nameId);
        }

        internal NativeResult FireGameSignalById(ulong nameId)
        {
            return LiberaNative.libera_spawnable_host_fire_game_signal_by_id(Host, nameId);
        }

        internal NativeResult FireGameSignalValueById(ulong nameId, uint kind, double[] values)
        {
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_fire_game_signal_value_by_id(Host, nameId, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult SetInstancePropertyById(ulong generation, byte[] containerId, ulong instance, ulong nameId, double[] values)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_instance_property_by_id(Host, generation, containerIdAt, instance, nameId, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult GetInstancePropertyById(ulong generation, byte[] containerId, ulong instance, ulong nameId, double* values, out uint width)
        {
            width = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_get_instance_property_by_id(Host, generation, containerIdAt, instance, nameId, values, out width);
        }

        internal NativeResult FireInstanceSignalById(ulong generation, byte[] containerId, ulong instance, ulong nameId)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_fire_instance_signal_by_id(Host, generation, containerIdAt, instance, nameId);
        }

        internal NativeResult FireInstanceSignalValueById(ulong generation, byte[] containerId, ulong instance, ulong nameId, uint kind, double[] values)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_fire_instance_signal_value_by_id(Host, generation, containerIdAt, instance, nameId, kind, valuesAt, (uint)(values?.Length ?? 0));
        }

        internal NativeResult StopWithSignalById(ulong signalId, out uint outcome)
        {
            return LiberaNative.libera_spawnable_host_stop_with_signal_by_id(Host, signalId, out outcome);
        }

        internal NativeResult ScopedCpuParticleRead(byte[] containerId, ulong instanceId, byte[] systemId, uint first, NativeCpuParticleSnapshot[] snapshots, NativeCpuParticleTiming[] timings, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (NativeCpuParticleSnapshot* snapshotsAt = snapshots)
            fixed (NativeCpuParticleTiming* timingsAt = timings)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read(Host, containerIdAt, instanceId, systemIdAt, first, snapshotsAt, timingsAt, capacity, out written);
        }

        internal NativeResult CpuParticleCount(byte[] systemId, out uint count)
        {
            count = default;
            if (systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_cpu_particle_count(Host, systemIdAt, out count);
        }

        internal NativeResult CpuParticleAt(byte[] systemId, uint index, out NativeCpuParticleSnapshot value)
        {
            value = default;
            if (systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_cpu_particle_at(Host, systemIdAt, index, out value);
        }

        internal NativeResult ScopedCpuParticleTiming(byte[] containerId, ulong instanceId, byte[] systemId, uint index, out double age, out double life)
        {
            age = default;
            life = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_timing(Host, containerIdAt, instanceId, systemIdAt, index, out age, out life);
        }

        internal NativeResult ScopedCpuParticleCount(byte[] containerId, ulong instanceId, byte[] systemId, out uint count)
        {
            count = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_count(Host, containerIdAt, instanceId, systemIdAt, out count);
        }

        internal NativeResult ScopedCpuParticleAt(byte[] containerId, ulong instanceId, byte[] systemId, uint index, out NativeCpuParticleSnapshot value)
        {
            value = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_at(Host, containerIdAt, instanceId, systemIdAt, index, out value);
        }

        internal NativeResult CpuParticleDrops(out ulong spawns, out ulong events, out ulong signals)
        {
            return LiberaNative.libera_spawnable_host_cpu_particle_drops(Host, out spawns, out events, out signals);
        }

        internal NativeResult ScopedCpuParticlePlaces(byte[] containerId, ulong instanceId, byte[] systemId, uint first, NativeCpuParticlePlace[] places, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (NativeCpuParticlePlace* placesAt = places)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_places(Host, containerIdAt, instanceId, systemIdAt, first, placesAt, capacity, out written);
        }

        internal NativeResult SetGpuFieldSourceById(uint source, ulong[] tags, uint tagCount, double[] points, ulong[] ids, uint count)
        {
            fixed (ulong* tagsAt = tags)
            fixed (double* pointsAt = points)
            fixed (ulong* idsAt = ids)
                return LiberaNative.libera_spawnable_host_set_gpu_field_source_by_id(Host, source, tagsAt, tagCount, pointsAt, idsAt, count);
        }

        internal NativeResult SetFluidFieldSourceById(uint source, ulong[] tags, uint tagCount, double[] domainToEffect, double[] boxMin, double[] boxSize, uint[] dims, float[] cells)
        {
            fixed (ulong* tagsAt = tags)
            fixed (double* domainToEffectAt = domainToEffect)
            fixed (double* boxMinAt = boxMin)
            fixed (double* boxSizeAt = boxSize)
            fixed (uint* dimsAt = dims)
            fixed (float* cellsAt = cells)
                return LiberaNative.libera_spawnable_host_set_fluid_field_source_by_id(Host, source, tagsAt, tagCount, domainToEffectAt, boxMinAt, boxSizeAt, dimsAt, cellsAt);
        }

        internal NativeResult WorldFieldSample(uint field, double[] positions, ulong count, double[] values)
        {
            fixed (double* positionsAt = positions)
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_world_field_sample(Host, field, positionsAt, count, valuesAt);
        }

        internal NativeResult WorldFieldGrid(uint field, uint* outDims, float[] values, ulong capacity, out double cell, out ulong count)
        {
            fixed (float* valuesAt = values)
                return LiberaNative.libera_spawnable_host_world_field_grid(Host, field, outDims, out cell, valuesAt, capacity, out count);
        }

        internal NativeResult CpuFieldRead(byte[] containerId, ulong instanceId, uint field, uint first, NativeCpuParticleSnapshot[] values, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (NativeCpuParticleSnapshot* valuesAt = values)
                return LiberaNative.libera_spawnable_host_cpu_field_read(Host, containerIdAt, instanceId, field, first, valuesAt, capacity, out written);
        }

        internal NativeResult WorldFieldGpuData(byte[] containerId, ulong instanceId, int step, uint[] values, uint capacity, out uint words)
        {
            words = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (uint* valuesAt = values)
                return LiberaNative.libera_spawnable_host_world_field_gpu_data(Host, containerIdAt, instanceId, step, valuesAt, capacity, out words);
        }

        internal NativeResult SurfaceRows(byte[] containerId, ulong instanceId, uint set, ulong known, float[] values, uint capacity, out ulong revision, out uint points, out uint count)
        {
            revision = default;
            points = default;
            count = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (float* valuesAt = values)
                return LiberaNative.libera_spawnable_host_surface_rows(Host, containerIdAt, instanceId, set, known, valuesAt, capacity, out revision, out points, out count);
        }

        internal NativeResult SetGpuFieldSource(uint source, byte** tags, uint tagCount, double[] points, ulong[] ids, uint count)
        {
            fixed (double* pointsAt = points)
            fixed (ulong* idsAt = ids)
                return LiberaNative.libera_spawnable_host_set_gpu_field_source(Host, source, tags, tagCount, pointsAt, idsAt, count);
        }

        internal NativeResult GpuFieldSourceCollected(uint source, out uint collected)
        {
            return LiberaNative.libera_spawnable_host_gpu_field_source_collected(Host, source, out collected);
        }

        internal NativeResult SetFluidFieldSource(uint source, byte** tags, uint tagCount, double[] domainToEffect, double[] boxMin, double[] boxSize, uint[] dims, float[] cells)
        {
            fixed (double* domainToEffectAt = domainToEffect)
            fixed (double* boxMinAt = boxMin)
            fixed (double* boxSizeAt = boxSize)
            fixed (uint* dimsAt = dims)
            fixed (float* cellsAt = cells)
                return LiberaNative.libera_spawnable_host_set_fluid_field_source(Host, source, tags, tagCount, domainToEffectAt, boxMinAt, boxSizeAt, dimsAt, cellsAt);
        }

        internal NativeResult FluidFieldSourceReaders(uint source, out uint readers)
        {
            return LiberaNative.libera_spawnable_host_fluid_field_source_readers(Host, source, out readers);
        }

        internal NativeResult SetParticleFieldSource(uint source, uint field, uint[] dims, uint[] cells)
        {
            fixed (uint* dimsAt = dims)
            fixed (uint* cellsAt = cells)
                return LiberaNative.libera_spawnable_host_set_particle_field_source(Host, source, field, dimsAt, cellsAt);
        }

        internal NativeResult ParticleFieldSourceCollected(uint source, out uint collected)
        {
            return LiberaNative.libera_spawnable_host_particle_field_source_collected(Host, source, out collected);
        }

        internal NativeResult SetGpuFieldSourceDrawMatrix(uint source, double[] values)
        {
            if (values != null && values.Length != 16) return NativeResult.InvalidArgument;
            fixed (double* valuesAt = values)
                return LiberaNative.libera_spawnable_host_set_gpu_field_source_draw_matrix(Host, source, valuesAt);
        }

        internal NativeResult SetFieldSourceScope(uint kind, uint source, byte[] containerId, ulong instanceId)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_set_field_source_scope(Host, kind, source, containerIdAt, instanceId);
        }

        internal NativeResult FieldOrigin(byte[] containerId, ulong instanceId, double* outOrigin)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_field_origin(Host, containerIdAt, instanceId, outOrigin);
        }

        internal NativeResult SetGlobalIo(ulong globals)
        {
            return LiberaNative.libera_spawnable_host_set_global_io(Host, globals);
        }

        internal NativeResult SkipGlobalSignals()
        {
            return LiberaNative.libera_spawnable_host_skip_global_signals(Host);
        }

        internal NativeResult HandOverGlobalSignals()
        {
            return LiberaNative.libera_spawnable_host_hand_over_global_signals(Host);
        }

        internal NativeResult UsesGlobalIo(out uint uses)
        {
            return LiberaNative.libera_spawnable_host_uses_global_io(Host, out uses);
        }

        internal NativeResult GlobalIoMismatches(out uint count)
        {
            return LiberaNative.libera_spawnable_host_global_io_mismatches(Host, out count);
        }

        internal NativeResult PublishGpuSources()
        {
            return LiberaNative.libera_spawnable_host_publish_gpu_sources(Host);
        }

        internal NativeResult ScopedCpuParticleReadMaterial(byte[] containerId, ulong instanceId, byte[] systemId, uint first, NativeCpuParticleMaterialValues[] values, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (NativeCpuParticleMaterialValues* valuesAt = values)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_material(Host, containerIdAt, instanceId, systemIdAt, first, valuesAt, capacity, out written);
        }

        internal NativeResult ScopedCpuParticleReadMaterialMapped(byte[] containerId, ulong instanceId, byte[] systemId, uint first, uint[] customSlots, NativeCpuParticleMaterialValues[] values, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16 || customSlots != null && customSlots.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (uint* customSlotsAt = customSlots)
            fixed (NativeCpuParticleMaterialValues* valuesAt = values)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_material_mapped(Host, containerIdAt, instanceId, systemIdAt, first, customSlotsAt, valuesAt, capacity, out written);
        }

        internal NativeResult ScopedCpuParticleReadMaterialCustom(byte[] containerId, ulong instanceId, byte[] systemId, uint first, uint[] slots, uint slotCount, float[] values, uint capacity, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (uint* slotsAt = slots)
            fixed (float* valuesAt = values)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_material_custom(Host, containerIdAt, instanceId, systemIdAt, first, slotsAt, slotCount, valuesAt, capacity, out written);
        }

        internal NativeResult ScopedCpuParticleReadRender(byte[] containerId, ulong instanceId, byte[] systemId, uint first, NativeRenderParticle[] particles, uint capacity, double[] custom, uint customStride, out uint written)
        {
            written = default;
            if (containerId != null && containerId.Length != 16 || systemId != null && systemId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* systemIdAt = systemId)
            fixed (NativeRenderParticle* particlesAt = particles)
            fixed (double* customAt = custom)
                return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_render(Host, containerIdAt, instanceId, systemIdAt, first, particlesAt, capacity, out written, customAt, customStride);
        }

        internal NativeResult TopologyBackend(out uint backend)
        {
            return LiberaNative.libera_spawnable_host_topology_backend(Host, out backend);
        }

        internal NativeResult AddGpuFrame(IntPtr frames, NativeGpuFrameInput* input, byte* message, ulong messageCapacity)
        {
            return LiberaNative.libera_spawnable_host_add_gpu_frame(Host, frames, input, message, messageCapacity);
        }

        internal NativeResult EffectId(out ulong id)
        {
            return LiberaNative.libera_spawnable_host_effect_id(Host, out id);
        }

        internal NativeResult SetStateSignals(ulong signals)
        {
            return LiberaNative.libera_spawnable_host_set_state_signals(Host, signals);
        }

        internal NativeResult SetOwnerState(uint ownerHidden, uint paused)
        {
            return LiberaNative.libera_spawnable_host_set_owner_state(Host, ownerHidden, paused);
        }

        internal NativeResult EndPlay(uint reason)
        {
            return LiberaNative.libera_spawnable_host_end_play(Host, reason);
        }

        internal NativeResult PointSetMeshIdentities(out byte[] values, out uint count)
        {
            values = Array.Empty<byte>();
            count = default;
            var result = LiberaNative.libera_spawnable_host_point_set_mesh_identities(Host, null, 0, out var size, out count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_mesh_identities(Host, roomAt, size, out size, out count);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetPointSetMesh(string identity, NativeProceduralModelVertex[] vertices, uint vertexCount, uint[] indices, uint indexCount)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (NativeProceduralModelVertex* verticesAt = vertices)
            fixed (uint* indicesAt = indices)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh(Host, identityAt, verticesAt, vertexCount, indicesAt, indexCount);
        }

        internal NativeResult PointSetMessage(out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_point_set_message(Host, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_message(Host, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult TakePointSetAssetsTurn(out uint now)
        {
            return LiberaNative.libera_spawnable_host_take_point_set_assets_turn(Host, out now);
        }

        internal NativeResult PointSetTextureIdentities(out byte[] values, out uint count)
        {
            values = Array.Empty<byte>();
            count = default;
            var result = LiberaNative.libera_spawnable_host_point_set_texture_identities(Host, null, 0, out var size, out count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_texture_identities(Host, roomAt, size, out size, out count);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetPointSetTexture(string identity, uint width, uint height, byte[] rgba, uint srgb)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (byte* rgbaAt = rgba)
                return LiberaNative.libera_spawnable_host_set_point_set_texture(Host, identityAt, width, height, rgbaAt, srgb);
        }

        internal NativeResult PointSetSkinnedMeshIdentities(out byte[] values, out uint count)
        {
            values = Array.Empty<byte>();
            count = default;
            var result = LiberaNative.libera_spawnable_host_point_set_skinned_mesh_identities(Host, null, 0, out var size, out count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_skinned_mesh_identities(Host, roomAt, size, out size, out count);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetPointSetMeshSkin(string identity, ushort[] bones, float[] weights, uint vertexCount, uint boneCount, byte[] boneNames)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (ushort* bonesAt = bones)
            fixed (float* weightsAt = weights)
            fixed (byte* boneNamesAt = boneNames)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_skin(Host, identityAt, bonesAt, weightsAt, vertexCount, boneCount, boneNamesAt, (uint)(boneNames?.Length ?? 0));
        }

        internal NativeResult SetPointSetMeshPose(string identity, float[] matrices, uint boneCount)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (float* matricesAt = matrices)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_pose(Host, identityAt, matricesAt, boneCount);
        }

        internal NativeResult SetPointSetMeshSections(string identity, uint[] first, uint sectionCount, byte[] names)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (uint* firstAt = first)
            fixed (byte* namesAt = names)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_sections(Host, identityAt, firstAt, sectionCount, namesAt, (uint)(names?.Length ?? 0));
        }

        internal NativeResult SetPointSetMeshMorphs(string identity, float[] deltas, uint vertexCount, uint morphCount)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (float* deltasAt = deltas)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_morphs(Host, identityAt, deltasAt, vertexCount, morphCount);
        }

        internal NativeResult SetPointSetMeshMorphWeights(string identity, float[] weights, uint morphCount)
        {
            fixed (byte* identityAt = Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (float* weightsAt = weights)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_morph_weights(Host, identityAt, weightsAt, morphCount);
        }

        internal NativeResult PointSetCurveSlots(byte* buffer, uint capacity, uint[] maxima, uint maximaCapacity, out uint bytes, out uint count)
        {
            fixed (uint* maximaAt = maxima)
                return LiberaNative.libera_spawnable_host_point_set_curve_slots(Host, buffer, capacity, maximaAt, maximaCapacity, out bytes, out count);
        }

        internal NativeResult SetPointSetCurve(string slot, uint index, uint type, uint closed, float[] knots, uint count)
        {
            fixed (byte* slotAt = Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (float* knotsAt = knots)
                return LiberaNative.libera_spawnable_host_set_point_set_curve(Host, slotAt, index, type, closed, knotsAt, count);
        }

        internal NativeResult PointSetPointSlots(out byte[] values, out uint count)
        {
            values = Array.Empty<byte>();
            count = default;
            var result = LiberaNative.libera_spawnable_host_point_set_point_slots(Host, null, 0, out var size, out count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_point_slots(Host, roomAt, size, out size, out count);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetPointSetPoints(string slot, NativeProceduralModelVertex[] vertices, uint count)
        {
            fixed (byte* slotAt = Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (NativeProceduralModelVertex* verticesAt = vertices)
                return LiberaNative.libera_spawnable_host_set_point_set_points(Host, slotAt, verticesAt, count);
        }

        internal NativeResult PointSetBoneSlots(out byte[] values, out uint count)
        {
            values = Array.Empty<byte>();
            count = default;
            var result = LiberaNative.libera_spawnable_host_point_set_bone_slots(Host, null, 0, out var size, out count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_point_set_bone_slots(Host, roomAt, size, out size, out count);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult SetPointSetBones(string slot, string list, byte[] names, uint[] bones, byte* message, uint messageCapacity, out uint count)
        {
            fixed (byte* slotAt = Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (byte* listAt = Text(list, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (byte* namesAt = names)
            fixed (uint* bonesAt = bones)
                return LiberaNative.libera_spawnable_host_set_point_set_bones(Host, slotAt, listAt, namesAt, (uint)(names?.Length ?? 0), bonesAt, out count, message, messageCapacity);
        }

        internal NativeResult PointSetBoneTurns(string slot, out uint wanted)
        {
            fixed (byte* slotAt = Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_point_set_bone_turns(Host, slotAt, out wanted);
        }

        internal NativeResult SetPointSetBonePose(string slot, float[] matrices, uint count, float[] bones, float[] rest)
        {
            fixed (byte* slotAt = Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            fixed (float* matricesAt = matrices)
            fixed (float* bonesAt = bones)
            fixed (float* restAt = rest)
                return LiberaNative.libera_spawnable_host_set_point_set_bone_pose(Host, slotAt, matricesAt, count, bonesAt, restAt);
        }

        internal NativeResult SetPointSetMeshPoseById(ulong identity, float[] matrices, uint boneCount)
        {
            fixed (float* matricesAt = matrices)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_pose_by_id(Host, identity, matricesAt, boneCount);
        }

        internal NativeResult SetPointSetMeshMorphWeightsById(ulong identity, float[] weights, uint morphCount)
        {
            fixed (float* weightsAt = weights)
                return LiberaNative.libera_spawnable_host_set_point_set_mesh_morph_weights_by_id(Host, identity, weightsAt, morphCount);
        }

        internal NativeResult SetPointSetCurveById(ulong slot, uint index, uint type, uint closed, float[] knots, uint count)
        {
            fixed (float* knotsAt = knots)
                return LiberaNative.libera_spawnable_host_set_point_set_curve_by_id(Host, slot, index, type, closed, knotsAt, count);
        }

        internal NativeResult SetPointSetPointsById(ulong slot, NativeProceduralModelVertex[] vertices, uint count)
        {
            fixed (NativeProceduralModelVertex* verticesAt = vertices)
                return LiberaNative.libera_spawnable_host_set_point_set_points_by_id(Host, slot, verticesAt, count);
        }

        internal NativeResult PointSetBoneTurnsById(ulong slot, out uint wanted)
        {
            return LiberaNative.libera_spawnable_host_point_set_bone_turns_by_id(Host, slot, out wanted);
        }

        internal NativeResult SetPointSetBonePoseById(ulong slot, float[] matrices, uint count, float[] bones, float[] rest)
        {
            fixed (float* matricesAt = matrices)
            fixed (float* bonesAt = bones)
            fixed (float* restAt = rest)
                return LiberaNative.libera_spawnable_host_set_point_set_bone_pose_by_id(Host, slot, matricesAt, count, bonesAt, restAt);
        }

        internal NativeResult GpuPointSetReadBack(byte[] containerId, ulong instanceId, uint set, out uint wanted)
        {
            wanted = default;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
                return LiberaNative.libera_spawnable_host_gpu_point_set_read_back(Host, containerIdAt, instanceId, set, out wanted);
        }

        internal NativeResult SetGpuPointSet(byte[] containerId, ulong instanceId, uint set, uint[] words, ulong count)
        {
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (uint* wordsAt = words)
                return LiberaNative.libera_spawnable_host_set_gpu_point_set(Host, containerIdAt, instanceId, set, wordsAt, count);
        }

        internal NativeResult Statistics(out NativeEffectStatistics statistics)
        {
            statistics = new NativeEffectStatistics { structSize = (uint)sizeof(NativeEffectStatistics) };
            return LiberaNative.libera_spawnable_host_statistics(Host, ref statistics);
        }

        internal NativeResult Counters(ulong[] counters, uint capacity, out uint count)
        {
            fixed (ulong* countersAt = counters)
                return LiberaNative.libera_spawnable_host_counters(Host, countersAt, capacity, out count);
        }

        internal NativeResult InstanceLimitReport(uint memory, out NativeInstanceLimitReport value)
        {
            return LiberaNative.libera_spawnable_host_instance_limit_report(Host, memory, out value);
        }

        internal NativeResult CopyPreviewReport(NativeResult error, out byte[] values)
        {
            values = Array.Empty<byte>();
            var result = LiberaNative.libera_spawnable_host_copy_preview_report(Host, error, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (size == 0) return NativeResult.Ok;
            if (size > int.MaxValue) return NativeResult.OutOfMemory;
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_spawnable_host_copy_preview_report(Host, error, roomAt, size, out size);
            if (result == NativeResult.Ok) values = room;
            return result;
        }

        internal NativeResult GpuBirths(uint burst, byte[] containerId, byte[] nodeId, double value, out double answer)
        {
            answer = default;
            if (containerId != null && containerId.Length != 16 || nodeId != null && nodeId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            fixed (byte* nodeIdAt = nodeId)
                return LiberaNative.libera_spawnable_host_gpu_births(Host, burst, containerIdAt, nodeIdAt, value, out answer);
        }

        internal NativeResult CopyGroupName(byte[] containerId, out byte[] values)
        {
            values = Array.Empty<byte>();
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            fixed (byte* containerIdAt = containerId)
            {
                var result = LiberaNative.libera_spawnable_host_copy_group_name(Host, containerIdAt, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
                if (size == 0) return NativeResult.Ok;
                if (size > int.MaxValue) return NativeResult.OutOfMemory;
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_spawnable_host_copy_group_name(Host, containerIdAt, roomAt, size, out size);
                if (result == NativeResult.Ok) values = room;
                return result;
            }
        }

        internal NativeResult SetCostTiming(uint on)
        {
            return LiberaNative.libera_spawnable_host_set_cost_timing(Host, on);
        }

        internal NativeResult CostTiming(out NativeCostTiming costTiming)
        {
            costTiming = new NativeCostTiming { structSize = (uint)sizeof(NativeCostTiming) };
            return LiberaNative.libera_spawnable_host_cost_timing(Host, ref costTiming);
        }

        internal NativeResult TakeStatisticsTurn(out uint now)
        {
            return LiberaNative.libera_spawnable_host_take_statistics_turn(Host, out now);
        }

        internal NativeResult ReportEngineStatistics(NativeEngineStatistics* values)
        {
            return LiberaNative.libera_spawnable_host_report_engine_statistics(Host, values);
        }

        internal NativeResult AddEngineCount(uint counter, ulong count)
        {
            return LiberaNative.libera_spawnable_host_add_engine_count(Host, counter, count);
        }

        internal NativeResult FluidLeftOut(uint width, uint height, uint depth, ulong cap)
        {
            return LiberaNative.libera_spawnable_host_fluid_left_out(Host, width, height, depth, cap);
        }

        internal NativeResult ModelWithoutMaterial(string mesh, uint slot)
        {
            fixed (byte* meshAt = Text(mesh, stackalloc byte[LiberaFxPackageNames.TextRoom]))
                return LiberaNative.libera_spawnable_host_model_without_material(Host, meshAt, slot);
        }

        internal NativeResult FluidHeldBack(uint width, uint height, uint depth)
        {
            return LiberaNative.libera_spawnable_host_fluid_held_back(Host, width, height, depth);
        }
    }

    internal sealed unsafe partial class NativeGpuPayload
    {
        private static Span<byte> Text(string text, Span<byte> room) => text == null ? default : LiberaFxPackageNames.Text(text, room, Encoding.UTF8);

        internal NativeGpuProgramInfo Program(uint program)
        {
            var info = new NativeGpuProgramInfo { structSize = (uint)sizeof(NativeGpuProgramInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_program(Handle, program, ref info), "libera_gpu_payload_program");
            return info;
        }

        internal NativeGpuKernelInfo Kernel(uint program, uint stage)
        {
            var info = new NativeGpuKernelInfo { structSize = (uint)sizeof(NativeGpuKernelInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_kernel(Handle, program, stage, ref info), "libera_gpu_payload_kernel");
            return info;
        }

        internal NativeGpuRendererInfo Renderer(uint program, uint renderer)
        {
            var info = new NativeGpuRendererInfo { structSize = (uint)sizeof(NativeGpuRendererInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer(Handle, program, renderer, ref info), "libera_gpu_payload_renderer");
            return info;
        }

        internal NativeDrawInput RendererInput(uint program, uint renderer, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer_input(Handle, program, renderer, list, index, ref input), "libera_gpu_payload_renderer_input");
            return input;
        }

        internal NativeDrawResource RendererResource(uint program, uint renderer, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer_resource(Handle, program, renderer, list, index, ref resource), "libera_gpu_payload_renderer_resource");
            return resource;
        }

        internal string RendererListString(uint program, uint renderer, uint list, uint index, uint part)
        {
            var result = LiberaNative.libera_gpu_payload_renderer_list_string(Handle, program, renderer, list, index, part, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_gpu_payload_renderer_list_string");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_gpu_payload_renderer_list_string(Handle, program, renderer, list, index, part, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_gpu_payload_renderer_list_string");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal NativeGpuTopologyInfo Topology(uint program, uint draw)
        {
            var info = new NativeGpuTopologyInfo { structSize = (uint)sizeof(NativeGpuTopologyInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology(Handle, program, draw, ref info), "libera_gpu_payload_topology");
            return info;
        }

        internal int DrawLevelsEntry(uint program, uint kind, uint index)
        {
            int entry;
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_draw_levels_entry(Handle, program, kind, index, out entry), "libera_gpu_payload_draw_levels_entry");
            return entry;
        }

        internal NativeDrawInput TopologyInput(uint program, uint draw, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology_input(Handle, program, draw, list, index, ref input), "libera_gpu_payload_topology_input");
            return input;
        }

        internal NativeDrawResource TopologyResource(uint program, uint draw, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology_resource(Handle, program, draw, list, index, ref resource), "libera_gpu_payload_topology_resource");
            return resource;
        }

        internal string TopologyListString(uint program, uint draw, uint list, uint index, uint part)
        {
            var result = LiberaNative.libera_gpu_payload_topology_list_string(Handle, program, draw, list, index, part, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_gpu_payload_topology_list_string");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_gpu_payload_topology_list_string(Handle, program, draw, list, index, part, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_gpu_payload_topology_list_string");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal NativeGpuFluidInfo Fluid(uint volume, uint fluid)
        {
            var info = new NativeGpuFluidInfo { structSize = (uint)sizeof(NativeGpuFluidInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid(Handle, volume, fluid, ref info), "libera_gpu_payload_fluid");
            return info;
        }

        internal NativeGpuFluid2DSettings Fluid2DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid2DSettings { structSize = (uint)sizeof(NativeGpuFluid2DSettings) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid2d_settings(Handle, fluid, ref settings), "libera_gpu_payload_fluid2d_settings");
            return settings;
        }

        internal NativeGpuFluid3DSettings Fluid3DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid3DSettings { structSize = (uint)sizeof(NativeGpuFluid3DSettings) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid3d_settings(Handle, fluid, ref settings), "libera_gpu_payload_fluid3d_settings");
            return settings;
        }

        internal NativeGpuGeneratedDrawBinding GeneratedDrawBinding(uint index)
        {
            var binding = new NativeGpuGeneratedDrawBinding { structSize = (uint)sizeof(NativeGpuGeneratedDrawBinding) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_generated_draw_binding(Handle, index, ref binding), "libera_gpu_payload_generated_draw_binding");
            return binding;
        }

        internal string String(uint which, uint owner = 0, uint index = 0, uint part = 0)
        {
            var result = LiberaNative.libera_gpu_payload_string(Handle, which, owner, index, part, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_gpu_payload_string");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_gpu_payload_string(Handle, which, owner, index, part, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_gpu_payload_string");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal T[] Values<T>(uint which, uint owner = 0, uint index = 0) where T : unmanaged
        {
            var result = LiberaNative.libera_gpu_payload_values(Handle, which, owner, index, IntPtr.Zero, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_gpu_payload_values");
            if (size == 0) return Array.Empty<T>();
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new T[(int)size];
            fixed (T* roomAt = room)
                result = LiberaNative.libera_gpu_payload_values(Handle, which, owner, index, (IntPtr)roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_gpu_payload_values");
            return room;
        }

        internal ulong Text(uint which, out byte* outText, uint owner = 0, uint index = 0, uint part = 0)
        {
            ulong byteCount;
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_text(Handle, which, owner, index, part, out outText, out byteCount), "libera_gpu_payload_text");
            return byteCount;
        }

        internal ulong List(uint which, out IntPtr outValues, uint owner = 0, uint index = 0)
        {
            ulong count;
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_list(Handle, which, owner, index, out outValues, out count), "libera_gpu_payload_list");
            return count;
        }

        internal string NodePackNotice(uint program, uint index, string effect)
        {
            fixed (byte* effectAt = Text(effect, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            {
                var result = LiberaNative.libera_gpu_payload_node_pack_notice(Handle, program, index, effectAt, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_gpu_payload_node_pack_notice");
                if (size == 0) return "";
                if (size > int.MaxValue) throw new OutOfMemoryException();
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_gpu_payload_node_pack_notice(Handle, program, index, effectAt, roomAt, size, out size);
                if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_gpu_payload_node_pack_notice");
                return Encoding.UTF8.GetString(room, 0, (int)size);
            }
        }

        internal NativeGpuConstraints Constraints(uint program, uint constraint)
        {
            var constraints = new NativeGpuConstraints { structSize = (uint)sizeof(NativeGpuConstraints) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_constraints(Handle, program, constraint, ref constraints), "libera_gpu_payload_constraints");
            return constraints;
        }

        internal NativeGpuParticleField ParticleField(uint program, uint index)
        {
            var field = new NativeGpuParticleField { structSize = (uint)sizeof(NativeGpuParticleField) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_particle_field(Handle, program, index, ref field), "libera_gpu_payload_particle_field");
            return field;
        }

        internal ulong Bytes()
        {
            ulong bytes;
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_bytes(Handle, out bytes), "libera_gpu_payload_bytes");
            return bytes;
        }

        internal NativeGpuPointSetPublish PointSetPublish(uint program, uint index)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_point_set_publish(Handle, program, index, ref publish), "libera_gpu_payload_point_set_publish");
            return publish;
        }

        internal NativeGpuPointSetPublish Fluid3DEvents(uint fluid, uint index, out float amount, out float fromSpeed, out uint foam)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid3d_events(Handle, fluid, index, ref publish, out amount, out fromSpeed, out foam), "libera_gpu_payload_fluid3d_events");
            return publish;
        }
    }

    internal sealed unsafe partial class NativeRenderDescription
    {
        private static Span<byte> Text(string text, Span<byte> room) => text == null ? default : LiberaFxPackageNames.Text(text, room, Encoding.UTF8);

        internal string RenderView()
        {
            var result = LiberaNative.libera_render_description_render_view(Handle, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_render_view");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_render_view(Handle, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_render_view");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal NativeDrawInfo Draw(uint draw)
        {
            var info = new NativeDrawInfo { structSize = (uint)sizeof(NativeDrawInfo) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw(Handle, draw, ref info), "libera_render_description_draw");
            return info;
        }

        internal string DrawString(uint draw, uint which)
        {
            var result = LiberaNative.libera_render_description_draw_string(Handle, draw, which, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_draw_string");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_draw_string(Handle, draw, which, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_draw_string");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal uint DrawListCount(uint draw, uint list)
        {
            uint count;
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_list_count(Handle, draw, list, out count), "libera_render_description_draw_list_count");
            return count;
        }

        internal NativeDrawInput DrawInput(uint draw, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_input(Handle, draw, list, index, ref input), "libera_render_description_draw_input");
            return input;
        }

        internal NativeDrawResource DrawResource(uint draw, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_resource(Handle, draw, list, index, ref resource), "libera_render_description_draw_resource");
            return resource;
        }

        internal string DrawListString(uint draw, uint list, uint index, uint part)
        {
            var result = LiberaNative.libera_render_description_draw_list_string(Handle, draw, list, index, part, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_draw_list_string");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_draw_list_string(Handle, draw, list, index, part, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_draw_list_string");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal T[] DrawValues<T>(uint draw, uint list) where T : unmanaged
        {
            var result = LiberaNative.libera_render_description_draw_values(Handle, draw, list, IntPtr.Zero, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_draw_values");
            if (size == 0) return Array.Empty<T>();
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new T[(int)size];
            fixed (T* roomAt = room)
                result = LiberaNative.libera_render_description_draw_values(Handle, draw, list, (IntPtr)roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_draw_values");
            return room;
        }

        internal uint LodDefaultTier()
        {
            uint tier;
            NativeDescriptions.Require(LiberaNative.libera_render_description_lod_default_tier(Handle, out tier), "libera_render_description_lod_default_tier");
            return tier;
        }

        internal uint LevelCount()
        {
            uint count;
            NativeDescriptions.Require(LiberaNative.libera_render_description_level_count(Handle, out count), "libera_render_description_level_count");
            return count;
        }

        internal int DrawLevelsEntry(uint index)
        {
            int entry;
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_levels_entry(Handle, index, out entry), "libera_render_description_draw_levels_entry");
            return entry;
        }

        internal uint DrawMayShareBatch(uint index, uint gpuParticles)
        {
            uint may;
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_may_share_batch(Handle, index, gpuParticles, out may), "libera_render_description_draw_may_share_batch");
            return may;
        }

        internal uint ProceduralCount()
        {
            uint count;
            NativeDescriptions.Require(LiberaNative.libera_render_description_procedural_count(Handle, out count), "libera_render_description_procedural_count");
            return count;
        }

        internal NativeProceduralResource Procedural(uint index)
        {
            var resource = new NativeProceduralResource { structSize = (uint)sizeof(NativeProceduralResource) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_procedural(Handle, index, ref resource), "libera_render_description_procedural");
            return resource;
        }

        internal string ProceduralIdentity(uint index)
        {
            var result = LiberaNative.libera_render_description_procedural_identity(Handle, index, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_identity");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_procedural_identity(Handle, index, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_identity");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal string ProceduralAssetName(uint index)
        {
            var result = LiberaNative.libera_render_description_procedural_asset_name(Handle, index, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_asset_name");
            if (size == 0) return "";
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_procedural_asset_name(Handle, index, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_asset_name");
            return Encoding.UTF8.GetString(room, 0, (int)size);
        }

        internal string ProceduralLeftOut(uint index, string effect)
        {
            fixed (byte* effectAt = Text(effect, stackalloc byte[LiberaFxPackageNames.TextRoom]))
            {
                var result = LiberaNative.libera_render_description_procedural_left_out(Handle, index, effectAt, null, 0, out var size);
                if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_left_out");
                if (size == 0) return "";
                var room = new byte[(int)size];
                fixed (byte* roomAt = room)
                    result = LiberaNative.libera_render_description_procedural_left_out(Handle, index, effectAt, roomAt, size, out size);
                if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_procedural_left_out");
                return Encoding.UTF8.GetString(room, 0, (int)size);
            }
        }

        internal byte[] DrawRenderGraph(uint draw)
        {
            var result = LiberaNative.libera_render_description_draw_render_graph(Handle, draw, null, 0, out var size);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) throw NativeDescriptions.Failed(result, "libera_render_description_draw_render_graph");
            if (size == 0) return Array.Empty<byte>();
            if (size > int.MaxValue) throw new OutOfMemoryException();
            var room = new byte[(int)size];
            fixed (byte* roomAt = room)
                result = LiberaNative.libera_render_description_draw_render_graph(Handle, draw, roomAt, size, out size);
            if (result != NativeResult.Ok) throw NativeDescriptions.Failed(result, "libera_render_description_draw_render_graph");
            return room;
        }

        internal NativeDrawCpuSpriteGpu DrawCpuSpriteGpu(uint draw)
        {
            var info = new NativeDrawCpuSpriteGpu { structSize = (uint)sizeof(NativeDrawCpuSpriteGpu) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_cpu_sprite_gpu(Handle, draw, ref info), "libera_render_description_draw_cpu_sprite_gpu");
            return info;
        }

        internal NativeDrawRibbon DrawRibbon(uint draw)
        {
            var ribbon = new NativeDrawRibbon { structSize = (uint)sizeof(NativeDrawRibbon) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_ribbon(Handle, draw, ref ribbon), "libera_render_description_draw_ribbon");
            return ribbon;
        }
    }
}

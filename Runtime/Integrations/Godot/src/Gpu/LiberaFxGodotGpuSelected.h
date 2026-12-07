// Included inside PackageGpuRenderer::Impl, exclusively under LIBERAFX_GODOT_TEST_HOOKS:
// selected-frame, recorded-receipt and inactive-recording verification. Bodies are in
// LiberaFxGodotGpuSelected.cpp.
// Included inside Impl, exclusively under LIBERAFX_GODOT_TEST_HOOKS.
// Main-thread serialized validation path, NOT an asynchronous/public API.
// Selection is local to the diagnostic/controller session: Impl must not own these
// snapshots (the emitter deleter retains Impl and would form a strong cycle).
struct SelectedSpatialConsumer;
struct SceneConsumerRegistry;
struct CommittedFrame final {
    std::shared_ptr<SelectedSpatialConsumer> spatial;
    std::shared_ptr<SceneConsumerRegistry> scenes;
    gpu::VerificationHostFrame::Frame host;
    gpu::VerificationTopologyFrame::Frame topology;
    std::shared_ptr<const Emitter> owner;
    EmitterFrame cpuFrame;
    double elapsed = 0, delta = 0;
    RID output;
    std::uint32_t selector = 0;
    std::array<std::uint32_t, 9> receipt{};
    std::shared_ptr<gpu::GenerationEpoch> admission = std::make_shared<gpu::GenerationEpoch>();
};
using SelectedFrame = std::shared_ptr<const CommittedFrame>;

struct FrameProposal final {
    gpu::VerificationHostFrame::Frame host;
    SelectedFrame expected;
    gpu::GenerationTicket sourceTicket;
    gpu::GenerationTicket admissionTicket;
    gpu::GenerationTicket physicalTicket;
    std::shared_ptr<Emitter> candidate;
    std::array<std::uint32_t, 9> receipt{};
    double elapsed = 0, delta = 0;
};

struct SelectedLease final {
    SelectedFrame snapshot;
    gpu::GenerationTicket admission, physical, scope;

    auto isCurrent() const -> bool
    {
        return snapshot && admission.isCurrent() && physical.isCurrent() && scope.isCurrent() &&
            snapshot->host && snapshot->host->isCurrent() && !snapshot->host->terminal() &&
            scope.origin == snapshot->owner->scopeEpoch;
    }
};


// Private image ABI: one header row, then the unchanged particle/custom rows.
// Five RGBA32F texels carry all nine receipt uints plus the selector as u16 pairs.
static auto selectedImageMatches(const Emitter& owner, const PackedByteArray& image,
    const std::array<std::uint32_t, 9>& receipt, std::uint32_t selector) -> bool;

static auto prepareSelectedMaterial(Emitter& candidate, const std::array<std::uint32_t, 9>& receipt,
    std::uint32_t selector, String& error) -> Result;

auto acquireSelected(const SelectedFrame& selected) const -> SelectedLease
{
    if (!Thread::is_main_thread() || stopping || !selected || selected->selector == 0 ||
        !selected->owner || !selected->owner->privateSelectionFixture)
    {
        return {};
    }
    auto lease = SelectedLease{selected, gpu::captureGeneration(selected->admission),
        gpu::captureGeneration(selected->owner->epoch), selected->owner->sourceTicket};
    return lease.isCurrent() ? lease : SelectedLease{};
}

auto stageFromExpectedSource(const SelectedFrame& expected, const EmitterFrame& inputs,
    FrameProposal& proposal, double elapsed, double delta, String& error, bool rejectSeal = false,
    bool forceRoot = false, bool lifecyclePulse = false) -> Result;

// Included inside Impl, TEST_HOOKS only. This is a REAL native 3D scene, but
// exclusively offscreen. No SceneTree node, RID, resource or native texture
// escapes. Ordinary attachEmitter remains forbidden for selected generations.
enum class SceneAliasKind { ExclusiveNative, ExternalNodeOrResource };

struct SceneConsumerRegistry final {
    std::shared_ptr<const Emitter> owner;
    gpu::VerificationHostFrame::Frame host;
    std::array<std::uint32_t, 9> receipt{};
    std::uint32_t selector = 0;
    std::shared_ptr<gpu::GenerationEpoch> admission = std::make_shared<gpu::GenerationEpoch>();
    // Monotonic slots: expiry is NOT a native GPU-completion proof and must
    // never permit a quarantined slot to be reused. No allocation on close.
    std::array<std::weak_ptr<SelectedSpatialConsumer>, 4> consumers{};
    std::size_t used = 0;
};

struct SpatialResources final {
    std::shared_ptr<Impl> context;
    std::shared_ptr<const Emitter> owner;
    gpu::VerificationHostFrame::Frame host;
    std::shared_ptr<SceneConsumerRegistry> registry;
    gpu::GenerationTicket aliasAdmission;
    RenderingServer* server = nullptr;
    Ref<MultiMesh> mesh;
    RID viewport, scenario, instance, camera, environment;
    bool closed = false, completed = false, counted = false;
    // Installed BEFORE native allocation. Removed only on acknowledged GPU
    // completion, on the main thread. Failure deliberately quarantines the
    // WHOLE cohort, not just its RIDs or an already-dangling callback context.
    std::shared_ptr<SpatialResources> retention;
};

struct SpatialWork final {
    std::shared_ptr<SpatialResources> resources;
    Result result = Result::NotReady;
    std::atomic<bool> done{false};
    PackedByteArray pixels;
    std::int32_t draws = 0;
};

static auto spatialTask(const std::shared_ptr<SpatialWork>& work,
    std::function<Result(SpatialWork&)> task) -> Result;

static auto closeSpatialAdmission(SpatialWork& work) -> Result;

struct SelectedSpatialConsumer final {
    std::shared_ptr<SpatialResources> resources;

    auto close() -> Result
    {
        auto work = std::make_shared<SpatialWork>();
        work->resources = resources;
        return spatialTask(work, closeSpatialAdmission);
    }

    ~SelectedSpatialConsumer()
    {
        if (!resources)
        {
            return;
        }
        try
        {
            auto work = std::make_shared<SpatialWork>();
            work->resources = resources;
            const auto result = spatialTask(work, [](SpatialWork& task) -> Result
            {
                auto& state = *task.resources;
                if (closeSpatialAdmission(task) != Result::Ok)
                {
                    return Result::NotReady;
                }
                // Godot 4.7-stable: _flush_and_stall_for_all_frames submits
                // current commands AND waits previous/current driver fences.
                // It follows final instance/viewport removal on the SAME
                // render thread, not merely a frame_post_draw notification.
                const auto proof = state.context->device->buffer_get_data(state.owner->particles, 0, 4);
                if (proof.size() != 4)
                {
                    return Result::NotReady;
                }
                state.completed = true;
                if (state.counted)
                {
                    ++state.context->spatialConsumersCompleted;
                }
                return Result::Ok;
            });
            if (result == Result::Ok)
            {
                resources->retention.reset(); // Main-thread final resource/Host release.
                return;
            }
        }
        catch (...)
        {
            // Allocation/queue failure must not unpin native material/mesh,
            // sampled particle image, Host or the Impl callback target.
        }
        ++resources->context->spatialRetirementsUnproved;
        UtilityFunctions::push_error("Private Godot spatial retirement unproved; complete cohort quarantined");
    }
};

static auto closeSceneConsumers(const std::shared_ptr<SceneConsumerRegistry>& registry) -> Result;

auto prepareExclusiveSpatial(const std::shared_ptr<CommittedFrame>& frame, String& error,
    SceneAliasKind kind = SceneAliasKind::ExclusiveNative) -> Result;

auto readSelectedSpatial(const SelectedLease& lease, Dictionary& fields, String& error) -> Result;

auto commitSelected(SelectedFrame& selected, FrameProposal& proposal, String& error,
    bool spatial = false, bool rejectPreparedSpatial = false) -> Result;

auto readSelected(const SelectedLease& lease, PackedByteArray& particles, PackedByteArray& output,
    RID& selectedOutput, String& error) -> Result;

auto createSelectedFixture(SelectedFrame& output, String& error, bool lifecycleEvents = false) -> Result;

auto verifySelectedCommit(Dictionary& fields, String& error) -> bool;


    // Render-thread only, lazy: normal playback never compiles this variant.
    auto ensureTracePipeline(String& error) -> Result;

    auto bindSelectedPresentation(Emitter& candidate, String& error) -> Result;

    // Render-thread only. The sidecar and receipt are real candidate resources.
    auto setupRecordedReceipt(const Emitter& source, Emitter& candidate, String& error) -> Result;


    void recordReceipt(std::int64_t list, const Emitter& candidate, std::uint32_t start,
        std::uint32_t count, std::uint32_t phase);

    auto verifyActualRecordedReceipts(const Emitter& original, bool& scopeContract, String& error) -> bool;

    // Main-thread entry; commands go through the existing global render queue.
    // Inputs are already-sampled adapter settings and a pending CPU snapshot.
    // No host sampling, visual attachment, active clock update or publication.
    auto recordInactiveFrame(const Emitter& source, const EmitterFrame& frameInputs, std::shared_ptr<Emitter>& pending,
        double elapsed, double delta, double spawnPerSecond, String& error, bool rejectSealForVerification = false,
        std::shared_ptr<const void> preparedHost = {}) -> Result;

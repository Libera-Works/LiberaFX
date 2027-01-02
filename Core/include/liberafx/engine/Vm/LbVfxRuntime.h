#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include "liberafx/engine/Host/LbJobScheduler.h"
#include "liberafx/engine/Host/LbProfiler.h"
#include "liberafx/engine/Vm/LbExecutionDebugHooks.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
#include "liberafx/engine/Math/LbSeeds.h"

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

namespace cpu_particle_detail { struct PointSetLibrary; }
namespace vfx_runtime_detail {
struct ProgramAccess;
struct InstanceAccess;
struct OwnInputs;
// What a particle stage reads of the effect or Spawnable instance its system belongs to. #316: a phase (0 Start, 1 Loop,
// 2 End) and how long it has run (negative seconds: the time is before its start). #389: time, the seconds it has run.
struct OwnerPhase final { std::int32_t phase = 0; double seconds = 0, time = 0; };
}

enum class ValueType : std::uint8_t {
    None = 0,
    Float = 1,
    Int32 = 2,
    Vector2 = 3,
    Vector3 = 4,
    Vector4 = 5,
    Color = 6,
    Enum = 7,
    Matrix3x3 = 8,
    Matrix3x4 = 9,
    Matrix4x4 = 10
};

// Custom node ABI v2 (#144): typed ports, float values. Port types are liberafx::vm::LbVmType ids
// (1 Float, 2 Float2, 3 Float3, 4 Float4, 5 Int32, 6 Matrix3x3, 7 Matrix3x4, 8 Matrix4x4); Quaternion is Float4.
inline constexpr std::uint8_t kLbCustomMaxInputs = 16;
inline constexpr std::uint8_t kLbCustomMaxOutputs = 8;
inline constexpr std::uint8_t kLbCustomMaxBranches = 8;

// One typed value inside a packed float buffer: words = the type's word count, offset in words.
struct CustomValueSlot final {
    std::uint8_t type = 0;
    std::uint8_t isColor = 0;
    std::uint16_t words = 0;
    std::uint32_t offset = 0;
};
static_assert(sizeof(CustomValueSlot) == 8, "CustomValueSlot ABI size must remain stable.");

enum class CustomExecution : std::uint8_t { Parameter = 1, Signal = 2 };

struct CustomNodeInvocation;
struct LogicalNodeInvocation;
struct LogicalNodeDescriptor;
struct ValueNotePlace; // LbValueNotes.h
struct ValueNoteText;
// Parameter callbacks run on scheduler workers; signal callbacks run only from explicit
// owner-thread dispatch. Callbacks may not traverse the graph or allocate during execution.
using CustomNodeFunction = Result (*)(CustomNodeInvocation&) noexcept;
// Optional SoA entry (stage 4 batch path): one column pointer per input and output word, count particles each.
// No output column is the memory of an input column.
using CustomNodeBatchFunction = Result (*)(CustomNodeInvocation&, std::size_t count,
    const float* const* inputColumns, float* const* outputColumns) noexcept;
using CustomNodeInitialize = Result (*)(void* state, std::size_t stateBytes, void* context) noexcept;
using CustomNodeCleanup = void (*)(void* state, std::size_t stateBytes, void* context) noexcept;
using SignalObserver = Result (*)(void* context, const std::uint8_t nodeId[16]) noexcept;

// #500: what the result of a Parameter node follows from, beside its inputs. A node states it where it is defined. A node that states
// something here keeps nothing between calls, has no context and may run on several threads at once: particle stages then use
// worker threads, calculate a result that all particles share once, and may calculate it again after a Signal.
enum class CustomNodeReads : std::uint8_t {
    Unstated,   // nothing is known: one call per particle on one thread, and never a second one in a step
    Inputs,     // the inputs alone
    Step,       // also what stays the same during a step: the host's quality and finish state, Point Set counts, the instance's seeds
    Time        // also the clocks of what it runs for
};

struct CustomNodeDescriptor final {
    std::uint8_t typeId[16]{};
    std::uint32_t abiVersion = 0;
    CustomExecution execution = CustomExecution::Parameter;
    std::uint8_t inputCount = 0;
    std::uint8_t inputTypes[kLbCustomMaxInputs]{};
    std::uint8_t inputIsColor[kLbCustomMaxInputs]{};
    // Parameter nodes have 1 to 8 outputs; Signal nodes none.
    std::uint8_t outputCount = 0;
    std::uint8_t outputTypes[kLbCustomMaxOutputs]{};
    std::uint8_t outputIsColor[kLbCustomMaxOutputs]{};
    std::uint8_t branchCount = 0;
    std::size_t stateBytes = 0;
    CustomNodeFunction function = nullptr;
    CustomNodeBatchFunction functionBatch = nullptr;
    CustomNodeInitialize initialize = nullptr;
    CustomNodeCleanup cleanup = nullptr;
    void* context = nullptr;
    // Power-of-two alignment required for state (16 through 64). State storage is
    // placed at this alignment; workAlignment() reports the Program-wide requirement.
    std::size_t stateAlignment = 16;
    CustomNodeReads reads = CustomNodeReads::Unstated;
};

struct CustomNodeInvocation final {
    // Values are float (Int32 ports carry int32 bits). Input i starts at inputSlots[i].offset words, which is
    // always a multiple of 4 (so inputs[i * 4 + lane] addresses ports of up to 4 words); outputs likewise by
    // outputSlots. inputs, constants and outputs are 16-byte aligned. constants holds the input defaults in
    // the input layout.
    const float* inputs = nullptr;
    std::uint8_t inputCount = 0;
    const CustomValueSlot* inputSlots = nullptr;
    float* outputs = nullptr;
    std::uint8_t outputCount = 0;
    const CustomValueSlot* outputSlots = nullptr;
    const float* constants = nullptr;
    std::size_t constantCount = 0;
    void* state = nullptr;
    std::size_t stateBytes = 0;
    double time = 0; // what a Time node gives there (#389)
    std::uint8_t selectedBranch = 0xff;
    void* context = nullptr;
    double effectTime = 0;
    double frameDelta = 0;
    bool hasTimeContext = false;
    bool deferSignal = false;
    double delaySeconds = 0;
    // A terminal request is consumed by the owning host after signal execution.
    std::uint8_t forceScope = 0;
    std::uint8_t enterPhase = 0;
    const SignalPayload* signalPayload = nullptr;
    double realEffectTime = 0;
    double realInstanceAge = 0;
    double realFrameDelta = 0;
    // #109: the live quality tier of the owning instance (never null during evaluation).
    const HostQualitySnapshot* quality = nullptr;
    // #101: the scope's Point Set pick counts, two a set (points, primitives), as its particle world last saw them.
    const std::uint32_t* pointSetCounts = nullptr;
    std::uint32_t pointSetCountSize = 0;
    // #152: the events each Point Set has held so far (one a set; 0 for a set that is not Event Points).
    const double* pointSetEventTotals = nullptr;
    std::uint32_t pointSetEventTotalSize = 0;
    // #213: the owning effect instance's seed when the VM is an instance's Effect Graph or Emission (null elsewhere,
    // e.g. particle stages, whose Seeds already carry it). Random nodes mix it into their Seed.
    const std::uint32_t* instanceSeed = nullptr;
    // The time the graph was evaluated at: a particle's age in its stages, else the same as time. Emitter Rate counts it.
    double evaluationTime = 0;
    // #270: batch calls only. Every input column word is finite (the plan's producers checked them when they wrote
    // them), so a column path may skip its own input scan. False elsewhere.
    bool inputsFinite = false;
    // #416: with instanceSeed: the numbers drawn for the play, for a Random node or an Emission that does not follow the instance.
    math::DrawnSeeds drawnSeeds;
    // #534: the scope's Point Sets for the Point Set nodes of a program that the host evaluates; null elsewhere.
    const cpu_particle_detail::PointSetLibrary* pointSets = nullptr;
    // #581: with Result::ValueReplaced, what the author reads.
    const ValueNoteText* note = nullptr;
};

struct CustomNodeBinding final {
    const CustomNodeDescriptor* descriptor = nullptr;
    std::size_t stateOffset = 0;
    const LogicalNodeDescriptor* logicalDescriptor = nullptr;
};

using LogicalNodeUpdate = Result (*)(LogicalNodeInvocation&) noexcept;
using LogicalNodeSignal = Result (*)(LogicalNodeInvocation&) noexcept;
using LogicalNodeCommit = void (*)(LogicalNodeInvocation&) noexcept;

struct LIBERA_RUNTIME_CORE_API LogicalNodeDescriptor final {
    std::uint8_t typeId[16]{};
    std::uint32_t abiVersion = 0;
    std::uint8_t inputCount = 0;
    std::uint8_t inputWidths[4]{};
    std::uint8_t parameterCount = 0;
    std::uint8_t signalInputCount = 0;
    std::uint8_t outputWidth = 0;
    std::uint8_t signalBranchCount = 0;
    std::size_t stateBytes = 0;
    std::size_t stateAlignment = 16;
    LogicalNodeUpdate update = nullptr;
    LogicalNodeSignal onSignal = nullptr;
    LogicalNodeCommit commit = nullptr;
};

struct LogicalNodeInvocation final {
    const double* inputs = nullptr;
    std::uint8_t inputCount = 0;
    const std::uint8_t* inputWidths = nullptr;
    double* outputs = nullptr;
    std::uint8_t outputWidth = 0;
    void* state = nullptr;
    std::size_t stateBytes = 0;
    std::uint32_t configuration = 0;
    std::uint64_t eventTick = 0;
    std::uint8_t signalInputSlot = 0xff;
    std::uint64_t emittedBranches = 0;
    double time = 0;
    const HostQualitySnapshot* quality = nullptr;
    bool captureSignalValue = false;
    // Host simulation time, independent of a particle's authored age.
    double stepTime = 0;
    // #359 Set Variable: the state of the node that its configuration names.
    void* targetState = nullptr;
    std::size_t targetStateBytes = 0;
    const ValueNoteText* note = nullptr; // #581, as CustomNodeInvocation::note
};

struct LogicalQueuedSignal final {
    std::uint32_t nodeIndex = 0;
    std::uint8_t inputSlot = 0;
    std::uint8_t isRoot = 0;
    std::uint16_t reserved = 0;
};
static_assert(sizeof(LogicalQueuedSignal) == 8, "LogicalQueuedSignal ABI size must remain stable.");

// #384: a component of an input that somebody set for all instances of a program.
struct ProgramInputValue final {
    std::array<std::uint8_t, 16> nodeId{};
    std::uint32_t inputSlot = 0;
    std::uint32_t component = 0;
    bool isInt32 = false;
    std::int32_t intValue = 0;
    double floatValue = 0;
};

struct ProgramGameIoPort final {
    const char* name = nullptr;
    std::uint8_t nodeId[16]{};
    std::uint8_t additionalNodeIds[3][16]{};
    std::uint8_t kind = 0, width = 0, isColor = 0;
    std::uint8_t nodeCount = 0;
    // #144 stage 5: a World Position (Float3) or a world transform (Matrix: the reserved camera and discontinuity
    // properties): Core subtracts the instance origin on input and adds it on output.
    std::uint8_t isWorld = 0;
    // #196: the value of the signal port right before this one (same name).
    std::uint8_t signalValue = 0;
    // #290: the World Position of the Output Signal before it (after its value). 1: of every Signal; 2: only of those
    // that bring one out of a group, the others are sent from the effect's place.
    std::uint8_t signalPosition = 0;
    std::uint8_t isBool = 0; // #424: a number that is 0 or 1
};

// Immutable process-lifetime descriptors. IDs use Guid.TryWriteBytes(bigEndian: true).
LIBERA_RUNTIME_CORE_API const CustomNodeDescriptor* builtinNodes(std::size_t& count) noexcept;
LIBERA_RUNTIME_CORE_API const LogicalNodeDescriptor* logicalNodes(std::size_t& count) noexcept;

struct ValueHandle final {
    const void* programIdentity = nullptr;
    std::uint64_t generation = 0;
    std::uint64_t programGeneration = 0;
    std::uint32_t nodeIndex = 0;
    std::uint8_t componentCount = 0;
};

// #281: where one node output lies in every Instance of a Program, for a reader that asks each of them every frame.
// Instance::valueComponents fills it at the first read and again when the instance has another Program (a Program is
// immutable and its generation is never used twice), so nobody has to clear it.
struct ValueSource final {
    std::uint64_t programGeneration = 0; // 0: not looked up yet
    std::uint32_t operand = 0;
    std::uint8_t type = 0, words = 0;
};

struct ParameterHandle final {
    const void* programIdentity = nullptr;
    std::uint64_t generation = 0;
    std::uint64_t programGeneration = 0;
    std::uint32_t nodeIndex = 0;
    std::uint8_t inputSlot = 0;
    std::uint8_t component = 0;
};

struct SignalHandle final {
    const void* programIdentity = nullptr;
    std::uint64_t generation = 0;
    std::uint64_t programGeneration = 0;
    std::uint32_t nodeIndex = 0;
};

// Curve override storage belongs to the caller and must remain immutable until
// it is replaced at an idle boundary or the instance is deinitialized.
struct CurveKey final {
    double time = 0, value = 0, inSlope = 0, outSlope = 0;
    std::uint8_t interpolation = 0;
};
struct CurveOverrideView final {
    std::uint32_t nodeIndex = 0;
    const CurveKey* keys = nullptr;
    std::size_t count = 0;
};

struct DeferredSignal final {
    double time = 0;
    std::uint32_t nodeIndex = 0;
    std::uint8_t branch = 0;
    std::uint8_t branchGuardId = 0xff;
    bool usesBranchTime = false;
};
static_assert(sizeof(DeferredSignal) == 16, "DeferredSignal ABI size must remain stable.");

class Instance;
class LIBERA_RUNTIME_CORE_API Program final {
public:
    // The program and its bytecode must remain immutable and alive while instances use them.
    static Result load(const void* bytes, std::size_t size, Program& out,
                       const ProfilingHooks& profiling = {}) noexcept;
    // Custom nodes need caller-owned bindings (one entry per node). Built-ins are
    // resolved automatically if their type is absent from the caller's registry.
    // The bytecode, descriptor array and binding storage must outlive this Program and its Instances.
    static Result load(const void* bytes, std::size_t size,
                       const CustomNodeDescriptor* registry, std::size_t registryCount,
                       CustomNodeBinding* bindings, std::size_t bindingCount, Program& out,
                       const ProfilingHooks& profiling = {}) noexcept;
    std::size_t nodeCount() const noexcept { return nodeCount_; }
    bool isPureRestartable() const noexcept;
    std::size_t workBytes() const noexcept;
    // Bytes at the start of the work buffer that hold node values (the f32/i32 value area).
    std::size_t valueBytes() const noexcept { return valueBytes_; }
    // Caller-owned work storage must be aligned to this value and contain workBytes().
    std::size_t workAlignment() const noexcept;
    std::size_t parameterValueCount() const noexcept;
    // Defaults contain doubles and need at least defaultsAlignment() alignment.
    std::size_t defaultsAlignment() const noexcept;
    Result valueType(std::size_t nodeIndex, ValueType& out) const noexcept;
    // The type of an input default (PMAP); InvalidArgument when the node has no such slot.
    Result parameterType(std::size_t nodeIndex, std::uint8_t slot, ValueType& out) const noexcept;
    // The node's output port types (vm::LbVmType ids); InvalidArgument past the node's outputs.
    Result valueSlotType(std::size_t nodeIndex, std::uint8_t port, std::uint8_t& vmType) const noexcept;
    std::size_t bindingCount() const noexcept { return bindings_ != nullptr ? nodeCount_ : 0; }
    std::uint16_t version() const noexcept { return version_; }
    std::size_t gameIoPortCount() const noexcept { return gameIoPortCount_; }
    bool gameIoPort(std::size_t index, ProgramGameIoPort& out) const noexcept;
    // #424: only the Game I/O ports and the constants, so it needs no registry: what an engine's editor shows of an effect
    // that does not play. Such a Program runs no Instance.
    static Result readGameIo(const void* bytes, std::size_t size, Program& out) noexcept;
    // #369: whether the value of node follows from those of the sources within a call (Instance::overrideValue refreshes
    // them); node null: only whether everything that follows from them can. UnsupportedBinary: something that follows
    // has its new value only at the next evaluation. For the creation of a host, not for a frame.
    Result followsInCall(const std::uint8_t (*sources)[16], std::size_t count, const std::uint8_t node[16],
                         bool& out) const;
    // #384: for a group of instances. `nodes`: whose first input (slot 0) each instance has for itself, as what it catches when
    // it starts. Instances initialized without defaults then take parameters: these inputs lie in their own work, and all
    // others are read together, from the program or from takeConstants. An instance that is given one of the others gets a
    // copy of all of them, once, until it ends. Call it before the first instance is made; it can change workBytes().
    Result giveInputs(const std::uint8_t (*nodes)[16], std::size_t count) noexcept;
    bool sharesConstants() const noexcept { return ownInputs_ != nullptr; }
    // The program's constants with these inputs changed, to give to takeConstants. No inputs: null.
    Result makeConstants(const ProgramInputValue* inputs, std::size_t count, std::shared_ptr<float[]>& out) const noexcept;
    // What the instances of this program read together from now on; gives back what it was (null: the program's own). No
    // instance may run. Tell each living one with Instance::followInput.
    void takeConstants(std::shared_ptr<float[]>& constants) noexcept { groupConstants_.swap(constants); }
    // #445: the id of a node, then those of the nodes around it, nearest first: what stands for the same value, what reads
    // it, then what it reads. The converter makes nodes that the author never placed; the first id the author knows is the
    // place to look at. For an error, not for a frame. Returns how many were written.
    std::size_t nodesAround(std::uint32_t nodeIndex, std::uint8_t (*out)[16], std::size_t capacity) const noexcept;
    // #581: where the notes of the instances that start after this go (Instance::tellsValuesTo).
    void tellsValuesTo(const ValueNotePlace* place) noexcept { valueNotes_ = place; }
    // A node had a value that it does not take. Any thread; cheap when it was told before. No place: nobody is told.
    void tellValue(const ValueNotePlace* place, std::uint32_t nodeIndex, const ValueNoteText* note) const noexcept;

private:
    // keepOthers: leaves out what only has a new value at the next evaluation, and what follows from that.
    auto markPureDependents(bool* dirty, const Instance* running, bool keepOthers = false) const noexcept -> Result;
    friend class Instance;
    // The CPU particle batch planner (#144 stage 4) reads the loaded blocks without copying them.
    friend struct vfx_runtime_detail::ProgramAccess;
    const std::uint8_t* bytes_ = nullptr;
    std::size_t size_ = 0;
    std::uint32_t nodeCount_ = 0;
    std::uint16_t version_ = 0;
    std::uint32_t flags_ = 0;
    std::uint64_t generation_ = 0;
    CustomNodeBinding* bindings_ = nullptr;
    bool readsPointSets_ = false; // #534: a node of LbPointSetNodes.h is bound as a built-in node
    // Block offsets into bytes_ (payload starts) and counts.
    std::size_t nodeIdsOffset_ = 0, nodeMapOffset_ = 0, codeOffset_ = 0, codeBytes_ = 0;
    std::size_t constantsOffset_ = 0, valuesOffset_ = 0, parametersOffset_ = 0, typesOffset_ = 0;
    std::size_t curvesOffset_ = 0, curveLutsOffset_ = 0;
    std::uint32_t curveLutCount_ = 0;
    std::uint32_t valueWords_ = 0, constantWords_ = 0, valueRecordCount_ = 0, parameterCount_ = 0;
    std::uint32_t typeCount_ = 0, curveKeyCount_ = 0;
    // Work layout (bytes from the start of work).
    std::size_t valueBytes_ = 0, constantCopyOffset_ = 0, stateBytes_ = 0, workBytes_ = 0;
    bool constantsInWork_ = false;
    std::size_t signalStackOffset_ = 0;
    std::size_t signalStackCapacity_ = 0;
    std::size_t gameIoMetadataOffset_ = 0;
    std::uint16_t gameIoPortCount_ = 0;
    std::size_t enumBranchMetadataOffset_ = 0;
    std::size_t enumSelectRecordsOffset_ = 0;
    std::size_t enumGuardRecordsOffset_ = 0;
    std::size_t enumGuardValuesOffset_ = 0;
    std::size_t branchClockOffset_ = 0;
    std::uint16_t enumValueCount_ = 0;
    std::uint16_t enumSelectCount_ = 0;
    std::uint16_t branchGuardCount_ = 0;
    std::size_t logicalEventMetadataOffset_ = 0;
    std::size_t logicalInstructionRecordsOffset_ = 0;
    std::size_t logicalSignalRoutesOffset_ = 0;
    std::size_t logicalEventMaskOffset_ = 0;
    std::size_t logicalDirtyOffset_ = 0;
    std::size_t logicalQueueOffset_ = 0;
    std::size_t signalPayloadQueueOffset_ = 0;
    std::size_t logicalQueueCapacity_ = 0;
    std::uint16_t logicalInstructionCount_ = 0;
    std::uint32_t logicalSignalRouteCount_ = 0;
    // #276: every node decoded once at load (vfx_runtime_detail::decodedNode): 4 words per node, then the operand
    // words, so the node loop does not re-read the node map and instruction header per node and evaluation. Shared by
    // copies of the Program; null when it could not be allocated (the loop then reads the bytes, same results).
    std::shared_ptr<const std::uint32_t[]> decoded_;
    // #297: in decoded_, the nodes to run while the instance's constants are unchanged (Instance::constantsChanged_).
    std::size_t steadyNodesAt_ = 0;
    std::uint32_t steadyNodeCount_ = 0;
    // #384: see giveInputs. sharedConstants: groupConstants_, or the constants in the program's bytes.
    auto sharedConstants() const noexcept -> const float*;
    std::shared_ptr<const vfx_runtime_detail::OwnInputs> ownInputs_;
    std::shared_ptr<float[]> groupConstants_;
    const ValueNotePlace* valueNotes_ = nullptr; // #581
};

class LIBERA_RUNTIME_CORE_API Instance final {
public:
    ~Instance();
    // Owner thread only, not during evaluation/signal dispatch. Context and
    // callback code must outlive this Instance, including native state cleanup.
    Result setProfiling(const ProfilingHooks& profiling) noexcept;
    // Attach after initialize, while idle. Currently limited to unguarded pure
    // numeric programs; unsupported control/stateful nodes are rejected.
    // Hooks and their context must outlive the job. Detach before reinitializing.
    Result setDebugHooks(const ExecutionDebugHooks& hooks) noexcept;
    // Call control/read methods from one owner thread; the scheduler runs parameter callbacks on a worker.
    // Work is owned by the caller, must satisfy Program::workAlignment(), and must
    // remain alive until all jobs complete. Optional defaults must satisfy
    // Program::defaultsAlignment().
    Result initialize(const Program& program, double* work, std::size_t workCount) noexcept;
    // The optional defaults buffer is caller-owned, separate from work, and has parameterValueCount() lanes.
    Result initialize(const Program& program, double* work, std::size_t workCount,
                      double* defaults, std::size_t defaultsCount) noexcept;
    // Cleanup at an idle boundary without ending the Instance object's lifetime
    // or freeing caller-owned buffers. Existing handles are invalidated.
    Result deinitialize() noexcept;
    // #581: where the notes of its nodes go; the place outlives the Instance. After initialize, for a Program that several
    // hosts share and that therefore names no place.
    void tellsValuesTo(const ValueNotePlace* place) noexcept { valueNotes_ = place; }
    Result bindValue(const std::uint8_t nodeId[16], ValueHandle& out) const noexcept;
    Result bindParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                         std::uint8_t component, ParameterHandle& out) const noexcept;
    // Validates a proposed value without initializing node state or mutating an instance.
    static Result validateParameter(const Program& program, const std::uint8_t nodeId[16],
                                    std::uint8_t inputSlot, std::uint8_t component,
                                    bool isInt32, std::int32_t intValue, double floatValue) noexcept;
    static Result defaultParameter(const Program& program, const std::uint8_t nodeId[16],
                                   std::uint8_t inputSlot, std::uint8_t component,
                                   double& out) noexcept;
    static Result findCurve(const Program& program, const std::uint8_t nodeId[16],
                            std::uint32_t& outIndex) noexcept;
    static Result validateCurveKeys(const CurveKey* keys, std::size_t count) noexcept;
    Result setCurveOverrides(const CurveOverrideView* overrides, std::size_t count) noexcept;
    Result bindSignal(const std::uint8_t nodeId[16], SignalHandle& out) const noexcept;
    Result value(const ValueHandle& handle, double out[4]) const noexcept;
    Result valueInt32(const ValueHandle& handle, std::int32_t& out) const noexcept;
    Result parameter(const ParameterHandle& handle, double& out) const noexcept;
    Result setParameter(const ParameterHandle& handle, double value) noexcept;
    Result setParameterInt32(const ParameterHandle& handle, std::int32_t value) noexcept;
    // #384: Program::takeConstants changed this input for all instances. This one takes the value over where it has the input
    // for itself, and evaluates everything again.
    Result followInput(const ParameterHandle& handle, double value) noexcept;
    // #196: writes a node's evaluated value now, between evaluations (handle.componentCount finite float lanes), and
    // refreshes the pure nodes that read it, so signal work dispatched before the next evaluation reads it (a Game
    // I/O signal's value). Busy while running.
    Result overrideValue(const ValueHandle& handle, const double* values) noexcept;
    // #402: the same in parts, for values that change many times between two evaluations. following: what follows from
    // the nodes, found once; a node with a state keeps its value. Then for each change writeValue for the nodes that
    // change (with their inputs, setParameter) and refreshFollowing.
    static constexpr std::size_t kLbFollowing = 10000; // the most nodes of a program
    Result following(const ValueHandle* handles, std::size_t count, bool* out) const noexcept; // out: kLbFollowing
    Result writeValue(const ValueHandle& handle, const double* values) noexcept;
    Result refreshFollowing(const bool* following) noexcept;
    // Set before each evaluation. Values are supplied by the effect host;
    // frameDelta is the game's frame delta, not an internal scheduler substep.
    Result setTimeContext(double effectTime, double frameDelta) noexcept;
    Result setTimeContext(double effectTime, double frameDelta, double realEffectTime,
                          double realInstanceAge, double realFrameDelta) noexcept;
    Result refreshTimeContext() noexcept;
    double effectTime() const noexcept { return pendingEffectTime_; } // as last set
    double realEffectTime() const noexcept { return realEffectTime_; }
    double realInstanceAge() const noexcept { return realInstanceAge_; }
    double realFrameDelta() const noexcept { return realFrameDelta_; }
    Result clearTimeContext() noexcept;
    Result setHostQuality(const HostQualitySnapshot& snapshot) noexcept;
    const HostQualitySnapshot& hostQuality() const noexcept { return quality_; }
    // #213: the effect instance's seed for this VM's Random nodes (docs/design/shared-random.md, "Instance seeds");
    // set by the spawnable host for the root and spawned instances. Kept across initialize.
    // drawn: the numbers drawn for the play (#416).
    void setInstanceSeed(std::uint32_t seed, const math::DrawnSeeds& drawn = {}) noexcept
    {
        instanceSeed_ = seed;
        drawnSeeds_ = drawn;
        hasInstanceSeed_ = true;
    }
    // #101 Point Set Count (Emission): the scope's Point Set pick counts, two a set (points, primitives); at most
    // kMaxPointSetCounts values (the rest are dropped). The particle world publishes them before each evaluation.
    // #153: the instance keeps the pointers, not a copy (every per-particle VM carried two fixed 512-byte arrays it
    // never used): the arrays stay valid and unchanged until the next call or until the instance is destroyed.
    static constexpr std::uint32_t kMaxPointSetCounts = 128;
    // #152: `eventTotals` (size / 2 values, may be null) are the events each set has held so far (Event Points).
    void setPointSetCounts(const std::uint32_t* counts, std::uint32_t size, const double* eventTotals = nullptr) noexcept;
    // #534: the Point Sets that the Point Set nodes of this program read. The particle world gives its own, kept as the counts are.
    void setPointSets(const cpu_particle_detail::PointSetLibrary* sets) noexcept { pointSets_ = sets; }
    // Whether the program has such a node.
    bool readsPointSets() const noexcept { return program_ != nullptr && program_->readsPointSets_; }
    // `pending`, when given, counts the instances sharing it that hold a force request (a pool skips its scan at 0).
    Result enableForceRequests(std::atomic<std::uint32_t>* pending = nullptr) noexcept;
    // bindParameter for an input that nothing is wired to (InvalidValueType when it is connected): the check
    // setUnconnectedParameter makes, without writing.
    Result bindUnconnectedParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot, std::uint8_t component,
                                    ParameterHandle& out) const noexcept;
    Result pendingForceRequest(std::uint8_t& scope) const noexcept;
    Result updateAsync(double time, Enqueue enqueue, void* queueContext) noexcept;
    Result updateAsync(double time, const JobScheduler& scheduler) noexcept
    {
        return updateAsync(time, scheduler.enqueue, scheduler.context);
    }
    // Slots are A/B (0/1) for operations and the declared input port index for custom, logical and
    // matrix nodes (docs/design/bytecode.md, PMAP).
    Result setParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                        std::uint8_t component, double value) noexcept;
    // Capture targets must not have a connected producer, which would mask
    // their default. This is separate from the legacy setParameter behavior.
    Result setUnconnectedParameter(const std::uint8_t nodeId[16], std::uint8_t inputSlot,
                                   std::uint8_t component, double value) noexcept;
    Result result() const noexcept;
    // #445: the node whose evaluation or Signal gave the last error `error` since initialize (Program::nodesAround), as an
    // index into the program; kLbNoFailedNode when no node of this instance gave it. Written on the way out of an error
    // only.
    static constexpr std::uint32_t kLbNoFailedNode = 0xffffffffu;
    std::uint32_t failedNode(Result error) const noexcept { return error == failedResult_ ? failedNode_ : kLbNoFailedNode; }
    const Program* program() const noexcept { return program_; }
    Result setSignalObserver(SignalObserver observer, void* context) noexcept;
    Result value(const std::uint8_t nodeId[16], double& out) const noexcept;
    // Values of at most four words (Int32 as its integer value); a matrix reports InvalidValueType. port: the
    // node's output port (#144: each output of a multi-output node such as Break Vector is its own value).
    Result valueComponents(const std::uint8_t nodeId[16], double out[4], std::uint8_t& componentCount,
                           std::uint8_t port = 0) const noexcept;
    // The same with the node's place kept by the caller: one ValueSource for each (node, port). For one thread at a time.
    Result valueComponents(const std::uint8_t nodeId[16], std::uint8_t port, ValueSource& source, double out[4],
                           std::uint8_t& componentCount) const noexcept;
    // #144 typed read: output port of a node as raw words (Int32 as bits), vmType an LbVmType id.
    Result valueWords(const std::uint8_t nodeId[16], std::uint8_t port, std::uint8_t& vmType,
                      float out[16], std::uint8_t& wordCount) const noexcept;
    // Synchronous, owner-thread-only execution after a successful update.
    // maxInstructions bounds all callbacks across the depth-first traversal. An error
    // stops the remaining branches without rolling back callbacks already executed.
    Result dispatchSignal(const std::uint8_t entryNodeId[16], double time,
                         std::size_t maxInstructions) noexcept;
    Result dispatchSignal(const SignalHandle& entry, double time,
                          std::size_t maxInstructions) noexcept;
    // Drain compiler-generated logical Signal events FIFO, then refresh only dirty pure numeric dependents.
    // Call on the owner thread after a successful update and before producing render data.
    Result dispatchGeneratedSignals(std::size_t maxInstructions) noexcept;
    // A dispatch that an observer refused stopped before that node; dispatchGeneratedSignals goes on from there.
    bool signalsPending() const noexcept { return logicalQueueCount_ != 0 || generatedSignalsPending_; }
    // Caller-owned bounded storage; configure only while no work is pending.
    // `pending`, when given, counts the instances sharing it that hold deferred signals (#257: a pool skips its
    // per-instance scan at 0).
    // #376: the same in a list that grows with the Signals that wait. The caller keeps it alive, and may use it again.
    Result setDeferredSignalStorage(std::vector<DeferredSignal>& storage, std::atomic<std::uint32_t>* pending = nullptr) noexcept;
    Result setDeferredSignalStorage(DeferredSignal* storage, std::size_t capacity,
                                    std::atomic<std::uint32_t>* pending = nullptr) noexcept;
    // node: the Delay that waits.
    Result nextDeferredSignal(double& time, bool& hasSignal, std::uint32_t* node = nullptr) const noexcept;
    // #376: the Signals that are due before `time` are due at `time`, in the order they had.
    Result postponeDeferredSignals(double time) noexcept;
    // Evaluate at the due time first. Consumes the continuation before dispatch.
    // drop: takes it out and starts nothing (#581, when Signals start each other without end).
    Result dispatchDeferredSignal(double time, std::size_t maxInstructions, bool drop = false) noexcept;
    Result clearDeferredSignals() noexcept;
    std::size_t capacityGrowthCount() const noexcept { return 0; }

private:
    // Batched evaluation (#151: the Render Graph batch) gives custom calls the context an update would.
    friend class Program; // markPureDependents asks for the open branches
    friend struct vfx_runtime_detail::InstanceAccess;
    enum class Phase : std::uint8_t { Idle, Running, Complete };
    static void run(void* context) noexcept;
    Result evaluate(bool pureRefresh = false, const bool* dirty = nullptr) noexcept;
    Result beforeDebugNode(std::uint32_t index) noexcept;
    Result debugOperands(std::uint32_t index, const std::uint32_t* sources, const std::uint8_t* types,
        const std::uint8_t* flags, std::size_t count,
        const std::uint8_t* signalSource = nullptr) noexcept;
    Result debugEnumSelect(std::uint32_t index, std::uint32_t selector, std::uint32_t selectedSource,
        const float* selected, std::uint8_t type, std::uint8_t flags) noexcept;
    Result evaluateEnumSelect(std::uint32_t index, std::uint32_t target) noexcept;
    Result callCustom(std::uint32_t index, const std::uint32_t* operands, const SignalPayload* payload,
        const std::uint8_t* signalSource, CustomNodeInvocation* invocationOut = nullptr) noexcept;
    bool guardMatches(std::uint32_t guardIndex) const noexcept;
    bool isPureNode(std::uint32_t index) const noexcept;
    std::int32_t selectorValue(std::uint32_t nodeIndex) const noexcept;
    const float* operandPointer(std::uint32_t operand) const noexcept;
    Result findValue(const std::uint8_t nodeId[16], std::uint8_t port, ValueSource& out) const noexcept;
    // #581 (LbValueRules.h): a node got or made a value that is no number. `kind` is a NodeKind.
    auto readsFinite(std::uint32_t index, std::uint16_t op, std::uint8_t kind, const std::uint32_t* operands) const noexcept -> bool;
    void tellWrong(std::uint32_t index, const ValueNoteText* note) noexcept;
    std::uint32_t sourceNodeOf(std::uint32_t operand) const noexcept;
    Result findParameter(std::uint32_t nodeIndex, std::uint8_t slot, std::uint32_t& record) const noexcept;
    Result callLogical(std::uint32_t index, const std::uint32_t* operands, std::uint8_t signalSlot,
        std::uint64_t serial, int mode, const std::uint8_t* signalSource, std::uint64_t& emitted,
        bool& captured) noexcept;
    Result gatherInputs(std::uint32_t index, const std::uint32_t* sources, std::size_t count,
        const std::uint8_t* types, float* inputs, float* constants, CustomValueSlot* slots) const noexcept;
    const float* constantBase() const noexcept;
    // #384: the words of a constant, wherever this instance has it.
    auto constantWords(std::uint32_t offset) const noexcept -> const float*;
    auto parameterWords(std::uint32_t offset) noexcept -> float*;
    float* values() const noexcept { return reinterpret_cast<float*>(work_); }
    Result updateBranchClocks(std::uint32_t guardId, bool& active) noexcept;
    bool isBranchActive(std::uint32_t guardId) const noexcept;
    Result dispatchSignalInternal(const SignalHandle& entry, double time,
                                  std::size_t maxInstructions, int resumeBranch) noexcept;
    Result drainLogicalSignals(std::size_t maxInstructions, bool seedGenerated) noexcept;
    Result runLogicalSignals(std::size_t maxInstructions, bool seedGenerated) noexcept;
    std::uint32_t firstLogicalNode() const noexcept;
    Result refreshDirtyPure() noexcept;
    auto failed(std::uint32_t nodeIndex, Result error) noexcept -> Result;
    void cleanupStates() noexcept;

    const Program* program_ = nullptr;
    const ValueNotePlace* valueNotes_ = nullptr;
    double* work_ = nullptr;
    double* defaults_ = nullptr;
    // #384: what hardly any instance has, made when something sets it and kept until the instance goes. Each instance has its
    // own, so a debugger that is attached to one does not reach the others.
    struct Extras final {
        ProfilingHooks profiling;
        ExecutionDebugHooks debugging;
        const CurveOverrideView* curveOverrides = nullptr;
        std::size_t curveOverrideCount = 0;
        std::unique_ptr<double[]> constants; // defaults_ then points here (parameterWords)
    };
    std::unique_ptr<Extras> extras_;
    auto extras() const noexcept -> const Extras&;
    auto makeExtras() noexcept -> Extras*; // null: no memory
    double time_ = 0;
    // #368: what a Time node adds to time_ (InstanceAccess::setTimeNode): a Render Graph updates at time 0, so only its
    // Time nodes see the time of the effect it draws.
    double timeNodeOffset_ = 0;
    // The time of the scope the graph stands for (#389): a particle stage is evaluated at the particle's age.
    double nodeTime() const noexcept { return ownerPhase_ != nullptr ? ownerPhase_->time : time_ + timeNodeOffset_; }
    double effectTime_ = 0, frameDelta_ = 0;
    double pendingEffectTime_ = 0, pendingFrameDelta_ = 0;
    double realEffectTime_ = 0, realInstanceAge_ = 0, realFrameDelta_ = 0;
    double pendingRealEffectTime_ = 0, pendingRealInstanceAge_ = 0, pendingRealFrameDelta_ = 0;
    std::uint64_t generation_ = 0;
    std::size_t initializedStateCount_ = 0;
    // The small ones lie together.
    bool pendingTimeContext_ = false, evaluatedTimeContext_ = false;
    bool dispatching_ = false;
    // #297: a parameter or value was written since the last complete evaluation, so the next one runs every node,
    // also the ones that only read constants (Program::steadyNodesAt_).
    bool constantsChanged_ = true;
    // #581: a value here may be an infinity or NaN, so what leaves the graph looks at it (LbValueRules.h). `forSelect_`: the node
    // that runs is read by Selects only (#359): it tells nothing, but sets `selectNote_`, and the Select that chooses it tells it (WrongSources).
    bool wrongValues_ = false, forSelect_ = false;
    bool forceRequestsEnabled_ = false;
    std::uint8_t forceScope_ = 0;
    std::uint8_t currentPhase_ = 0, pendingPhase_ = 0;
    bool hasInstanceSeed_ = false;
    bool generatedQueueSeeded_ = false;
    bool generatedSignalsPending_ = false;
    std::atomic<Phase> phase_{Phase::Idle};
    Result result_ = Result::NotReady;
    Result failedResult_ = Result::Ok; // #445
    std::uint32_t failedNode_ = kLbNoFailedNode;
    std::uint32_t instanceSeed_ = 0;
    math::DrawnSeeds drawnSeeds_;
    std::uint32_t pointSetCountSize_ = 0, pointSetEventTotalSize_ = 0;
    std::atomic<std::uint32_t>* forcePending_ = nullptr;
    std::atomic<std::uint32_t>* deferredPending_ = nullptr;
    void setDeferredCount(std::size_t count) noexcept;
    void setForceScope(std::uint8_t scope) noexcept;
    double phaseStartTime_ = 0, pendingPhaseTime_ = 0;
    // #316: set in a particle stage's VM (InstanceAccess::setOwnerPhase): Current Phase, Phase Time and
    // what reads the time (nodeTime) take it from there.
    const vfx_runtime_detail::OwnerPhase* ownerPhase_ = nullptr;
    HostQualitySnapshot quality_{};
    const std::uint32_t* pointSetCounts_ = nullptr;
    const double* pointSetEventTotals_ = nullptr;
    const cpu_particle_detail::PointSetLibrary* pointSets_ = nullptr;
    DeferredSignal* deferredSignals_ = nullptr;
    std::size_t deferredCapacity_ = 0;
    std::vector<DeferredSignal>* deferredStore_ = nullptr; // #376: where they lie, when the list may grow
    auto growDeferredSignals() noexcept -> Result;
    auto deferredDue(const DeferredSignal& item) const noexcept -> double;
    std::size_t deferredCount_ = 0;
    std::size_t logicalQueueHead_ = 0;
    std::size_t logicalQueueCount_ = 0;
    std::uint64_t evaluationSerial_ = 0;
    std::uint64_t pendingEvaluationSerial_ = 0;
    SignalObserver signalObserver_ = nullptr;
    void* signalObserverContext_ = nullptr;
    const ValueNoteText* selectNote_ = nullptr; // #581
    std::uint64_t updateSerial_ = 0;
};

}

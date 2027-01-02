#pragma once

#include "LbPlayRecord.h"
#include "LbScopeRecord.h"
#include "../Fields/LbWorldField.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace liberafx::spawnable_host_detail {
// The values that one play of an effect changes. A host that is used again gets a new one (SpawnableHost::Impl::restartPlay),
// so a member added here starts again without anybody thinking of it. What has room to keep, what the engine sets for the
// life of the host and what is made from the package are in SpawnableHost::Impl.
struct HostPlay {
  // LbStateSignals.cpp (#352).
  spawnable_host_detail::PlayRecord play;
  GoneReason instanceEnd = GoneReason::Ended; // of the instances that leave now
  // #289: hidden / frozen by the game, and the Stop Signal already sent.
  bool gameHidden = false, gameFrozen = false;
  NameId stopSignalSent;
  // #233 (quality-lod.md §8.3): the game's priority override and the world's last decision. Stopped: every group and system
  // stops like a Stop row at this boundary.
  bool budgetPriorityOverridden = false;
  std::int32_t budgetPriorityOverride = 0;
  BudgetReport budgetReport;
  BudgetEpoch budgetEpoch;           // the world's reset counter the report was applied under (null: none)
  std::uint64_t budgetEpochSeen = 0; // its value then
  CpuParticleWorld::Drops retiredDrops{}; // #109: drops of instances that already ended
  // #196 / #257: valued signal firings (root and instance) accepted between two advances, the limit
  // (options.valuedSignalFiringsPerFrame, until somebody sets another for this play) and the firings it rejected since the host started (statistics).
  std::uint32_t valuedSignalFirings = 0, signalValueLimit = kLbDefaultValuedSignalFiringsPerFrame;
  std::uint64_t valuedSignalRejects = 0;
  CpuParticleWorld::FieldTruncations retiredTruncations{};
  EngineStatistics engineStatistics{};
  bool statisticsDue = true; // takeStatisticsTurn: the first frame, or a group started or ended
  double statisticsAt = 0;   // realElapsed of the last turn
  // Up to the last counter that an engine adds to: a counter of Core's own costs a host nothing here.
  static constexpr std::size_t kLbEngineCounts = [] {
    auto count = std::size_t{};
    for (auto index = std::size_t{}; index < limits::kLbCounterCount; ++index)
      if (limits::kLbCounters[index].engine) count = index + 1;
    return count;
  }();
  std::array<std::uint64_t, kLbEngineCounts> engineCounts{};
  std::uint64_t advanceCount = 0, advanceLastNs = 0, advanceMaxNs = 0, advanceTotalNs = 0;
  CpuParticleWorld *activeCpuParticles = nullptr;
  SpawnableHost *startsAlone = nullptr; // in its first step alone: startRoot captures its Fields, once its graph has values
  std::array<double, 16> boneOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // #165: the owner in the world, metres
  bool boneOwnerJumped = false;
  bool ownerJumped = false; // #437: until a step has run; read by every CPU world (useEmitterJump)
  // #632: the time of a step by the time in which the owner went its way, for the Emitter Delta of Spawn: 1, less when an advance drops time,
  // more in the first step after a jump, 0 in the steps of a jump (also of one while the effect stood still, noteStillOwner).
  double wayShare = 1;
  bool resumed = false;     // after a pause, until the next advance
  std::uint64_t stepNumber = 0; // #624: of the step that runs, from 1 (useEmitterJump)
  std::array<double, 16> passedOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // the owner at the last boundary
  std::array<double, 16> frameOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // the owner of the last advance
  std::uint64_t passedOwnerAhead = 0; // ticks: after a jump passedOwner is the owner of the frame, and the last step lies so far behind it
  bool toldFluidLeftOut = false, toldFluidHeldBack = false, toldDecalsLeftOut = false;
  // #581: a Point Set without its mesh or texture stops nothing. The start has asked the engine for them; while one is missing it is asked again.
  static constexpr double kLbPointSetAssetSeconds = .5;
  double pointSetAssetsAt = kLbPointSetAssetSeconds; // realElapsed of the next time
  bool toldPointSetAssets = false;
  std::size_t eventHead = 0;
  std::size_t eventCount = 0;
  std::size_t pendingForceEventHead = 0;
  std::uint32_t evaluationPass = 0; // #264: InstanceInfo::evaluatedPass
  double time = -1;
  spawnable_host_detail::RootScopeRecord rootScope; // #369: the root's life; InstanceInfo is an instance's
  CoordinateBasis coordinateBasis{};
  // #112: the last Owner Matrix in effect space (identity until the host sets one); its translation is the
  // origin the Post Process falloffs measure from.
  std::array<double, 16> ownerMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::array<double, 16> stepOwnerMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::array<double, 16> ownerCorrection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  // #144 stage 5: the instance origin O (effect coordinates, double). It is fixed by setOrigin, the first Owner Matrix
  // or the start, whichever comes first, and never rebased; child Spawnables share it. Every value inside the effect
  // is relative to O.
  std::array<double, 3> origin{};
  // What the rounding (fixOrigin) took from O. The effect's Fields stand at O + this, where the owner was at the start: a particle
  // born there is at the centre of its Field, not a few micrometres beside it.
  std::array<double, 3> originRest{};
  // World Field frame for a host advanced on its own (only itself in it).
  std::unique_ptr<world_field::Frame> selfFieldFrame;
  // Its own lingering wind (§4.6), so Linger also works in the preview.
  std::unique_ptr<world_field::LingerGrid> selfLinger;
  bool gpuRested = false;              // wayShare was 0 in an advance that no frame has seen yet
  double frameDelta = 0;
  double realElapsed = 0, effectElapsed = 0, realFrameDelta = 0, timeScale = 1;
  // #144 stage 5: the clocks accumulate in exact ticks (Core/Source/Host/LbTicks.h); realElapsed and effectElapsed are their
  // grid doubles.
  std::uint64_t realTicks = 0, effectTicks = 0;
  // #290: with a time scale, the real ticks since the scale last changed and the effect ticks given out for them. Taking
  // differences of the rounded total, not rounding each frame, makes the effect time independent of the frames.
  double tickScale = 1;
  std::uint64_t scaledRealTicks = 0, scaledEffectTicks = 0;
  // #419: how much of the package's warm-up has run. The engine's times do not know of it: they are this much later here.
  std::uint64_t warmedTicks = 0;
  bool warmingUp = false; // the first advance of an effect with a warm-up: nothing goes to the game
  bool warmSteps = false; // the steps of the last advance are those of a warm-up
  bool warmWind = false;  // selfLinger holds the wind of a warm-up that the effect world has not taken yet
  // #630: a heavy warm-up goes on in the next advances. Until it ends, the engine's time does not count (heldTicks).
  std::uint64_t heldTicks = 0;
  std::array<double, 16> warmOwner{}; // the owner of the start
  bool warmupGoesOn = false, warmupOver = false, warmupHides = false, keepSteps = false;
  // #147: fixed-step clock (packageData.fixedStepRate != 0). The engine's time arrives in fixedInputTicks; the
  // simulation runs whole steps of effect time on its own clock (realTicks/effectTicks above), and fixedPendingTicks
  // holds the effect time not yet stepped (always less than one step after an advance, except when a step failed).
  std::uint64_t fixedInputTicks = 0, fixedPendingTicks = 0, fixedDroppedTicks = 0;
  double fixedInputDelta = 0;
  std::uint32_t fixedStepsLast = 0;
  bool fixedStarted = false;
  bool renderInterpolation = kLbRenderInterpolationDefault; // #250, see SpawnableHost::Impl::renderBlend
  std::size_t stepFieldCount = 0, stepFieldWords = 0;
  HostQualitySnapshot quality{};
  bool qualityPublished = false; // the root and every instance have it (setHostQuality)
  std::uint32_t trulyRandomSeed = 0; // #416: of this play, for the systems set to Truly Random
  std::uint32_t rootSeed = 0; // #213: the root instance's seed: the effect's own until the game sets one
  std::uint64_t nextToken = 1;
  std::uint64_t nextScopeTag = 1;
  std::uint64_t currentOwnerTag = 0;
  bool ownerCorrectionActive = false; // #283, see ownerCorrection
  bool originFixed = false;           // #144, see origin
  bool started = false;
  bool pendingPump = false;
  Result failure = Result::Ok;
  // #581: an endless chain was found in the running call, so nothing more starts in it: no group, no Signal, no Delay that is
  // due now. What already plays goes on.
  bool dropping = false;
  bool askedToRead = false;
  bool readSinceAsked = false;
  double refusedSeconds = 0; // #647: what advanceBy was asked for when the game had to read first; the next one plays it too
  bool executionDebugAttached = false;
  bool instanceDebugAttached = false; // an instance had a debugger once: only then supportsSharedExecution looks at each
};
} // namespace liberafx::spawnable_host_detail

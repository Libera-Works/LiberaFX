#include "LiberaHandoffTimings.h"

namespace LiberaHandoffTimings
{
std::atomic<uint64> GCycles[static_cast<int32>(EStage::Count)];
std::atomic<bool> GDigestEnabled{false};
std::atomic<uint64> GDigest{1469598103934665603ull};
std::atomic<uint64> GPreparedTaken{0};
std::atomic<uint64> GMaterialWrites{0};
std::atomic<uint64> GValueParticles{0};
} // namespace LiberaHandoffTimings

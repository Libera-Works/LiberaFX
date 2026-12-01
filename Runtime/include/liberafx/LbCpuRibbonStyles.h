#pragma once

#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbTopologyRibbon.h"

namespace liberafx::topology {

// Align a complete CPU particle snapshot to the sorted topology nodes by
// particle identity, never by active-slot index. Width is the full particle
// size[0] multiplied by the caller's explicit nonnegative widthScale; color is
// the particle's linear, unpremultiplied RGBA. No material parameters or
// transforms are implied. The domain has particle=0 and must match every node.
//
// The caller must capture the particle data at the same serialized owner/job
// boundary as nodes and retain both immutably. Matching identity/position is
// checked, but cannot prove that unchanged positions or colors are from the
// same epoch. The owner must validate the host epoch before each submission.
// All inputs, scratch, output and written are caller-owned and nonoverlapping.
// scratch needs one index per particle. No allocations or retained pointers.
// On failure written=0 and output is unchanged; scratch is unspecified.
LIBRA_RUNTIME_CORE_API Result alignCpuRibbonStyles(NodeRef domain,
    const Node* nodes, std::size_t nodeCount,
    const CpuParticleSnapshot* particles, std::size_t particleCount,
    double widthScale, std::size_t* scratch, std::size_t scratchCapacity,
    RibbonStyle* output, std::size_t outputCapacity, std::size_t& written) noexcept;

}

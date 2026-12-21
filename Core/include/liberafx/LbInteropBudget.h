#ifndef LIBERAFX_INTEROP_BUDGET_H
#define LIBERAFX_INTEROP_BUDGET_H

/* #233 budget and significance (docs/design/quality-lod.md §8.3). The shared effect world ranks the instances it
   advances (priority, nearest view distance, age, a stable id) and turns the least significant ones Hidden or Stopped
   while a budget from the platform profile is exceeded. Owner thread, between advances. */

#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropProfile.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    LIBERA_BUDGET_RUN = 0,
    LIBERA_BUDGET_HIDDEN = 1,  /* simulates; build and draw nothing in any view */
    LIBERA_BUDGET_STOPPED = 2  /* stopped like a Stop row; GPU systems answer stopped (gpu_system_stopped) */
};
/* reason: 0 none, 1 world effects, 2 world CPU particles, 3 world GPU particles, 4 group effects,
   5 group CPU particles, 6 group GPU particles. */
typedef struct LiberaBudgetReport {
    uint32_t state, reason;
    int32_t priority;       /* effective: the game's override, else the package's */
    uint32_t reserved;
    double distance;        /* nearest view, host units */
    double since;           /* effect time when it was reduced */
    uint64_t serial;        /* the world's stable id; 0 = never ranked */
    uint64_t costs[3];      /* effects, CPU particles, GPU slots: Run = counted; reduced = judged by to return */
} LiberaBudgetReport;

typedef struct LiberaBudgetUsage {
    uint64_t used[3], limits[3]; /* world totals of Run instances; limits in force (UINT64_MAX = unlimited) */
    uint32_t hidden, stopped;
} LiberaBudgetUsage;
/* One budget group of the last decision (libera_effect_world_budget_group_usage): its name (UTF-8, NUL-terminated),
   Run totals, limits of the tier in force and its reduced instances. */
typedef struct LiberaBudgetGroupUsage {
    char name[72];
    uint64_t used[3], limits[3];
    uint32_t hidden, stopped;
} LiberaBudgetGroupUsage;

/* positions: count x 3 doubles in host coordinates (the hosts' origin space); at most 64; count 0 clears. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_views(
    LiberaEffectWorldHandle world, const double* positions, uint32_t count);
/* The budget of every quality tier from a profile (budgetEffects, maxCpuParticles, maxGpuParticles, [budget.<Group>]);
   profile 0 removes the budget. Every limit is unlimited unless the profile sets a number (the default: no budget, no
   ranking work, nothing hidden or stopped). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_profile_budget(
    LiberaEffectWorldHandle world, LiberaRuntimeProfileHandle profile);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_usage(
    LiberaEffectWorldHandle world, LiberaBudgetUsage* out);
/* outGroups: the budget groups of the tier in force at the last decision; outTier: that tier (0 Low .. 4 Cinematic). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_groups(
    LiberaEffectWorldHandle world, uint32_t* outGroups, uint32_t* outTier);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_group_usage(
    LiberaEffectWorldHandle world, uint32_t index, LiberaBudgetGroupUsage* out);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_budget(
    LiberaSpawnableHostHandle host, LiberaBudgetReport* out);
/* overridePriority 0: back to the package's priority. priority -1000000 .. 1000000. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_budget_priority(
    LiberaSpawnableHostHandle host, int32_t priority, uint32_t overridePriority);

#ifdef __cplusplus
}
#endif

#endif

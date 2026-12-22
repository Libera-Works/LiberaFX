#pragma once
// #251 (docs/design/thread-provider.md): the threads LIBERA FX may use in Godot, form A: one parallel-for as a
// WorkerThreadPool group task. Lanes: Project Settings > Libera Fx > Threads > Lanes (0 automatic = processor count,
// at most 16; 1 = one thread), read when an effect world or host is created. #259: background jobs (the prepared-host
// pools' growth and freeing) run as WorkerThreadPool tasks.
#include "liberafx/engine/Host/LbThreads.h"

namespace liberafx::godot_adapter {
inline constexpr auto kLbThreadLanesSetting = "libera_fx/threads/lanes";
void registerThreadSettings();
Threads godotThreads();
} // namespace liberafx::godot_adapter

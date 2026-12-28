#pragma once

#include <atomic>

namespace WarsBots
{
// Only the guarded dedicated-server command owns this scale. ITimer also
// serves single-player bullet time. PhysicsVars is shared with engine DLLs.
inline std::atomic<float> qaTimeScale{1.f};
}

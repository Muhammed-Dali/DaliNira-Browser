#pragma once

#include <atomic>

namespace dalinira {

// True while DaliNira saves power. Written by PowerSaver alone; read by what
// draws repeatedly, at its next picture.
inline std::atomic_bool powerSavingNow{false};

}  // namespace dalinira

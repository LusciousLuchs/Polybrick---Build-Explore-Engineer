// The lit shader PolyBrick uses in Phase 1. Foundry precompiles its shaders and finds them by the exact source text,
// so these must be Foundry's strings, byte for byte: they come straight from the engine's copy.
#pragma once

#include "gunsmith_shader_strings.hpp"

namespace pb {
inline const char* const kLitVS = GS_LIT_VS;
inline const char* const kLitFS = GS_LIT_FS;
}  // namespace pb

#pragma once

#include <cstdint>

// Mirrors backend/src/api.rs. Both sides are checked against
// anki-desktop/out/pylib/anki/_backend_generated.py by tests/tst_api_index.cpp;
// these numbers are wire protocol, not enum values from the .proto files.

namespace ankiapi {

inline constexpr uint32_t kServiceCollection = 3;
inline constexpr uint32_t kCollectionOpen = 0;
inline constexpr uint32_t kCollectionClose = 1;

inline constexpr uint32_t kServiceDecks = 7;
inline constexpr uint32_t kDecksAdd = 1;
inline constexpr uint32_t kDecksGetNames = 13;
inline constexpr uint32_t kDecksRemove = 16;

} // namespace ankiapi

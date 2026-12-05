// The public half of the key this port's releases are signed with (host/release_check.h). Written by
// tools/build/release_key.py --create, which keeps the private half outside the repository. All zero: no key yet, and
// the programs check for no updates.
#pragma once
#include <array>
#include <cstdint>

inline constexpr std::array<std::uint8_t,32> release_public_key{};

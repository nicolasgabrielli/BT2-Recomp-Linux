// The port's releases on GitHub and their signatures, for the updater (host/updater.h; docs/plans/launcher/
// LINUX_RELEASE_PLAN.md, Phase 3). Pure functions, unit-tested: reading GitHub's answer for the newest release,
// whether a build offers it, and the Ed25519 check (RFC 8032) of a release archive's signature by the release key
// (host/release_key.h), made by tools/build/release_key.py with the private key only the publisher holds.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace release_check {
struct Release {std::string tag,archive_url,signature_url;};
// The newest release in GitHub's answer to /repos/<owner>/<name>/releases/latest: its tag, and the download addresses of
// the asset whose name ends in `suffix` and of that asset's ".sig". Nothing when either is missing.
std::optional<Release> parseLatest(std::string_view json,std::string_view suffix);
// Whether a program built as `version` (git describe) is a release: a tag itself, not a development build's
// "<tag>-<n>-g<commit>", a commit alone, or a "-dirty" one.
bool releaseBuild(std::string_view version);
// Whether a program built as `current` offers `latest`: a release build, and a different tag.
bool offers(std::string_view current,std::string_view latest);
// Whether `signature` is `message`'s Ed25519 signature by `public_key`.
bool signatureValid(std::span<const std::uint8_t> message,const std::array<std::uint8_t,64>& signature,const std::array<std::uint8_t,32>& public_key);
// Whether a key is set (an all-zero key means none: the program checks for no updates).
bool keySet(const std::array<std::uint8_t,32>& public_key);
}

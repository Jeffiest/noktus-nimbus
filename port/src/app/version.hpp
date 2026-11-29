#pragma once

#include <string_view>

namespace dc::app {

/**
 * This build's release version ("1.0.0", "1.0.1-nightly.20261129"), as the release pipeline sets it (Noktus's NOKTUS_RELEASE_VERSION); empty
 * in a developer's build.
 */
std::string_view ReleaseVersion();

} // namespace dc::app

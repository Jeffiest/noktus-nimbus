#include "app/version.hpp"

namespace dc::app {

std::string_view ReleaseVersion() {
    return DC_RELEASE_VERSION;
}

} // namespace dc::app

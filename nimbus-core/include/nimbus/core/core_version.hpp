#pragma once

#include <string_view>

namespace nimbus::core {
[[nodiscard]] constexpr std::string_view version() noexcept { return "0.1.0-socle"; }
}  // namespace nimbus::core

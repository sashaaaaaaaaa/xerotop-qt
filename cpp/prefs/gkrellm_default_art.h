// Embedded GKrellM 2.5.1 default theme art/resources (GPL-3.0-or-later; see
// cpp/prefs/gkrellm_default/README.md and the GKrellM COPYING). Used as
// fallbacks when an imported theme omits an image, and as the source for the
// built-in "gkrellmdefault" theme pack.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <QByteArray>

namespace xerotop {

/// Bytes of a GKrellM default image/resource at `relative` (e.g.
/// "krell_panel.png" or "mem/krell.png"), or nullopt if absent.
std::optional<QByteArray> gkrellmDefaultResource(std::string_view relative);

/// Relative paths of all embedded GKrellM default resources.
std::vector<std::string> gkrellmDefaultResourcePaths();

/// Convenience: default chart-panel krell (krell_panel.png).
std::vector<std::uint8_t> gkrellmDefaultKrellPanelPng();

} // namespace xerotop

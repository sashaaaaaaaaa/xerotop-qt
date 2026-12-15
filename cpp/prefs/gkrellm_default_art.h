#pragma once

#include <cstddef>
#include <span>

namespace xerotop {

// Built-in gkrellm default chart-panel krell (from gkrellm's
// pixmaps/krell_panel.xpm, GPL-2.0+). Used when an imported gkrellm theme
// provides no chart-panel krell (krell_panel / cpu/krell).
std::span<const unsigned char> gkrellmDefaultKrellPanelPng();

} // namespace xerotop

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace xerotop {

struct TextFormatValues {
    std::optional<double> percent;        // $T for percent panels
    std::optional<double> userPercent;    // $u (cpu)
    std::optional<double> sysPercent;     // $s (cpu)
    std::optional<double> nicePercent;    // $n (cpu)
    std::optional<double> rxBytesPerSec;  // $r (net)
    std::optional<double> txBytesPerSec;  // $t (net)
    std::optional<double> readBytesPerSec;  // $r (disk)
    std::optional<double> writeBytesPerSec; // $w (disk)
    std::optional<double> usedGb;         // $u (gpu/memory)
    std::optional<double> totalGb;        // $M (gpu/memory)
    std::optional<std::uint64_t> uptimeSeconds; // $T (uptime)
    std::optional<double> load1;
    std::optional<double> load5;
    std::optional<double> load15;
    std::string label; // $L
    std::string host;  // $H (resolved when empty)
};

struct TextFormatResult {
    std::string text;
    std::vector<std::string> unknownTokens;
};

/// Expand a GKrellM-style `$x` format. Unknown tokens are preserved literally
/// and reported once in `unknownTokens`. `$$` emits a literal `$`.
TextFormatResult formatPanelText(std::string_view format, const TextFormatValues &values,
                                 std::string_view panelKind);

/// Render only when a format is set and non-empty; otherwise nullopt so the
/// caller keeps its existing fixed reading.
std::optional<std::string> maybeFormatPanelText(const std::optional<std::string> &format,
                                                const TextFormatValues &values,
                                                std::string_view panelKind);

/// Collect unknown `$x` tokens without rendering values.
std::vector<std::string> unknownTextFormatTokens(std::string_view format,
                                                 std::string_view panelKind);

} // namespace xerotop

#include "text_format.h"

#include <cmath>
#include <cstdio>
#include <optional>
#include <unordered_set>

#include <unistd.h>

namespace xerotop {
namespace {

std::string hostName() {
    char buf[256] = {};
    if (::gethostname(buf, sizeof(buf) - 1) != 0)
        return {};
    buf[sizeof(buf) - 1] = '\0';
    return std::string(buf);
}

std::string formatPercent(double value) {
    return std::to_string(static_cast<long long>(std::llround(value))) + "%";
}

std::string formatBytesRate(double bytesPerSec) {
    const double v = std::abs(bytesPerSec);
    char buf[64];
    if (v >= 1024.0 * 1024.0 * 1024.0)
        std::snprintf(buf, sizeof(buf), "%.1fG", bytesPerSec / (1024.0 * 1024.0 * 1024.0));
    else if (v >= 1024.0 * 1024.0)
        std::snprintf(buf, sizeof(buf), "%.1fM", bytesPerSec / (1024.0 * 1024.0));
    else if (v >= 1024.0)
        std::snprintf(buf, sizeof(buf), "%.1fK", bytesPerSec / 1024.0);
    else
        std::snprintf(buf, sizeof(buf), "%.0fB", bytesPerSec);
    return std::string(buf);
}

std::string formatGb(double gb) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1fG", gb);
    return std::string(buf);
}

std::string formatDuration(std::uint64_t totalSeconds) {
    const std::uint64_t days = totalSeconds / 86400;
    const std::uint64_t hours = (totalSeconds % 86400) / 3600;
    const std::uint64_t minutes = (totalSeconds % 3600) / 60;
    char buf[64];
    if (days > 0)
        std::snprintf(buf, sizeof(buf), "%llud %lluh", static_cast<unsigned long long>(days),
                      static_cast<unsigned long long>(hours));
    else if (hours > 0)
        std::snprintf(buf, sizeof(buf), "%lluh %llum", static_cast<unsigned long long>(hours),
                      static_cast<unsigned long long>(minutes));
    else
        std::snprintf(buf, sizeof(buf), "%llum", static_cast<unsigned long long>(minutes));
    return std::string(buf);
}

bool isKnownToken(char token, std::string_view panelKind) {
    switch (token) {
    case 'L':
    case 'H':
        return true;
    case 'T':
        return panelKind == "cpu" || panelKind == "memory" || panelKind == "gpu" ||
               panelKind == "net" || panelKind == "disk" || panelKind == "uptime" ||
               panelKind == "battery" || panelKind == "volume" || panelKind == "brightness" ||
               panelKind == "sensors";
    case 'u':
        return panelKind == "cpu" || panelKind == "gpu" || panelKind == "memory";
    case 's':
        return panelKind == "cpu";
    case 'n':
        return panelKind == "cpu";
    case 'r':
        return panelKind == "net" || panelKind == "disk";
    case 't':
        return panelKind == "net";
    case 'w':
        return panelKind == "disk";
    case 'm': // used GB
    case 'M': // total GB
        return panelKind == "gpu" || panelKind == "memory";
    case '1':
    case '5':
        return panelKind == "uptime"; // load averages $1/$5/$15 handled specially
    default:
        return false;
    }
}

std::optional<std::string> valueForToken(char token, const TextFormatValues &values,
                                         std::string_view panelKind) {
    switch (token) {
    case 'L':
        return values.label;
    case 'H':
        return values.host.empty() ? hostName() : values.host;
    case 'T':
        if (panelKind == "net") {
            if (values.rxBytesPerSec || values.txBytesPerSec)
                return formatBytesRate(values.rxBytesPerSec.value_or(0.0) +
                                       values.txBytesPerSec.value_or(0.0));
        } else if (panelKind == "disk") {
            if (values.readBytesPerSec || values.writeBytesPerSec)
                return formatBytesRate(values.readBytesPerSec.value_or(0.0) +
                                       values.writeBytesPerSec.value_or(0.0));
        } else if (panelKind == "uptime") {
            if (values.uptimeSeconds)
                return formatDuration(*values.uptimeSeconds);
        } else if (values.percent) {
            return formatPercent(*values.percent);
        }
        return std::nullopt;
    case 'u':
        if (panelKind == "cpu" && values.userPercent)
            return formatPercent(*values.userPercent);
        if ((panelKind == "gpu" || panelKind == "memory") && values.usedGb)
            return formatGb(*values.usedGb);
        return std::nullopt;
    case 's':
        if (panelKind == "cpu" && values.sysPercent)
            return formatPercent(*values.sysPercent);
        return std::nullopt;
    case 'n':
        if (panelKind == "cpu" && values.nicePercent)
            return formatPercent(*values.nicePercent);
        return std::nullopt;
    case 'r':
        if (panelKind == "net" && values.rxBytesPerSec)
            return formatBytesRate(*values.rxBytesPerSec);
        if (panelKind == "disk" && values.readBytesPerSec)
            return formatBytesRate(*values.readBytesPerSec);
        return std::nullopt;
    case 't':
        if (panelKind == "net" && values.txBytesPerSec)
            return formatBytesRate(*values.txBytesPerSec);
        return std::nullopt;
    case 'w':
        if (panelKind == "disk" && values.writeBytesPerSec)
            return formatBytesRate(*values.writeBytesPerSec);
        return std::nullopt;
    case 'm':
        if (values.usedGb)
            return formatGb(*values.usedGb);
        return std::nullopt;
    case 'M':
        if (values.totalGb)
            return formatGb(*values.totalGb);
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

} // namespace

TextFormatResult formatPanelText(std::string_view format, const TextFormatValues &values,
                                 std::string_view panelKind) {
    TextFormatResult result;
    std::unordered_set<char> seenUnknown;
    for (std::size_t i = 0; i < format.size(); ++i) {
        const char c = format[i];
        if (c != '$') {
            result.text.push_back(c);
            continue;
        }
        if (i + 1 >= format.size()) {
            result.text.push_back('$');
            continue;
        }
        const char next = format[i + 1];
        if (next == '$') {
            result.text.push_back('$');
            ++i;
            continue;
        }
        // Uptime load tokens: $15, $5, $1.
        if (panelKind == "uptime") {
            if (next == '1' && i + 2 < format.size() && format[i + 2] == '5') {
                if (values.load15) { char buf[32]; std::snprintf(buf, sizeof(buf), "%.2f", *values.load15); result.text += buf; }
                else result.text += "$15";
                i += 2; continue;
            }
            if (next == '5') {
                if (values.load5) { char buf[32]; std::snprintf(buf, sizeof(buf), "%.2f", *values.load5); result.text += buf; }
                else result.text += "$5";
                i++; continue;
            }
            if (next == '1') {
                if (values.load1) { char buf[32]; std::snprintf(buf, sizeof(buf), "%.2f", *values.load1); result.text += buf; }
                else result.text += "$1";
                i++; continue;
            }
        }
        const char token = next;
        ++i;
        if (!isKnownToken(token, panelKind)) {
            result.text.push_back('$');
            result.text.push_back(token);
            if (seenUnknown.insert(token).second)
                result.unknownTokens.push_back(std::string("$") + token);
            continue;
        }
        if (auto rendered = valueForToken(token, values, panelKind)) {
            result.text += *rendered;
        } else {
            // Known token but value unavailable: keep placeholder visible.
            result.text.push_back('$');
            result.text.push_back(token);
        }
    }
    return result;
}

std::optional<std::string> maybeFormatPanelText(const std::optional<std::string> &format,
                                                const TextFormatValues &values,
                                                std::string_view panelKind) {
    if (!format || format->empty())
        return std::nullopt;
    return formatPanelText(*format, values, panelKind).text;
}

std::vector<std::string> unknownTextFormatTokens(std::string_view format,
                                                 std::string_view panelKind) {
    return formatPanelText(format, {}, panelKind).unknownTokens;
}

} // namespace xerotop

// Small typed accessors over a toml++ table. The config parser is hand-written
// (toml++ has no derive), so these helpers keep the strict/lenient distinction
// and the "key in diagnostics" formatting in one place.

#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <toml.hpp>

#include "config.h"

namespace xerotop::toml_util {

inline std::optional<double> asNumber(const toml::node &node) {
    if (node.is_floating_point())
        return node.value<double>();
    if (node.is_integer())
        return static_cast<double>(*node.value<std::int64_t>());
    return std::nullopt;
}

inline std::optional<std::int64_t> asInteger(const toml::node &node) {
    if (node.is_integer())
        return node.value<std::int64_t>();
    return std::nullopt;
}

inline std::optional<bool> asBool(const toml::node &node) {
    if (node.is_boolean())
        return node.value<bool>();
    return std::nullopt;
}

inline std::optional<std::string> asString(const toml::node &node) {
    if (node.is_string())
        return node.value<std::string>();
    return std::nullopt;
}

/// A table plus its diagnostic sink. Every `get`-style call falls back to the
/// supplied default; a present-but-wrong-typed value is either recorded (strict)
/// or ignored (lenient).
class Reader {
public:
    Reader(const toml::table &table, Diagnostics *diagnostics, std::string prefix,
           bool strict = false)
        : m_table(table), m_diagnostics(diagnostics), m_strict(strict),
          m_prefix(std::move(prefix)) {}

    Reader(const Reader &parent, std::string prefix)
        : Reader(parent.m_table, parent.m_diagnostics, std::move(prefix), parent.m_strict) {}

    Reader(const Reader &) = default;

    bool has(std::string_view key) const { return m_table.get(key) != nullptr; }

    const toml::node *node(std::string_view key) const { return m_table.get(key); }

    std::string string(std::string_view key, std::string fallback = {}) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (auto text = asString(*value))
            return *text;
        report(key, "expected a string");
        return fallback;
    }

    std::optional<std::string> optionalString(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        if (auto text = asString(*value))
            return *text;
        report(key, "expected a string");
        return std::nullopt;
    }

    std::int64_t integer(std::string_view key, std::int64_t fallback = 0) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (auto number = asInteger(*value))
            return *number;
        report(key, "expected an integer");
        return fallback;
    }

    int intValue(std::string_view key, int fallback = 0) const {
        return static_cast<int>(integer(key, fallback));
    }

    std::optional<std::int64_t> optionalInteger(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        if (auto number = asInteger(*value))
            return *number;
        report(key, "expected an integer");
        return std::nullopt;
    }

    std::optional<int> optionalInt(std::string_view key) const {
        if (auto value = optionalInteger(key))
            return static_cast<int>(*value);
        return std::nullopt;
    }

    std::optional<std::size_t> optionalSize(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        if (auto number = asInteger(*value); number && *number >= 0)
            return static_cast<std::size_t>(*number);
        report(key, "expected a non-negative integer");
        return std::nullopt;
    }

    double number(std::string_view key, double fallback = 0.0) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (auto numeric = asNumber(*value))
            return *numeric;
        report(key, "expected a number");
        return fallback;
    }

    std::optional<double> optionalNumber(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        if (auto numeric = asNumber(*value))
            return *numeric;
        report(key, "expected a number");
        return std::nullopt;
    }

    bool boolean(std::string_view key, bool fallback = false) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (auto flag = asBool(*value))
            return *flag;
        report(key, "expected a boolean");
        return fallback;
    }

    std::optional<bool> optionalBool(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        if (auto flag = asBool(*value))
            return *flag;
        report(key, "expected a boolean");
        return std::nullopt;
    }

    /// Monitor accepts a string or an integer (the Rust deserializer does).
    std::string monitor(std::string_view key, std::string fallback = {}) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (auto text = asString(*value))
            return *text;
        if (auto number = asInteger(*value))
            return std::to_string(*number);
        report(key, "expected a string or integer");
        return fallback;
    }

    /// `length = "full"` / `"max"` / anything else -> full, a positive integer
    /// -> fixed pixels. Mirrors the Rust `LenRepr` deserializer.
    BarLength barLength(std::string_view key, BarLength fallback = {}) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        if (value->is_string())
            return BarLength::fullLength();
        if (auto number = asInteger(*value))
            return *number > 0 ? BarLength::pixels(static_cast<int>(*number))
                               : BarLength::fullLength();
        report(key, "expected a string or integer");
        return fallback;
    }

    template <typename E, typename FromToml>
    E enumeration(std::string_view key, E fallback, FromToml fromToml,
                  std::string_view expected = {}) const {
        const toml::node *value = node(key);
        if (!value)
            return fallback;
        auto text = asString(*value);
        if (!text) {
            report(key, expected.empty() ? "expected a string" : std::string(expected));
            return fallback;
        }
        if (auto parsed = fromToml(*text))
            return *parsed;
        report(key, "unknown value \"" + *text + "\"");
        return fallback;
    }

    /// Same as `enumeration()`, but absence stays absence so optional enum keys
    /// do not materialize a default.
    template <typename E, typename FromToml>
    std::optional<E> optionalEnumeration(std::string_view key, FromToml fromToml,
                                         std::string_view expected = {}) const {
        const toml::node *value = node(key);
        if (!value)
            return std::nullopt;
        auto text = asString(*value);
        if (!text) {
            report(key, expected.empty() ? "expected a string" : std::string(expected));
            return std::nullopt;
        }
        if (auto parsed = fromToml(*text))
            return *parsed;
        report(key, "unknown value \"" + *text + "\"");
        return std::nullopt;
    }

    /// The `[section]` table for `key`, or nullptr when absent. A present but
    /// non-table value is reported and treated as absent.
    const toml::table *section(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return nullptr;
        if (const auto *table = value->as_table())
            return table;
        report(key, "expected a table");
        return nullptr;
    }

    /// The `[[key]]` array, or nullptr when absent. A non-array value is
    /// reported and treated as absent.
    const toml::array *array(std::string_view key) const {
        const toml::node *value = node(key);
        if (!value)
            return nullptr;
        if (const auto *items = value->as_array())
            return items;
        report(key, "expected an array");
        return nullptr;
    }

    void report(std::string_view key, std::string message) const {
        if (!m_strict || !m_diagnostics)
            return;
        std::string path;
        if (!m_prefix.empty()) {
            path.append(m_prefix);
            path.push_back('.');
        }
        path.append(key);
        path.append(": ");
        path.append(message);
        m_diagnostics->add(std::move(path));
    }

    const std::string &prefix() const { return m_prefix; }
    Diagnostics *diagnostics() const { return m_diagnostics; }
    bool strict() const { return m_strict; }

    Reader child(std::string_view key) const {
        std::string next = m_prefix;
        if (!next.empty())
            next.push_back('.');
        next.append(key);
        return Reader(m_table, m_diagnostics, std::move(next), m_strict);
    }

private:
    const toml::table &m_table;
    Diagnostics *m_diagnostics;
    bool m_strict;
    std::string m_prefix;
};

} // namespace xerotop::toml_util

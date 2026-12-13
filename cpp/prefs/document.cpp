#include "document.h"

#include <sstream>
#include <utility>

namespace xerotop {

bool Document::parse(const QString &text, QString *error) {
    try {
        m_table = toml::parse(text.toStdString(), "config.toml");
    } catch (const toml::parse_error &e) {
        if (error)
            *error = QString::fromStdString(std::string(e.description()));
        return false;
    }
    return true;
}

QString Document::text() const {
    std::ostringstream out;
    out << m_table;
    return QString::fromStdString(out.str());
}

QStringList Document::split(std::string_view path) {
    return QString::fromLatin1(path.data(), static_cast<qsizetype>(path.size())).split(QLatin1Char('.'));
}

const toml::node *Document::lookup(std::string_view path) const {
    const toml::node *node = &m_table;
    for (const QString &part : split(path)) {
        if (part.isEmpty())
            return nullptr;
        const std::string key = part.toStdString();
        if (node->is_table()) {
            node = node->as_table()->get(key);
        } else if (node->is_array()) {
            bool ok = false;
            const int index = part.toInt(&ok);
            if (!ok || index < 0)
                return nullptr;
            node = node->as_array()->get(static_cast<std::size_t>(index));
        } else {
            return nullptr;
        }
        if (!node)
            return nullptr;
    }
    return node;
}

const toml::node *Document::find(std::string_view path) const {
    if (const toml::node *node = lookup(path))
        return node;
    return m_fallback ? m_fallback->lookup(path) : nullptr;
}

QString Document::getString(std::string_view path, const QString &fallback) const {
    if (const toml::node *node = find(path)) {
        if (const auto value = node->value<std::string>())
            return QString::fromStdString(*value);
    }
    return fallback;
}

qint64 Document::getInt(std::string_view path, qint64 fallback) const {
    if (const toml::node *node = find(path)) {
        if (const auto value = node->value<int64_t>())
            return static_cast<qint64>(*value);
    }
    return fallback;
}

double Document::getDouble(std::string_view path, double fallback) const {
    if (const toml::node *node = find(path)) {
        if (const auto value = node->value<double>())
            return *value;
        if (const auto value = node->value<int64_t>())
            return static_cast<double>(*value);
    }
    return fallback;
}

bool Document::getBool(std::string_view path, bool fallback) const {
    if (const toml::node *node = find(path)) {
        if (const auto value = node->value<bool>())
            return *value;
    }
    return fallback;
}

const toml::array *Document::getArray(std::string_view path) const {
    if (const toml::node *node = find(path)) {
        if (const auto *array = node->as_array())
            return array;
    }
    return nullptr;
}

toml::array *Document::ensureArray(std::string_view path) {
    const QStringList parts = split(path);
    if (parts.isEmpty())
        return nullptr;
    toml::table &table = parent(parts);
    const std::string key = parts.last().toStdString();
    if (toml::node *node = table.get(key); node && node->is_array())
        return node->as_array();
    if (m_fallback) {
        if (const toml::node *fallback = m_fallback->lookup(path);
            fallback && fallback->is_array()) {
            table.insert_or_assign(key, *fallback->as_array());
            return table.get(key)->as_array();
        }
    }
    table.insert_or_assign(key, toml::array{});
    return table.get(key)->as_array();
}

void Document::erase(std::string_view path) {
    const QStringList parts = split(path);
    if (parts.isEmpty())
        return;

    toml::node *node = &m_table;
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (node->is_table()) {
            node = node->as_table()->get(part.toStdString());
        } else if (node->is_array()) {
            bool ok = false;
            const int index = part.toInt(&ok);
            if (!ok || index < 0)
                return;
            node = node->as_array()->get(static_cast<std::size_t>(index));
        } else {
            return;
        }
        if (!node)
            return;
    }
    if (node->is_table())
        node->as_table()->erase(parts.last().toStdString());
}

toml::array *Document::panelArray() {
    return ensureArray("panel");
}

void Document::setString(std::string_view path, const QString &value) {
    const auto parts = split(path);
    setNode(parts, toml::node_view<const toml::node>(toml::value<std::string>(value.toStdString())));
}

void Document::setInt(std::string_view path, qint64 value) {
    const auto parts = split(path);
    setNode(parts, toml::node_view<const toml::node>(toml::value<int64_t>(static_cast<int64_t>(value))));
}

void Document::setDouble(std::string_view path, double value) {
    const auto parts = split(path);
    setNode(parts, toml::node_view<const toml::node>(toml::value<double>(value)));
}

void Document::setBool(std::string_view path, bool value) {
    const auto parts = split(path);
    setNode(parts, toml::node_view<const toml::node>(toml::value<bool>(value)));
}

/// Walk to the table that holds the last path segment, creating intermediate
/// containers as needed. Numeric segments index into arrays (so `panel.3.interval`
/// and `temp.sensor.0.label` work). A missing container is seeded from the
/// defaults document at that path when possible, so a sparse config gains the
/// effective entry (with its `type`) rather than an empty table.
toml::table &Document::parent(const QStringList &parts) {
    toml::node *node = &m_table;
    QString prefix;

    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (!prefix.isEmpty())
            prefix += QLatin1Char('.');
        prefix += part;
        const std::string key = part.toStdString();

        if (node->is_table()) {
            toml::table *table = node->as_table();
            toml::node *child = table->get(key);
            if (!child) {
                if (m_fallback) {
                    if (const toml::node *seed = m_fallback->lookup(prefix.toStdString()))
                        table->insert_or_assign(key, toml::node_view<const toml::node>(*seed));
                }
                child = table->get(key);
                if (!child) {
                    table->insert_or_assign(key, toml::table{});
                    child = table->get(key);
                }
            }
            node = child;
            continue;
        }

        if (!node->is_array())
            break;
        bool ok = false;
        const int index = part.toInt(&ok);
        if (!ok || index < 0)
            break;
        toml::array *array = node->as_array();
        const auto slot = static_cast<std::size_t>(index);
        toml::node *child = slot < array->size() ? array->get(slot) : nullptr;
        if (!child || (!child->is_table() && !child->is_array())) {
            bool seeded = false;
            if (m_fallback) {
                if (const toml::node *seed = m_fallback->lookup(prefix.toStdString())) {
                    if (const toml::table *table = seed->as_table()) {
                        if (slot < array->size())
                            array->replace(array->begin() + static_cast<std::ptrdiff_t>(slot), *table);
                        else
                            array->push_back(*table);
                        seeded = true;
                    } else if (const toml::array *nested = seed->as_array()) {
                        if (slot < array->size())
                            array->replace(array->begin() + static_cast<std::ptrdiff_t>(slot),
                                           *nested);
                        else
                            array->push_back(*nested);
                        seeded = true;
                    }
                }
            }
            if (!seeded) {
                if (slot < array->size())
                    array->replace(array->begin() + static_cast<std::ptrdiff_t>(slot),
                                   toml::table{});
                else
                    array->push_back(toml::table{});
            }
            child = array->get(slot);
        }
        node = child;
    }

    return node->is_table() ? *node->as_table() : m_table;
}

void Document::setNode(const QStringList &parts, toml::node_view<const toml::node> node) {
    if (parts.isEmpty())
        return;
    parent(parts).insert_or_assign(parts.last().toStdString(), node);
}

static void mergeTables(toml::table &destination, const toml::table &patch) {
    for (auto &&[key, value] : patch) {
        if (value.is_table()) {
            if (toml::node *existing = destination.get(key); existing && existing->is_table()) {
                mergeTables(*existing->as_table(), *value.as_table());
                continue;
            }
        }
        destination.insert_or_assign(key, toml::node_view<const toml::node>(value));
    }
}

void Document::merge(const toml::table &patch) {
    mergeTables(m_table, patch);
}

void Document::rebase(std::string_view path, const QString &key, const toml::node *value,
                      const QSet<QString> &dirty, bool materialize) {
    if (!value || dirty.contains(key))
        return;
    // Only refresh a key the user's file already mentions. The bar serialises
    // its full config, so inserting absent `header_button`/`temp.sensor` keys
    // would grow a sparse config on every Save. An absent key already inherits
    // the same default on the next bar start. `materialize` is used by the
    // floating-bar position, which the bar itself moves and must be shown in
    // the prefs document even when the file was sparse.
    const toml::node *current = lookup(path);
    if (!current) {
        if (!materialize)
            return;
        // Insert just this leaf, not the whole fallback section.
        const QStringList parts = split(path);
        if (parts.size() != 2)
            return;
        toml::table section;
        section.insert(parts.last().toStdString(),
                       toml::node_view<const toml::node>(*value));
        toml::table patch;
        patch.insert(parts.first().toStdString(), std::move(section));
        merge(patch);
        return;
    }
    if (toml::node_view<const toml::node>(*current) == toml::node_view<const toml::node>(*value))
        return;
    setNode(split(path), toml::node_view<const toml::node>(*value));
}

void Document::mergeBarOwned(const toml::table &barConfig, const QSet<QString> &dirty) {
    rebase("theme", QStringLiteral("theme"), barConfig.get("theme"), dirty);
    if (const toml::node *temp = barConfig.get("temp"); temp && temp->is_table()) {
        rebase("temp.sensor", QStringLiteral("temp.sensor"), temp->as_table()->get("sensor"),
               dirty);
    }
    rebase("header_button", QStringLiteral("header_button"), barConfig.get("header_button"),
           dirty);

    // The bar owns its floating placement because it moves itself while the
    // user drags it. When the bar is docked, leave an absent key sparse.
    if (const toml::node *barNode = barConfig.get("bar");
        barNode && barNode->is_table()) {
        const toml::table &bar = *barNode->as_table();
        const toml::node *floatingNode = bar.get("floating");
        const bool floating =
            floatingNode && floatingNode->value<bool>().value_or(false);
        rebase("bar.floating", QStringLiteral("bar.floating"), floatingNode, dirty, floating);
        rebase("bar.x", QStringLiteral("bar.x"), bar.get("x"), dirty, floating);
        rebase("bar.y", QStringLiteral("bar.y"), bar.get("y"), dirty, floating);
    }
}

} // namespace xerotop

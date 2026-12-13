#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <string_view>
#include <toml.hpp>

namespace xerotop {

/// The editable config document plus a read-only fallback document (the Rust
/// defaults) for keys a sparse config.toml does not mention.
class Document {
public:
    Document() = default;

    void setFallback(const Document *fallback) { m_fallback = fallback; }

    bool parse(const QString &text, QString *error = nullptr);
    QString text() const;

    const toml::table &table() const { return m_table; }
    toml::table &table() { return m_table; }

    QString getString(std::string_view path, const QString &fallback = {}) const;
    qint64 getInt(std::string_view path, qint64 fallback = 0) const;
    double getDouble(std::string_view path, double fallback = 0.0) const;
    bool getBool(std::string_view path, bool fallback = false) const;

    /// Read-only array lookup (falls back to the defaults document).
    const toml::array *getArray(std::string_view path) const;

    /// Writable array at `path`, seeded from the defaults document when the
    /// file does not mention it yet. Editing layout/sensors materialises it.
    toml::array *ensureArray(std::string_view path);

    /// Drop a table key (used to restore an optional field to its default).
    void erase(std::string_view path);

    /// Writable `panel` array, seeded from the defaults document when the file
    /// does not mention panels yet. Editing layout materialises the list.
    toml::array *panelArray();

    void setString(std::string_view path, const QString &value);
    void setInt(std::string_view path, qint64 value);
    void setDouble(std::string_view path, double value);
    void setBool(std::string_view path, bool value);

    /// Deep merge a TOML patch (used for a theme selection's bundle).
    void merge(const toml::table &patch);

    /// Patch only the keys the bar owns (it may change them on its own when the
    /// desktop colour scheme flips). Dirty keys keep the user's value, keys the
    /// file never mentioned are not materialised, and identical values are left
    /// untouched.
    void mergeBarOwned(const toml::table &barConfig, const QSet<QString> &dirty);

private:
    static QStringList split(std::string_view path);
    const toml::node *lookup(std::string_view path) const;
    const toml::node *find(std::string_view path) const;
    toml::table &parent(const QStringList &parts);
    void setNode(const QStringList &parts, toml::node_view<const toml::node> node);
    void rebase(std::string_view path, const QString &key, const toml::node *value,
                const QSet<QString> &dirty, bool materialize = false);

    toml::table m_table;
    const Document *m_fallback = nullptr;
};

} // namespace xerotop

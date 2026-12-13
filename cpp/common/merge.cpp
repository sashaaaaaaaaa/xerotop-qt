#include "merge.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <toml.hpp>
#include <utility>
#include <vector>

namespace xerotop {
namespace {

bool deepEqual(const toml::node &a, const toml::node &b) {
    return toml::node_view<const toml::node>(a) == toml::node_view<const toml::node>(b);
}

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    return std::string(text.substr(begin, end - begin));
}

std::string serializeValue(const toml::node &value) {
    std::ostringstream out;
    out << toml::toml_formatter{value};
    std::string text = out.str();
    while (!text.empty() && text.back() == '\n')
        text.pop_back();
    return text;
}

std::string serializeInlineTable(const toml::table &table) {
    std::ostringstream out;
    out << "{ ";
    bool first = true;
    for (const auto &[key, value] : table) {
        if (!first)
            out << ", ";
        first = false;
        out << key.str() << " = " << serializeValue(value);
    }
    if (first)
        out << '}';
    else
        out << " }";
    return out.str();
}

bool isTableArray(const toml::node &node) {
    const toml::array *array = node.as_array();
    if (!array || array->empty())
        return false;
    for (const toml::node &element : *array) {
        if (!element.is_table())
            return false;
    }
    return true;
}

void writeTableBody(std::ostringstream &out, const toml::table &table,
                    const std::vector<std::string> &path);

void writeSection(std::ostringstream &out, const toml::table &table,
                  const std::vector<std::string> &path) {
    std::string dotted;
    for (const std::string &part : path) {
        if (!dotted.empty())
            dotted += '.';
        dotted += part;
    }
    out << '[' << dotted << "]\n";
    writeTableBody(out, table, path);
}

void writeTableBody(std::ostringstream &out, const toml::table &table,
                    const std::vector<std::string> &path) {
    // Scalars and inline arrays first, so array-of-tables blocks and nested
    // tables can follow at the end of the section.
    for (const auto &[key, value] : table) {
        if (value.is_table() || isTableArray(value))
            continue;
        out << key.str() << " = " << serializeValue(value) << '\n';
    }
    for (const auto &[key, value] : table) {
        if (!isTableArray(value))
            continue;
        for (const toml::node &element : *value.as_array()) {
            std::string dotted;
            for (const std::string &part : path) {
                if (!dotted.empty())
                    dotted += '.';
                dotted += part;
            }
            if (!dotted.empty())
                dotted += '.';
            dotted += key.str();
            out << "\n[[" << dotted << "]]\n";
            writeTableBody(out, *element.as_table(), {});
        }
    }
    for (const auto &[key, value] : table) {
        if (!value.is_table())
            continue;
        out << '\n';
        std::vector<std::string> child = path;
        child.push_back(std::string(key.str()));
        writeSection(out, *value.as_table(), child);
    }
}

struct Edit {
    std::size_t start = 0;
    std::size_t end = 0;
    std::string text;
};

class Merger {
public:
    Merger(std::string_view original, std::string_view edited)
        : m_original(original), m_edited(edited), m_editedTable(toml::parse(edited, "edited.toml")) {
        std::size_t start = 0;
        m_lineStarts.push_back(0);
        for (std::size_t i = 0; i < original.size(); ++i) {
            if (original[i] == '\n') {
                start = i + 1;
                m_lineStarts.push_back(start);
            }
        }
    }

    std::string run() {
        try {
            const toml::table original = toml::parse(m_original, "original.toml");
            mergeTable(original, m_editedTable, {});
        } catch (const toml::parse_error &) {
            return std::string(m_edited);
        }
        if (m_failed)
            return std::string(m_edited);
        applyInsertions();
        applyEdits();
        return std::move(m_result);
    }

private:
    std::size_t offset(const toml::source_position &position) const {
        if (position.line == 0 || position.column == 0)
            return std::string::npos;
        const std::size_t line = static_cast<std::size_t>(position.line) - 1;
        if (line >= m_lineStarts.size())
            return std::string::npos;
        const std::size_t result = m_lineStarts[line] + static_cast<std::size_t>(position.column) - 1;
        return result <= m_original.size() ? result : std::string::npos;
    }

    bool spanOf(const toml::node &node, std::size_t *start, std::size_t *end) const {
        const toml::source_region &source = node.source();
        const std::size_t begin = offset(source.begin);
        const std::size_t finish = offset(source.end);
        if (begin == std::string::npos || finish == std::string::npos || finish < begin)
            return false;
        *start = begin;
        *end = finish;
        return true;
    }

    bool nodeIsInline(const toml::node &node) const {
        std::size_t start = 0;
        std::size_t end = 0;
        if (!spanOf(node, &start, &end))
            return false;
        const std::string text = trim(m_original.substr(start, end - start));
        return !text.empty() && text.front() == '{';
    }

    bool arrayIsBlocks(const toml::node &node) const {
        std::size_t start = 0;
        std::size_t end = 0;
        if (!spanOf(node, &start, &end))
            return false;
        const std::string text = trim(m_original.substr(start, end - start));
        return text.size() >= 2 && text[0] == '[' && text[1] == '[';
    }

    void replaceNode(const toml::node &node, std::string text) {
        std::size_t start = 0;
        std::size_t end = 0;
        if (!spanOf(node, &start, &end)) {
            m_failed = true;
            return;
        }
        m_edits.push_back({start, end, std::move(text)});
    }

    static std::string join(const std::vector<std::string> &path) {
        std::string dotted;
        for (const std::string &part : path) {
            if (!dotted.empty())
                dotted += '.';
            dotted += part;
        }
        return dotted;
    }

    void addBlocks(const std::vector<std::string> &path, const toml::array &array) {
        std::ostringstream out;
        for (const toml::node &element : array) {
            out << "\n[[" << join(path) << "]]\n";
            writeTableBody(out, *element.as_table(), {});
        }
        m_appends.push_back(out.str());
    }

    void addSection(const std::vector<std::string> &path, const toml::table &table) {
        std::ostringstream out;
        out << '\n';
        writeSection(out, table, path);
        m_appends.push_back(out.str());
    }

    void addKey(const std::vector<std::string> &parentPath, const std::string &key,
                const toml::node &value) {
        m_keyInserts.push_back({parentPath, key + " = " + serializeValue(value) + "\n"});
    }

    /// Byte offset just past the last line of `path`'s section (the start of
    /// the next table header, or EOF).
    std::size_t sectionEnd(const std::vector<std::string> &path, bool *ok) const {
        if (path.empty()) {
            *ok = true;
            std::size_t first = m_original.size();
            for (std::size_t line = 0; line < m_lineStarts.size(); ++line) {
                const std::string text = lineText(line);
                if (!text.empty() && text.front() == '[') {
                    first = m_lineStarts[line];
                    break;
                }
            }
            return first;
        }

        const std::string want = join(path);
        bool inSection = false;
        for (std::size_t line = 0; line < m_lineStarts.size(); ++line) {
            const std::string text = lineText(line);
            if (text.empty())
                continue;
            if (text.front() == '[') {
                const bool arrayHeader = text.size() > 1 && text[1] == '[';
                const std::size_t open = arrayHeader ? 2 : 1;
                const std::size_t close = text.find(arrayHeader ? "]]" : "]");
                const std::string name =
                    close == std::string::npos ? std::string() : trim(
                        std::string_view(text).substr(open, close - open));
                if (inSection) {
                    *ok = true;
                    return m_lineStarts[line];
                }
                if (!arrayHeader && name == want) {
                    inSection = true;
                    continue;
                }
                if (arrayHeader && name == want) {
                    // A `[[path]]` block is not the scalar section we need.
                    continue;
                }
            }
        }
        if (!inSection) {
            *ok = false;
            return 0;
        }
        *ok = true;
        return m_original.size();
    }

    std::string lineText(std::size_t index) const {
        const std::size_t start = m_lineStarts[index];
        const std::size_t end = index + 1 < m_lineStarts.size() ? m_lineStarts[index + 1] : m_original.size();
        return trim(std::string_view(m_original).substr(start, end - start));
    }

    /// Byte span covering every `[[path]]` block (header through the last
    /// block's final line). toml++'s source region for an array of tables can
    /// stop before the last block's body, so replacing that span would leave
    /// the tail of the final table behind and duplicate its keys.
    bool blockArraySpan(const std::vector<std::string> &path, std::size_t *start,
                        std::size_t *end) const {
        const std::string want = join(path);
        bool inRange = false;
        for (std::size_t line = 0; line < m_lineStarts.size(); ++line) {
            const std::string text = lineText(line);
            if (text.empty() || text.front() != '[')
                continue;
            const bool arrayHeader = text.size() > 1 && text[1] == '[';
            const std::size_t open = arrayHeader ? 2 : 1;
            const std::size_t close = text.find(arrayHeader ? "]]" : "]");
            const std::string name =
                close == std::string::npos
                    ? std::string()
                    : trim(std::string_view(text).substr(open, close - open));
            if (!inRange) {
                if (arrayHeader && name == want) {
                    *start = m_lineStarts[line];
                    inRange = true;
                }
                continue;
            }
            // Any other header ends the block array.
            if (!(arrayHeader && name == want)) {
                *end = m_lineStarts[line];
                return true;
            }
        }
        if (!inRange)
            return false;
        *end = m_original.size();
        return true;
    }

    void mergeTable(const toml::table &oldTable, const toml::table &newTable,
                    const std::vector<std::string> &path) {
        for (const auto &[keyRef, newValue] : newTable) {
            const std::string key(keyRef.str());
            const toml::node *oldValue = oldTable.get(key);
            if (oldValue && deepEqual(*oldValue, newValue))
                continue;

            if (newValue.is_table()) {
                const toml::table &newTableValue = *newValue.as_table();
                if (oldValue && oldValue->is_table()) {
                    if (nodeIsInline(*oldValue)) {
                        replaceNode(*oldValue, serializeInlineTable(newTableValue));
                    } else {
                        std::vector<std::string> child = path;
                        child.push_back(key);
                        mergeTable(*oldValue->as_table(), newTableValue, child);
                    }
                } else {
                    std::vector<std::string> child = path;
                    child.push_back(key);
                    addSection(child, newTableValue);
                }
                continue;
            }

            if (isTableArray(newValue)) {
                const toml::array &array = *newValue.as_array();
                std::vector<std::string> child = path;
                child.push_back(key);
                if (oldValue && oldValue->is_array()) {
                    if (arrayIsBlocks(*oldValue)) {
                        std::ostringstream out;
                        for (const toml::node &element : array) {
                            out << "\n[[" << join(child) << "]]\n";
                            writeTableBody(out, *element.as_table(), {});
                        }
                        std::size_t start = 0;
                        std::size_t end = 0;
                        if (!blockArraySpan(child, &start, &end)) {
                            m_failed = true;
                            return;
                        }
                        std::string replacement = out.str();
                        if (!replacement.empty() && replacement.front() == '\n')
                            replacement.erase(0, 1);
                        replacement += '\n';
                        m_edits.push_back({start, end, std::move(replacement)});
                    } else {
                        replaceNode(*oldValue, serializeValue(newValue));
                    }
                } else {
                    addBlocks(child, array);
                }
                continue;
            }

            if (oldValue) {
                replaceNode(*oldValue, serializeValue(newValue));
            } else {
                addKey(path, key, newValue);
            }
        }
    }

    void applyInsertions() {
        std::vector<Edit> edits;
        for (const auto &[path, text] : m_keyInserts) {
            bool ok = false;
            const std::size_t position = sectionEnd(path, &ok);
            if (!ok) {
                m_failed = true;
                return;
            }
            std::string block = text;
            if (position == m_original.size() && !m_original.empty() && m_original.back() != '\n')
                block = "\n" + block;
            edits.push_back({position, position, std::move(block)});
        }
        m_edits.insert(m_edits.end(), edits.begin(), edits.end());

        for (const std::string &text : m_appends) {
            std::string block = text;
            if (!m_original.empty() && m_original.back() != '\n')
                block = "\n" + block;
            m_edits.push_back({m_original.size(), m_original.size(), std::move(block)});
        }
    }

    void applyEdits() {
        std::sort(m_edits.begin(), m_edits.end(), [](const Edit &a, const Edit &b) {
            if (a.start != b.start)
                return a.start > b.start;
            return a.end > b.end;
        });
        std::size_t lastStart = m_original.size() + 1;
        for (const Edit &edit : m_edits) {
            if (edit.end > lastStart) {
                m_failed = true;
                return;
            }
            lastStart = edit.start;
        }

        m_result = std::string(m_original);
        for (const Edit &edit : m_edits)
            m_result.replace(edit.start, edit.end - edit.start, edit.text);
    }

    std::string_view m_original;
    std::string_view m_edited;
    toml::table m_editedTable;
    std::vector<std::size_t> m_lineStarts;
    std::vector<Edit> m_edits;
    std::vector<std::string> m_appends;
    std::vector<std::pair<std::vector<std::string>, std::string>> m_keyInserts;
    std::string m_result;
    bool m_failed = false;
};

} // namespace

std::string mergeConfigText(std::string_view original, std::string_view edited) {
    Merger merger(original, edited);
    return merger.run();
}

} // namespace xerotop

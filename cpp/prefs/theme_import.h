// One-way importer for krellix theme directories. Reads theme.json, maps the
// supported subset to a native xerotop-qt theme pack and copies the referenced
// artwork into the user's themes directory. The source is never modified;
// krellix features that have no mapping are reported as notes.

#pragma once

#include <string>

namespace xerotop {

struct ThemeImportResult {
    bool ok = false;
    /// The derived destination name already exists. Ask for another name and
    /// retry with `preferredName`.
    bool nameTaken = false;
    std::string name;
    std::string error;
    /// Comma-separated krellix features that were not imported.
    std::string notes;
    /// Comma-separated caveats about features that were imported but may stay
    /// hidden, such as a banner that collapses on a short bar.
    std::string caveats;
};

/// The first existing krellix theme directory, used as the picker start.
std::string krellixThemeRoot();

/// Derive a valid xerotop-qt theme name from a krellix theme directory name.
std::string importedThemeName(const std::string &sourceDirectory);

/// Import `sourceDirectory` as `~/.config/xerotop-qt/themes/<name>/`.
/// `preferredName` overrides the sanitized source directory name.
ThemeImportResult importKrellixTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName = {});

} // namespace xerotop

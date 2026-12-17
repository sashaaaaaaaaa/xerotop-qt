// One-way importer for krellix theme directories. Reads theme.json, maps the
// supported subset to a native xerotop-qt theme pack and copies the referenced
// artwork into the user's themes directory. The source is never modified;
// krellix features that have no mapping are reported as notes.

#pragma once

#include <optional>
#include <string>
#include <vector>

namespace xerotop {

struct ThemeImportResult {
    bool ok = false;
    /// The derived destination name already exists. Ask for another name and
    /// retry with `preferredName`.
    bool nameTaken = false;
    /// Base theme name (first imported pack).
    std::string name;
    /// All imported pack names (base plus alternatives), in order.
    std::vector<std::string> names;
    std::string error;
    /// Comma-separated source features that were not imported.
    std::string notes;
    /// Comma-separated caveats about features that were imported but may stay
    /// hidden, such as a banner that collapses on a short bar.
    std::string caveats;
    /// GKrellM width hint, clamped to the prefs thickness range. Set by the
    /// GKrellM importer; absent for other import sources.
    std::optional<int> suggestedThickness;
    /// GKrellM `allow_scaling`; false means the hint should be presented with
    /// an explicit caveat because the theme does not scale to other widths.
    bool allowScaling = true;
};

/// The first existing krellix theme directory, used as the picker start.
std::string krellixThemeRoot();

/// Sanitize a raw theme name. Returns empty for an empty or reserved name.
std::string sanitizeThemeName(const std::string &raw);

/// Derive a valid xerotop-qt theme name from `theme.json`'s `name`, falling
/// back to the krellix theme directory name.
std::string importedThemeName(const std::string &sourceDirectory);

/// Import `sourceDirectory` as `~/.config/xerotop-qt/themes/<name>/`.
/// `preferredName` overrides the name derived from the source theme.
ThemeImportResult importKrellixTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName = {});

} // namespace xerotop

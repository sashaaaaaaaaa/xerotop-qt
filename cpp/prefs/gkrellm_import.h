// One-way importer for GKrellM 2 theme directories. Reads gkrellmrc (when
// present), resolves its style table against GKrellM's built-in defaults, maps
// the supported palette and artwork to a native pack and reports the features
// that have no xerotop-qt mapping. The source is never modified.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "theme_import.h"

namespace xerotop {

/// GKrellM images that are compiled into the binary and therefore available
/// as fallbacks for any theme. Everything else in the embedded default tree is
/// default-theme-only art and is not inherited by custom themes.
std::vector<std::string> gkrellmFallbackResourcePaths();

/// The first existing GKrellM theme directory, used as the picker start.
std::string gkrellmThemeRoot();

/// Derive a valid xerotop-qt theme name from a GKrellM theme directory name.
/// A directory named `gkrellm2` uses its parent (the GTK meta-theme name).
std::string importedGkrellmThemeName(const std::string &sourceDirectory);

/// Import `sourceDirectory` as `<destinationRoot>/<name>/`, defaulting to
/// `~/.config/xerotop-qt/themes/`. `preferredName` overrides the sanitized
/// source directory name.
ThemeImportResult importGkrellmTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName = {},
                                     const std::filesystem::path &destinationRoot = {});

/// Materialize GKrellM's built-in default theme (from embedded resources) as
/// a real theme pack named "gkrellmdefault" (or preferredName). Includes
/// alternatives. Defaults to the user config themes directory.
ThemeImportResult importBuiltinGkrellmDefaultTheme(
    const std::string &preferredName = {},
    const std::filesystem::path &destinationRoot = {});

} // namespace xerotop

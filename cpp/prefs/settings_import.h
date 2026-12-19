#pragma once

#include <optional>
#include <string>
#include <vector>

#include "document.h"

namespace xerotop {

enum class SettingsImportGroupKind {
    PanelList,
    BarPlacement,
    Intervals,
    Thresholds,
    ChartScaling,
};

struct SettingsImportGroup {
    SettingsImportGroupKind kind = SettingsImportGroupKind::PanelList;
    std::string name;
    bool available = false;
    bool defaultChecked = false;
    bool lossy = false;
    std::string summary;
    std::vector<std::string> notes;
};

/// One source's limits, mapped to a xerotop panel kind. A zero means the
/// source did not provide that limit; the bar treats zero as unset too.
struct ImportedThreshold {
    std::string kind;
    double warnAbove = 0.0;
    double alarmAbove = 0.0;
    double warnBelow = 0.0;
    double alarmBelow = 0.0;
};

struct ImportedChartGrid {
    std::string kind;
    int fixedGrids = 0;
};

struct SettingsImportPreview {
    std::string source;
    std::string backend; // krellix | gkrellm
    std::vector<SettingsImportGroup> groups;
    std::vector<std::string> skipped;
    std::string error;
    bool ok = false;

    // parsed payload
    std::vector<std::string> panelKinds; // known kinds in order
    std::optional<bool> floating;
    std::optional<int> x;
    std::optional<int> y;
    std::optional<int> thickness;
    std::optional<double> panelIntervalSeconds; // global/default interval
    std::vector<ImportedThreshold> thresholds;
    std::vector<ImportedChartGrid> chartGrids;
    bool hasThresholds = false; // derived: !thresholds.empty()
};

SettingsImportPreview parseKrellixSettings(const std::string &path);
SettingsImportPreview parseGkrellmUserConfig(const std::string &path);

struct SettingsApplyResult {
    bool ok = false;
    std::string error;
    std::vector<std::string> applied;
    std::vector<std::string> skipped;
};

SettingsApplyResult applySettingsImport(Document &doc, const SettingsImportPreview &preview,
                                        bool applyPanelList, bool applyPlacement,
                                        bool applyIntervals, bool applyThresholds, bool applyChartGrids = false);

} // namespace xerotop

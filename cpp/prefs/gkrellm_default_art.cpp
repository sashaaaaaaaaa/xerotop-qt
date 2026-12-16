// SPDX-License-Identifier: GPL-3.0-or-later
// Embedded GKrellM 2.5.1 default theme art/resources. The images and gkrellmrc
// files come from the GKrellM source tree (GPL-3.0-or-later; see
// cpp/prefs/gkrellm_default/README.md). They are used as fallbacks when an
// imported GKrellM theme omits an image, and as the source for the built-in
// "gkrellmdefault" theme pack.

#include "gkrellm_default_art.h"

#include <algorithm>

#include <QDirIterator>
#include <QFile>

static void ensureGkrellmDefaultResources() {
    // Force-link the qrc static init when this TU is part of a static library.
    Q_INIT_RESOURCE(gkrellm_default);
}

namespace xerotop {
namespace {

QString resourcePath(std::string_view relative) {
    QString rel = QString::fromUtf8(relative.data(), static_cast<int>(relative.size()));
    while (rel.startsWith(QLatin1Char('/')))
        rel.remove(0, 1);
    return QStringLiteral(":/gkrellm-default/gkrellm_default/") + rel;
}

} // namespace

std::optional<QByteArray> gkrellmDefaultResource(std::string_view relative) {
    ensureGkrellmDefaultResources();
    QFile file(resourcePath(relative));
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray bytes = file.readAll();
    if (bytes.isEmpty())
        return std::nullopt;
    return bytes;
}

std::vector<std::string> gkrellmDefaultResourcePaths() {
    ensureGkrellmDefaultResources();
    std::vector<std::string> paths;
    QDirIterator it(QStringLiteral(":/gkrellm-default/gkrellm_default"),
                    QDir::Files, QDirIterator::Subdirectories);
    const QString prefix = QStringLiteral(":/gkrellm-default/gkrellm_default/");
    while (it.hasNext()) {
        const QString path = it.next();
        if (path.startsWith(prefix))
            paths.push_back(path.mid(prefix.size()).toStdString());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<std::uint8_t> gkrellmDefaultKrellPanelPng() {
    const auto bytes = gkrellmDefaultResource("krell_panel.png");
    if (!bytes)
        return {};
    return std::vector<std::uint8_t>(bytes->begin(), bytes->end());
}

} // namespace xerotop

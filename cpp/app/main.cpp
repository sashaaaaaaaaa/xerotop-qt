// xerotop-qt entry point: one QApplication owns the layer-shell bar and the
// in-process preferences window. Single-instance activation forwards `--prefs`
// to an already-running process instead of starting a second bar.

#include <cstdlib>
#include <filesystem>
#include <iostream>

#include <QApplication>
#include <QCommandLineParser>
#include <QPointer>
#include <QTimer>

#include "bar_controller.h"
#include "bar_window.h"
#include "config.h"
#include "gkrellm_import.h"
#include "platform/theme_switch.h"
#include "prefs_window.h"
#include "single_instance.h"
#include "theme.h"

using namespace xerotop;

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("xerotop-qt"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QApplication::setOrganizationName(QStringLiteral("xeron"));
    QApplication::setOrganizationDomain(QStringLiteral("xeron.cc"));
    QApplication::setDesktopFileName(QStringLiteral("cc.xeron.xerotop-qt"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("gkrellm-style, battery-conscious Wayland system monitor"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption prefsOption(QStringLiteral("prefs"),
                                         QStringLiteral("Open the preferences window."));
    parser.addOption(prefsOption);
    const QCommandLineOption quitOption(
        QStringLiteral("quit"),
        QStringLiteral("Ask the running instance to quit gracefully and save placement."));
    parser.addOption(quitOption);
    parser.process(app);

    const bool wantPrefs = parser.isSet(prefsOption);
    const bool wantQuit = parser.isSet(quitOption);

    SingleInstance instance(defaultInstanceName());
    if (!instance.tryAcquire()) {
        const QString message = wantQuit ? QStringLiteral("quit")
                                         : wantPrefs ? QStringLiteral("prefs")
                                                     : QStringLiteral("activate");
        if (!instance.sendToRunning(message) && !wantQuit) {
            std::cerr << "xerotop-qt: another instance appears to be running but did not "
                         "accept the activation request\n";
        }
        return 0;
    }
    if (wantQuit)
        return 0;

    if (importLegacyConfig())
        std::cerr << "xerotop-qt: imported ~/.config/xerotop into ~/.config/xerotop-qt\n";

    // The GKrellM 2.5.1 default artwork ships in the application resources.
    // Materialize/refresh it as a regular theme pack in the data themes dir so it
    // is available to the normal filesystem theme loader. User config themes with
    // the same name win and are never touched.
    {
        std::filesystem::path dataHome;
        if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
            dataHome = xdg;
        else if (const char *home = std::getenv("HOME"); home && *home)
            dataHome = std::filesystem::path(home) / ".local" / "share";
        if (!dataHome.empty()) {
            const ThemeImportResult builtinGkrellm = ensureBuiltinGkrellmDefaultTheme(
                dataHome / "xerotop-qt" / "themes");
            if (!builtinGkrellm.ok) {
                std::cerr << "xerotop-qt: could not prepare the built-in GKrellM default theme: "
                          << builtinGkrellm.error << '\n';
            }
        }
    }

    Diagnostics diagnostics;
    Config config = loadConfig(&diagnostics);
    for (const std::string &error : diagnostics.errors)
        std::cerr << "xerotop-qt: config: " << error << '\n';

    Theme theme = resolveTheme(config.theme);

    BarController controller(config, theme);
    BarWindow bar(&controller);
    ThemeSwitchHost themeSwitch(&controller);
    // `theme_switch.auto` edits trigger the same portal read the Rust bar ran
    // from its Apply handler.
    QObject::connect(&controller, &BarController::stateChanged, &themeSwitch, [&controller,
                                                                              &themeSwitch] {
        if (controller.pendingNeeds().themeSync)
            themeSwitch.sync();
    });

    QPointer<PrefsWindow> prefsWindow;
    const auto openPreferences = [&] {
        if (!prefsWindow) {
            prefsWindow = new PrefsWindow(&controller);
            prefsWindow->setAttribute(Qt::WA_DeleteOnClose);
        }
        prefsWindow->show();
        prefsWindow->raise();
        prefsWindow->activateWindow();
    };

    QObject::connect(&bar, &BarWindow::preferencesRequested, &app, openPreferences);
    QObject::connect(&bar, &BarWindow::quitRequested, &app, &QApplication::quit);
    // A graceful quit is the last chance to persist the live floating state.
    QObject::connect(&app, &QApplication::aboutToQuit, &bar, &BarWindow::persistPlacement);
    QObject::connect(
        &instance, &SingleInstance::messageReceived, &app, [&](const QString &message) {
            if (message == QLatin1String("prefs"))
                openPreferences();
            else if (message == QLatin1String("quit"))
                emit bar.quitRequested();
            // "activate": the bar is already visible; nothing else to do.
        });

    bar.showBar();
    themeSwitch.start();
    if (wantPrefs)
        QTimer::singleShot(0, &app, openPreferences);

    return app.exec();
}

#include "main_window.h"
#include "appearance.h"

#include <QApplication>
#include <QDir>
#include <QMenuBar>
#include <QSettings>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("ZoneEditor");

    qt_common::applyAppearance();  // before the window is made
    zone_editor::MainWindow window;
    qt_common::addAppearanceMenu(window.menuBar());
    window.show();

    if (argc > 1) {
        window.open_client_dir(argv[1]);
    } else {
        QSettings settings;
        QString last = settings.value("last_client_dir").toString();
        if (!last.isEmpty() && QDir(last).exists()) {
            window.open_client_dir(last.toStdString());
        }
    }

    return app.exec();
}

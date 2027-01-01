// TactileCAD Studio (Qt6 + OpenGL 3.3 + OpenCASCADE)
#include "studio_window.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QPixmap>
#include <QSurfaceFormat>
#include <QTimer>

#include <algorithm>
#include <iostream>

int main(int argc, char** argv) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setSamples(8);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);

    QString screenshot_path;
    int win_w = 1280, win_h = 800;
    bool self_check_startup = false;
    bool open_tree = false;
    int example_idx = -1;

    for (int i = 1; i < argc; ++i) {
        const QString a = argv[i];
        if (a == "--self-check-startup") self_check_startup = true;
        else if (a == "--screenshot" && i + 1 < argc) screenshot_path = argv[++i];
        else if (a == "--size" && i + 1 < argc) {
            const QStringList parts = QString(argv[++i]).split('x');
            if (parts.size() == 2) {
                win_w = std::max(360, parts[0].toInt());
                win_h = std::max(320, parts[1].toInt());
            }
        }
        else if (a == "--w" && i + 1 < argc) win_w = std::max(320, QString(argv[++i]).toInt());
        else if (a == "--h" && i + 1 < argc) win_h = std::max(320, QString(argv[++i]).toInt());
        else if (a == "--tree" || a == "--open-tree") open_tree = true;
        else if (a == "--example" && i + 1 < argc) example_idx = QString(argv[++i]).toInt();
    }

    tcad_studio::StudioWindow win(true);
    win.resize(win_w, win_h);
    if (example_idx >= 0) win.load_example_part(example_idx);
    if (open_tree) win.open_feature_tree(true);
    win.show();

    if (self_check_startup) {
        QTimer::singleShot(150, &win, [&]() {
            std::cout << "[STARTUP OK] TactileCAD Studio initialized\n";
            app.exit(0);
        });
    } else if (!screenshot_path.isEmpty()) {
        QTimer::singleShot(350, &win, [&]() {
            QApplication::processEvents();
            const QPixmap pm = win.grab();
            if (!pm.save(screenshot_path)) {
                std::cerr << "Failed to save screenshot: " << screenshot_path.toStdString() << "\n";
                app.exit(16);
                return;
            }
            app.exit(0);
        });
    }
    return app.exec();
}

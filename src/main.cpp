#include "core/Resources.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QIcon>
#include <QSettings>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    loomInitResources();
    QApplication::setApplicationName("Loom");
    QApplication::setOrganizationName("eulercodes");
    QApplication::setOrganizationDomain("github.com/eulercodes");
    QApplication::setApplicationVersion(LOOM_VERSION);
    QApplication::setWindowIcon(QIcon(":/icons/loom.png"));
    QGuiApplication::setDesktopFileName("loom");
    loom::applyTheme(app);

    QCommandLineParser cli;
    cli.setApplicationDescription("Weave machine learning pipelines from any Python package");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption screenshot("screenshot", "Open FILE, run it, save a PNG of the window and quit (used for docs and CI).", "png");
    cli.addOption(screenshot);
    QCommandLineOption size("size", "Window size for --screenshot, e.g. 1900x1050.", "WxH");
    cli.addOption(size);
    QCommandLineOption panel("panel", "Panel(s) to show in the screenshot, comma separated: timeline, code, log, data, insights.", "name");
    QCommandLineOption select("select", "Select this brick id before the screenshot.", "id");
    QCommandLineOption replay("replay", "With --screenshot: replay the run saved in the file instead of executing it (needs no Python).");
    cli.addOption(replay);
    cli.addOption(panel);
    cli.addOption(select);
    cli.addPositionalArgument("file", "Pipeline (.json) to open.", "[file]");
    cli.process(app);

    if (cli.isSet(screenshot)) {                      // never read or write the user's saved window state
        const QString dir = QDir::tempPath() + "/loom-shot-settings";
        QDir(dir).removeRecursively();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
    }

    loom::MainWindow w;
    if (cli.isSet(size)) {
        const QStringList wh = cli.value(size).split('x');
        if (wh.size() == 2)
            w.resize(wh[0].toInt(), wh[1].toInt());
    }
    w.show();
    const QString file = cli.positionalArguments().value(0);
    const bool isModel = file.endsWith(".onnx", Qt::CaseInsensitive);
    if (!file.isEmpty() && !isModel)
        w.loadFile(file);
    if (cli.isSet(screenshot)) {
        const QString out = cli.value(screenshot);
        w.setPace(0);
        QObject::connect(&w, &loom::MainWindow::runFinished, &app, [&w, &cli, out, panel, select, &app] {
            QTimer::singleShot(500, &app, [&w, &cli, out, panel, select, &app] {
                if (cli.isSet(select))                       // select first: the Data tab needs a selected brick
                    w.selectNode(cli.value(select).toInt());
                if (cli.isSet(panel))
                    for (const QString &name : cli.value(panel).split(','))     // e.g. --panel data,timeline
                        w.showPanel(name.trimmed());
                QTimer::singleShot(250, &app, [&w, out, &app] {
                    w.grab().save(out);
                    app.quit();
                });
            });
        });
        const bool doReplay = cli.isSet(replay);
        auto start = [&w, doReplay] { w.fitView(); doReplay ? w.replay() : w.run(); };
        if (isModel) {
            QObject::connect(&w, &loom::MainWindow::modelLoaded, &app, [&w, start] { QTimer::singleShot(300, &w, start); });
            w.openModelFile(file);
        } else {
            QTimer::singleShot(600, &w, start);
        }
        QTimer::singleShot(120000, &app, &QCoreApplication::quit);   // never hang CI
    } else if (isModel) {
        w.openModelFile(file);
    }
    return app.exec();
}

#include "core/Resources.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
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
    cli.addPositionalArgument("file", "Pipeline (.json) to open.", "[file]");
    cli.process(app);

    loom::MainWindow w;
    if (cli.isSet(size)) {
        const QStringList wh = cli.value(size).split('x');
        if (wh.size() == 2)
            w.resize(wh[0].toInt(), wh[1].toInt());
    }
    w.show();
    if (!cli.positionalArguments().isEmpty())
        w.loadFile(cli.positionalArguments().first());
    if (cli.isSet(screenshot)) {
        const QString out = cli.value(screenshot);
        w.setPace(0);
        QObject::connect(&w, &loom::MainWindow::runFinished, &app, [&w, out, &app] {
            QTimer::singleShot(400, &app, [&w, out, &app] {
                w.grab().save(out);
                app.quit();
            });
        });
        QTimer::singleShot(600, &w, [&w] { w.fitView(); w.run(); });
        QTimer::singleShot(120000, &app, &QCoreApplication::quit);   // never hang CI
    }
    return app.exec();
}

#include "Introspector.h"
#include "Resources.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QStandardPaths>

namespace loom {

QString Introspector::extractScript(const QString &resourceName)
{
    loomInitResources();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/scripts";
    QDir().mkpath(dir);
    const QString dst = dir + "/" + resourceName;
    QFile::remove(dst);
    QFile::copy(":/python/" + resourceName, dst);
    QFile::setPermissions(dst, QFile::permissions(dst) | QFileDevice::WriteOwner);
    return dst;
}

void Introspector::scan(const QString &python, const QString &module)
{
    if (busy())
        return;
    m_module = module;
    m_outFile = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                + "/loom-scan-" + module + ".json";
    QFile::remove(m_outFile);
    delete m_proc;
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        const QByteArray log = m_proc->readAll();
        QFile f(m_outFile);
        if (code != 0 && !f.exists()) {
            emit failed(QString("Scan failed:\n%1").arg(QString::fromLocal8Bit(log).right(2000)));
            return;
        }
        if (!f.open(QIODevice::ReadOnly)) {
            emit failed("Scan produced no output.");
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        QVector<BrickSpec> bricks;
        for (const auto &v : o["bricks"].toArray())
            bricks.push_back(BrickSpec::fromJson(v.toObject()));
        QStringList errs;
        for (const auto &e : o["errors"].toArray())
            errs << e.toString();
        if (bricks.isEmpty() && !errs.isEmpty() && errs.first().startsWith("import failed")) {
            emit failed(QString("Cannot import '%1': %2").arg(m_module, errs.first()));
            return;
        }
        emit scanned(o["package"].toString(m_module), bricks, o["version"].toString(), errs);
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            emit failed("Could not start the environment's Python.");
    });
    m_proc->start(python, {extractScript("introspect.py"), module, "--out", m_outFile});
}

} // namespace loom

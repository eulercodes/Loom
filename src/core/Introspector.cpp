#include "Introspector.h"
#include "Resources.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace loom {

QString Introspector::scratchDir()
{
    static QTemporaryDir dir(QDir::tempPath() + "/loom-XXXXXX");      // created 0700, random suffix
    if (dir.isValid())
        return dir.path();
    const QString fallback = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/scratch";
    QDir().mkpath(fallback);                                         // the user's own data folder is private as well
    return fallback;
}

QString Introspector::extractScript(const QString &resourceName)
{
    loomInitResources();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/scripts";
    QDir().mkpath(dir);
    const QString dst = dir + "/" + resourceName;
    for (const char *dep : {"runner.py"})        // inspect_model.py imports runner.py from its own folder
        if (resourceName != dep) {                // always refresh: a stale copy would outlive an app upgrade
            QFile::remove(dir + "/" + dep);
            QFile::copy(QString(":/python/") + dep, dir + "/" + dep);
            QFile::setPermissions(dir + "/" + dep, QFile::permissions(dir + "/" + dep) | QFileDevice::WriteOwner);
        }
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
    static int serial = 0;
    m_outFile = scratchDir() + QString("/scan-%1.json").arg(++serial);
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
        f.remove();                                               // scan results can be large: do not leave them behind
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

void Introspector::scanCode(const QString &python, const QString &code)
{
    if (m_codeProc) {                                  // the latest edit wins
        m_codeProc->disconnect(this);
        m_codeProc->kill();
        m_codeProc->deleteLater();
    }
    const QString tmp = scratchDir();
    const QString src = tmp + "/custom-code.py", out = tmp + "/custom-bricks.json";
    {
        QFile f(src);
        if (!f.open(QIODevice::WriteOnly))
            return;
        f.write(code.toUtf8());
    }
    QFile::remove(out);
    m_codeProc = new QProcess(this);
    QProcess *p = m_codeProc;
    connect(p, &QProcess::finished, this, [this, p, out] {
        QFile f(out);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            QVector<BrickSpec> bricks;
            for (const auto &v : o["bricks"].toArray())
                bricks.push_back(BrickSpec::fromJson(v.toObject()));
            QVector<CodeError> errors;
            for (const auto &e : o["errors"].toArray())
                errors.push_back({e.toObject()["line"].toInt(1), e.toObject()["message"].toString()});
            emit codeParsed(bricks, errors);
        }
        if (m_codeProc == p)
            m_codeProc = nullptr;
        p->deleteLater();
    });
    p->start(python, {extractScript("introspect_code.py"), src, "--out", out});
}

void Introspector::inspectModel(const QString &python, const QString &modelPath)
{
    if (m_modelProc && m_modelProc->state() != QProcess::NotRunning)
        return;
    delete m_modelProc;
    const QString out = scratchDir() + "/model-graph.json";
    QFile::remove(out);
    m_modelProc = new QProcess(this);
    QProcess *p = m_modelProc;
    connect(p, &QProcess::finished, this, [this, p, out] {
        const QByteArray log = p->readAllStandardOutput() + p->readAllStandardError();
        QFile f(out);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject g = QJsonDocument::fromJson(f.readAll()).object();
            if (!g["nodes"].toArray().isEmpty()) {
                emit modelGraph(g);
                return;
            }
        }
        QString msg = QString::fromUtf8(log).trimmed();
        for (const QByteArray &line : log.split('\n')) {          // prefer the runner's own error message
            const QJsonObject e = QJsonDocument::fromJson(line).object();
            if (e["event"].toString() == "error")
                msg = e["message"].toString();
        }
        emit modelFailed(msg.isEmpty() ? "The model could not be read." : msg);
    });
    connect(p, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            emit modelFailed("Could not start the environment's Python.");
    });
    p->start(python, {extractScript("inspect_model.py"), "graph", modelPath, "--out", out});
}

} // namespace loom

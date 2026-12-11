#include "RunSession.h"
#include "Introspector.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace loom {

void RunSession::start(const QString &python, const Graph &graph)
{
    if (running())
        return;
    const QString gpath = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/loom-run.json";
    {
        QSaveFile f(gpath);
        if (!f.open(QIODevice::WriteOnly)) {
            emit log("Cannot write temporary graph file.");
            emit finished(false, 0);
            return;
        }
        f.write(QJsonDocument(graph.toJson()).toJson(QJsonDocument::Compact));
        f.commit();
    }
    m_failed = false;
    m_buf.clear();
    delete m_proc;
    m_proc = new QProcess(this);
    m_proc->setProcessEnvironment([] {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("PYTHONUNBUFFERED", "1");
        env.insert("PYTHONIOENCODING", "utf-8");
        return env;
    }());
    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this] {
        m_buf += m_proc->readAllStandardOutput();
        int nl;
        while ((nl = m_buf.indexOf('\n')) >= 0) {
            handleLine(m_buf.left(nl));
            m_buf.remove(0, nl + 1);
        }
    });
    connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
        emit log(QString::fromUtf8(m_proc->readAllStandardError()).trimmed());
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            emit log("Could not start the environment's Python.");
            emit finished(false, 0);
        }
    });
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (!m_failed && code != 0)
            emit finished(false, m_total);
    });
    m_proc->start(python, {Introspector::extractScript("runner.py"), gpath});
}

void RunSession::stop()
{
    if (running())
        m_proc->kill();
}

void RunSession::handleLine(const QByteArray &line)
{
    const QJsonObject o = QJsonDocument::fromJson(line).object();
    if (o.isEmpty()) {
        if (!line.trimmed().isEmpty())
            emit log(QString::fromUtf8(line));
        return;
    }
    const QString ev = o["event"].toString();
    if (ev == "plan") {
        QVector<int> order;
        for (const auto &v : o["order"].toArray())
            order << v.toInt();
        emit planned(order);
    } else if (ev == "flow") {
        emit flow(o["src"].toInt(), o["dst"].toInt());
    } else if (ev == "start") {
        emit nodeStarted(o["id"].toInt());
    } else if (ev == "done") {
        NodeStats s;
        s.ms = o["ms"].toDouble();
        s.done = true;
        const QJsonObject sm = o["summary"].toObject();
        s.type = sm["type"].toString();
        s.bytes = sm.contains("bytes") ? qint64(sm["bytes"].toDouble()) : -1;
        if (sm["shape"].isArray()) {
            QStringList dims;
            for (const auto &d : sm["shape"].toArray())
                dims << QString::number(d.toInt());
            s.shape = "(" + dims.join(", ") + ")";
        } else if (sm.contains("len")) {
            s.shape = QString("len %1").arg(sm["len"].toInt());
        }
        emit nodeDone(o["id"].toInt(), s);
    } else if (ev == "error") {
        m_failed = true;
        emit nodeFailed(o["id"].isNull() ? -1 : o["id"].toInt(), o["message"].toString());
        if (o.contains("trace"))
            emit log(o["trace"].toString());
        emit finished(false, m_total);
    } else if (ev == "finished") {
        m_total = o["total_ms"].toDouble();
        emit finished(true, m_total);
    }
}

} // namespace loom

#include "RunSession.h"
#include "Introspector.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace loom {

// null = unknown (estimator has no loss) -> NaN; "nan"/"inf" strings = the trainer diverged -> +/-inf
static double readNumber(const QJsonValue &v)
{
    if (v.isNull() || v.isUndefined())
        return qQNaN();
    if (v.isString())
        return v.toString() == "-inf" ? -qInf() : qInf();
    return v.toDouble(qQNaN());
}

static QJsonValue writeNumber(double d)
{
    if (qIsNaN(d))
        return QJsonValue(QJsonValue::Null);
    if (qIsInf(d))
        return d > 0 ? "inf" : "-inf";
    return d;
}

static QJsonArray toArray(const QVector<double> &v)
{
    QJsonArray a;
    for (double d : v)
        a.append(writeNumber(d));
    return a;
}

static QVector<double> fromArray(const QJsonArray &a)
{
    QVector<double> v;
    for (const auto &x : a)
        v << readNumber(x);
    return v;
}

QJsonObject NodeStats::toJson() const
{
    QJsonObject o{{"ms", cost()}, {"type", type}, {"shape", shape}, {"dtype", dtype}, {"bytes", double(bytes)}};
    if (cached)
        o["cached"] = true;
    if (params)
        o["params"] = double(params);
    if (!preview.isEmpty())
        o["preview"] = preview;
    if (hasValues) {
        QJsonArray h;
        for (int b : hist)
            h.append(b);
        o["stats"] = QJsonObject{{"min", min}, {"max", max}, {"mean", mean}, {"std", stdev}, {"nan", double(nan)},
                                 {"inf", double(inf)}, {"zero_frac", zeroFrac}, {"hist", h}};
    }
    if (!loss.isEmpty() || !valLoss.isEmpty() || !metric.isEmpty())
        o["train"] = QJsonObject{{"loss", toArray(loss)}, {"val_loss", toArray(valLoss)}, {"metric", toArray(metric)},
                                 {"metric_name", metricName}, {"epochs", epochs}};
    return o;
}

NodeStats NodeStats::fromJson(const QJsonObject &o)
{
    NodeStats s;
    s.done = true;
    s.ms = s.origMs = o["ms"].toDouble();                       // a saved run records what each step cost
    s.cached = o["cached"].toBool();
    s.type = o["type"].toString();
    s.shape = o["shape"].toString();
    s.dtype = o["dtype"].toString();
    s.bytes = o.contains("bytes") ? qint64(o["bytes"].toDouble(-1)) : -1;
    s.params = qint64(o["params"].toDouble());
    s.preview = o["preview"].toString();
    const QJsonObject st = o["stats"].toObject();
    if (!st.isEmpty()) {
        s.hasValues = st.contains("mean");
        s.min = st["min"].toDouble();
        s.max = st["max"].toDouble();
        s.mean = st["mean"].toDouble();
        s.stdev = st["std"].toDouble();
        s.zeroFrac = st["zero_frac"].toDouble();
        s.nan = qint64(st["nan"].toDouble());
        s.inf = qint64(st["inf"].toDouble());
        for (const auto &h : st["hist"].toArray())
            s.hist << h.toInt();
    }
    const QJsonObject tr = o["train"].toObject();
    if (!tr.isEmpty()) {
        s.loss = fromArray(tr["loss"].toArray());
        s.valLoss = fromArray(tr["val_loss"].toArray());
        s.metric = fromArray(tr["metric"].toArray());
        s.metricName = tr["metric_name"].toString();
        s.epochs = tr["epochs"].toInt();
    }
    return s;
}

NodeStats NodeStats::fromSummary(double ms, const QJsonObject &sm)
{
    NodeStats s;
    s.ms = ms;
    s.done = true;
    s.type = sm["type"].toString();
    s.dtype = sm["dtype"].toString();
    s.bytes = sm.contains("bytes") ? qint64(sm["bytes"].toDouble()) : -1;
    s.params = qint64(sm["params"].toDouble());
    if (sm["shape"].isArray()) {
        QStringList dims;
        for (const auto &d : sm["shape"].toArray())
            dims << QString::number(d.toInt());
        s.shape = "(" + dims.join(", ") + ")";
    } else if (sm.contains("len")) {
        s.shape = QString("len %1").arg(sm["len"].toInt());
    }
    s.preview = sm["preview"].toString();
    if (sm["items"].isArray()) {                      // tuple/list outputs: say what is inside
        QStringList items;
        for (const auto &i : sm["items"].toArray())
            items << i.toString();
        s.preview = "[" + items.join(", ") + "]\n" + s.preview;
    }
    const QJsonObject st = sm["stats"].toObject();
    s.nan = qint64(st["nan"].toDouble());
    s.inf = qint64(st["inf"].toDouble());
    if (st.contains("mean")) {
        s.hasValues = true;
        s.min = st["min"].toDouble();
        s.max = st["max"].toDouble();
        s.mean = st["mean"].toDouble();
        s.stdev = st["std"].toDouble();
        s.zeroFrac = st["zero_frac"].toDouble();
        for (const auto &h : st["hist"].toArray())
            s.hist << h.toInt();
    }
    return s;
}

void RunSession::send(const QJsonObject &cmd)
{
    if (workerAlive())
        m_worker->write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
}

void RunSession::pump(QProcess *p, QByteArray &buf)
{
    buf += p->readAllStandardOutput();
    int nl;
    while ((nl = buf.indexOf('\n')) >= 0) {
        handleLine(buf.left(nl));
        buf.remove(0, nl + 1);
    }
}

void RunSession::ensureWorker(const QString &python)
{
    if (workerAlive() && m_workerPython == python)
        return;
    if (m_worker) {                                              // a different interpreter, or a dead process: replace it
        m_expectedExit = true;
        m_worker->disconnect(this);
        m_worker->kill();
        m_worker->deleteLater();
        m_worker = nullptr;
        m_expectedExit = false;
    }
    m_ready = m_busy = false;
    m_warmed.clear();
    m_workerBuf.clear();
    m_workerPython = python;
    m_worker = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUNBUFFERED", "1");
    env.insert("PYTHONIOENCODING", "utf-8");
    m_worker->setProcessEnvironment(env);
    QProcess *w = m_worker;
    connect(w, &QProcess::readyReadStandardOutput, this, [this, w] { pump(w, m_workerBuf); });
    connect(w, &QProcess::readyReadStandardError, this, [this, w] {
        const QString t = QString::fromUtf8(w->readAllStandardError()).trimmed();
        if (!t.isEmpty())
            emit log(t);
    });
    connect(w, &QProcess::errorOccurred, this, [this, w](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && w == m_worker) {
            const bool wasBusy = m_busy;
            m_busy = m_ready = false;
            m_worker = nullptr;
            w->deleteLater();
            emit workerStopped("could not start Python");
            if (wasBusy) {
                emit nodeFailed(-1, "Could not start the environment's Python.", QString());
                emit finished(false, 0);
            }
        }
    });
    connect(w, &QProcess::finished, this, [this, w](int code, QProcess::ExitStatus) {
        if (w != m_worker)
            return;
        const bool wasBusy = m_busy, expected = m_expectedExit;
        m_busy = m_ready = false;
        m_worker = nullptr;
        w->deleteLater();
        emit workerStopped(expected ? "stopped" : QString("exit code %1").arg(code));
        if (!wasBusy)
            return;
        if (expected) {
            emit cancelled();
            emit finished(false, m_total);
        } else {
            emit nodeFailed(-1, QString("The Python worker stopped unexpectedly (exit code %1). The result cache was lost; "
                                        "press Run to start a new worker.").arg(code), QString());
            emit finished(false, m_total);
        }
    });
    w->start(python, {Introspector::extractScript("worker.py")});
}

void RunSession::start(const QString &python, const Graph &graph, bool fresh)
{
    if (running())
        return;
    ensureWorker(python);
    m_busy = true;
    m_total = 0;
    send({{"cmd", "run"}, {"graph", graph.toJson()}, {"fresh", fresh}});
}

void RunSession::cancel()
{
    if (m_busy)
        send({{"cmd", "cancel"}});
    else if (tracing())
        kill();
}

void RunSession::kill()
{
    if (tracing())
        m_trace->kill();
    if (workerAlive() && m_busy) {
        m_expectedExit = true;
        m_worker->kill();
    }
}

void RunSession::restartWorker()
{
    if (!m_worker)
        return;
    m_expectedExit = true;
    QProcess *w = m_worker;
    w->disconnect(this);
    m_worker = nullptr;
    const bool wasBusy = m_busy;
    m_busy = m_ready = false;
    m_warmed.clear();
    w->kill();
    w->deleteLater();
    m_expectedExit = false;
    emit workerStopped("restarted");
    if (wasBusy) {
        emit cancelled();
        emit finished(false, m_total);
    }
}

void RunSession::clearCache() { send({{"cmd", "clear_cache"}}); }

void RunSession::warm(const QString &python, const QStringList &modules)
{
    QStringList fresh;
    for (const QString &m : modules)
        if (!m.isEmpty() && !m_warmed.contains(m))
            fresh << m;
    if (fresh.isEmpty())
        return;
    ensureWorker(python);
    for (const QString &m : fresh)
        m_warmed.insert(m);
    send({{"cmd", "warm"}, {"modules", QJsonArray::fromStringList(fresh)}});
}

void RunSession::shutdown()
{
    if (m_trace && m_trace->state() != QProcess::NotRunning)
        m_trace->kill();
    if (!m_worker)
        return;
    QProcess *w = m_worker;
    m_worker = nullptr;
    w->disconnect(this);
    if (w->state() != QProcess::NotRunning) {
        w->write("{\"cmd\":\"shutdown\"}\n");
        w->closeWriteChannel();
        if (!w->waitForFinished(1500))
            w->kill();
    }
    w->deleteLater();
}

void RunSession::startTrace(const QString &python, const QString &modelPath, const QString &inputShape)
{
    if (running())
        return;
    QStringList args{"trace", modelPath};
    if (!inputShape.isEmpty())
        args << "--shape" << inputShape;
    launchTrace(python, "inspect_model.py", args);
}

void RunSession::launchTrace(const QString &python, const QString &script, const QStringList &args)
{
    m_failed = false;
    m_traceBuf.clear();
    m_total = 0;
    delete m_trace;
    m_trace = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUNBUFFERED", "1");
    env.insert("PYTHONIOENCODING", "utf-8");
    m_trace->setProcessEnvironment(env);
    QProcess *p = m_trace;
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p] { pump(p, m_traceBuf); });
    connect(p, &QProcess::readyReadStandardError, this, [this, p] { emit log(QString::fromUtf8(p->readAllStandardError()).trimmed()); });
    connect(p, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            emit log("Could not start the environment's Python.");
            emit finished(false, 0);
        }
    });
    connect(p, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (!m_failed && code != 0)
            emit finished(false, m_total);
    });
    p->start(python, QStringList{Introspector::extractScript(script)} + args);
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
    if (ev == "ready") {
        m_ready = true;
        emit workerStarted();
    } else if (ev == "plan") {
        QVector<int> order;
        for (const auto &v : o["order"].toArray())
            order << v.toInt();
        emit planned(order);
    } else if (ev == "flow") {
        emit flow(o["src"].toInt(), o["dst"].toInt());
    } else if (ev == "start") {
        emit nodeStarted(o["id"].toInt());
    } else if (ev == "done") {
        NodeStats s = NodeStats::fromSummary(o["ms"].toDouble(), o["summary"].toObject());
        s.cached = o["cached"].toBool();
        s.origMs = s.cached ? o["orig_ms"].toDouble() : s.ms;
        emit nodeDone(o["id"].toInt(), s);
    } else if (ev == "progress") {
        TrainPoint p;
        p.epoch = o["epoch"].toInt();
        p.epochs = o["epochs"].toInt();
        p.loss = readNumber(o["loss"]);
        p.valLoss = readNumber(o["val_loss"]);
        p.metric = readNumber(o["metric"]);
        p.metricName = o["metric_name"].toString();
        p.ms = o["ms"].toDouble();
        emit progress(o["id"].toInt(), p);
    } else if (ev == "log") {
        emit log(o["text"].toString());
    } else if (ev == "error") {
        m_failed = true;
        m_busy = false;
        emit nodeFailed(o["id"].isNull() ? -1 : o["id"].toInt(), o["message"].toString(), o["trace"].toString());
        emit finished(false, m_total);
    } else if (ev == "cancelled") {
        m_busy = false;
        emit cancelled();
        emit finished(false, m_total);
    } else if (ev == "finished") {
        m_total = o["total_ms"].toDouble();
        m_busy = false;
        const QJsonObject c = o["cache"].toObject();
        if (!c.isEmpty()) {
            CacheInfo ci;
            ci.hits = c["hits"].toInt();
            ci.misses = c["misses"].toInt();
            ci.entries = c["entries"].toInt();
            ci.bytes = qint64(c["bytes"].toDouble());
            ci.savedMs = c["saved_ms"].toDouble();
            emit cacheInfo(ci);
        }
        emit finished(true, m_total);
    }
}

} // namespace loom

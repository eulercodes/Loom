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
    QJsonObject o{{"ms", ms}, {"type", type}, {"shape", shape}, {"dtype", dtype}, {"bytes", double(bytes)}};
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
    s.ms = o["ms"].toDouble();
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
    launch(python, "runner.py", {gpath});
}

void RunSession::startTrace(const QString &python, const QString &modelPath, const QString &inputShape)
{
    if (running())
        return;
    QStringList args{"trace", modelPath};
    if (!inputShape.isEmpty())
        args << "--shape" << inputShape;
    launch(python, "inspect_model.py", args);
}

void RunSession::launch(const QString &python, const QString &script, const QStringList &args)
{
    m_failed = false;
    m_buf.clear();
    m_total = 0;
    delete m_proc;
    m_proc = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUNBUFFERED", "1");
    env.insert("PYTHONIOENCODING", "utf-8");
    m_proc->setProcessEnvironment(env);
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
    m_proc->start(python, QStringList{Introspector::extractScript(script)} + args);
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
        emit nodeDone(o["id"].toInt(), NodeStats::fromSummary(o["ms"].toDouble(), o["summary"].toObject()));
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
    } else if (ev == "error") {
        m_failed = true;
        emit nodeFailed(o["id"].isNull() ? -1 : o["id"].toInt(), o["message"].toString(), o["trace"].toString());
        if (o.contains("trace"))
            emit log(o["trace"].toString());
        emit finished(false, m_total);
    } else if (ev == "finished") {
        m_total = o["total_ms"].toDouble();
        emit finished(true, m_total);
    }
}

} // namespace loom

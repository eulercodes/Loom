#pragma once
#include "Graph.h"
#include <QJsonObject>
#include <QObject>
#include <QProcess>

namespace loom {

// What one brick produced and how long it took. Saved with the pipeline so a run can be replayed.
struct NodeStats {
    double ms = 0;
    qint64 bytes = -1;
    QString type, shape, dtype, preview;
    bool done = false;
    QString error;

    // value statistics of the output (arrays, tensors, frames)
    bool hasValues = false;
    double min = 0, max = 0, mean = 0, stdev = 0, zeroFrac = 0;
    qint64 nan = 0, inf = 0;
    QVector<int> hist;
    qint64 params = 0;       // parameter count when the output is a model

    // training (loom.Train): one entry per epoch
    QVector<double> loss, valLoss, metric;
    QString metricName;
    int epochs = 0;

    QJsonObject toJson() const;
    static NodeStats fromJson(const QJsonObject &o);
    static NodeStats fromSummary(double ms, const QJsonObject &summary);   // runner.py "done" event
};

struct TrainPoint {
    int epoch = 0, epochs = 0;
    double loss = qQNaN(), valLoss = qQNaN(), metric = qQNaN(), ms = 0;
    QString metricName;
};

// Executes a graph with runner.py (or traces a model with inspect_model.py) and turns the
// JSON-lines output into signals.
class RunSession : public QObject {
    Q_OBJECT
public:
    explicit RunSession(QObject *parent = nullptr) : QObject(parent) {}
    bool running() const { return m_proc && m_proc->state() != QProcess::NotRunning; }

public slots:
    void start(const QString &python, const Graph &graph);
    void startTrace(const QString &python, const QString &modelPath, const QString &inputShape);
    void stop();

signals:
    void planned(const QVector<int> &order);
    void flow(int src, int dst);
    void nodeStarted(int id);
    void nodeDone(int id, const loom::NodeStats &stats);
    void progress(int id, const loom::TrainPoint &point);
    void nodeFailed(int id, const QString &message, const QString &trace);
    void finished(bool ok, double totalMs);
    void log(const QString &line);

private:
    void launch(const QString &python, const QString &script, const QStringList &args);
    void handleLine(const QByteArray &line);
    QProcess *m_proc = nullptr;
    QByteArray m_buf;
    bool m_failed = false;
    double m_total = 0;
};

} // namespace loom

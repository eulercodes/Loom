#pragma once
#include "Graph.h"
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QSet>

namespace loom {

// What one brick produced and how long it took. Saved with the pipeline so a run can be replayed.
struct NodeStats {
    double ms = 0;               // time spent on this brick in the run that produced it
    double origMs = 0;           // when the result was reused from the cache: what computing it originally took
    bool cached = false;         // reused from the cache instead of executed
    double cost() const { return cached && origMs > 0 ? origMs : ms; }   // what the step really costs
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

struct CacheInfo {
    int hits = 0, misses = 0, entries = 0;
    qint64 bytes = 0;
    double savedMs = 0;          // compute time avoided by reusing results
};

struct TrainPoint {
    int epoch = 0, epochs = 0;
    double loss = qQNaN(), valLoss = qQNaN(), metric = qQNaN(), ms = 0;
    QString metricName;
};

// Runs graphs in a long-lived Python worker (worker.py) so imports are paid once and results of unchanged
// bricks are reused between runs. Model traces (inspect_model.py) use a one-shot process.
class RunSession : public QObject {
    Q_OBJECT
public:
    explicit RunSession(QObject *parent = nullptr) : QObject(parent) {}
    ~RunSession() override { shutdown(); }

    bool running() const { return m_busy || tracing(); }              // a run or a trace is in progress
    bool tracing() const { return m_trace && m_trace->state() != QProcess::NotRunning; }
    bool workerAlive() const { return m_worker && m_worker->state() != QProcess::NotRunning; }
    bool workerReady() const { return workerAlive() && m_ready; }

public slots:
    void start(const QString &python, const Graph &graph, bool fresh = false);   // fresh: ignore and clear the cache
    void startTrace(const QString &python, const QString &modelPath, const QString &inputShape);
    void cancel();                                       // cooperative: stops between bricks / epochs, keeps the cache
    void kill();                                         // hard stop; the worker (and its cache) is lost
    void stop() { kill(); }
    void restartWorker();                                // e.g. after pip install: fresh imports, empty cache
    void clearCache();
    void warm(const QString &python, const QStringList &modules);   // import ahead of time while idle
    void shutdown();                                     // graceful; used when the app closes

signals:
    void planned(const QVector<int> &order);
    void flow(int src, int dst);
    void nodeStarted(int id);
    void nodeDone(int id, const loom::NodeStats &stats);
    void progress(int id, const loom::TrainPoint &point);
    void nodeFailed(int id, const QString &message, const QString &trace);
    void finished(bool ok, double totalMs);
    void cancelled();                                    // emitted before finished(false) after a cooperative stop
    void cacheInfo(const loom::CacheInfo &info);         // before finished(true)
    void workerStarted();
    void workerStopped(const QString &why);
    void log(const QString &line);

private:
    void ensureWorker(const QString &python);
    void send(const QJsonObject &cmd);
    void pump(QProcess *p, QByteArray &buf);
    void launchTrace(const QString &python, const QString &script, const QStringList &args);
    void handleLine(const QByteArray &line);

    QProcess *m_worker = nullptr, *m_trace = nullptr;
    QByteArray m_workerBuf, m_traceBuf;
    QString m_workerPython;
    QSet<QString> m_warmed;
    bool m_ready = false, m_busy = false, m_expectedExit = false, m_failed = false;
    double m_total = 0;
};

} // namespace loom

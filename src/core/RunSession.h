#pragma once
#include "Graph.h"
#include <QJsonObject>
#include <QObject>
#include <QProcess>

namespace loom {

struct NodeStats {
    double ms = 0;
    qint64 bytes = -1;
    QString type;
    QString shape;
    bool done = false;
    QString error;
};

// Executes a graph with runner.py and turns its JSON-lines output into signals.
class RunSession : public QObject {
    Q_OBJECT
public:
    explicit RunSession(QObject *parent = nullptr) : QObject(parent) {}
    bool running() const { return m_proc && m_proc->state() != QProcess::NotRunning; }

public slots:
    void start(const QString &python, const Graph &graph);
    void stop();

signals:
    void planned(const QVector<int> &order);
    void flow(int src, int dst);
    void nodeStarted(int id);
    void nodeDone(int id, const loom::NodeStats &stats);
    void nodeFailed(int id, const QString &message);
    void finished(bool ok, double totalMs);
    void log(const QString &line);

private:
    void handleLine(const QByteArray &line);
    QProcess *m_proc = nullptr;
    QByteArray m_buf;
    bool m_failed = false;
    double m_total = 0;
};

} // namespace loom

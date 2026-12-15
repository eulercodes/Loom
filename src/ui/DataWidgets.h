#pragma once
#include "core/Graph.h"
#include "core/RunSession.h"
#include <QLabel>
#include <QTableWidget>
#include <QWidget>

namespace loom {

QString formatMs(double ms);
QString formatCount(qint64 n);     // 1234567 -> "1.2M"

// Histogram of an output's values, with the mean marked.
class HistogramWidget : public QWidget {
    Q_OBJECT
public:
    explicit HistogramWidget(QWidget *parent = nullptr);
    void setStats(const NodeStats *s);
    QSize sizeHint() const override { return {280, 96}; }
protected:
    void paintEvent(QPaintEvent *) override;
private:
    NodeStats m_s;
    bool m_has = false;
};

// Training loss per epoch (train and validation).
class CurveWidget : public QWidget {
    Q_OBJECT
public:
    explicit CurveWidget(QWidget *parent = nullptr);
    void setStats(const NodeStats *s);
    QSize sizeHint() const override { return {280, 120}; }
protected:
    void paintEvent(QPaintEvent *) override;
private:
    NodeStats m_s;
    bool m_has = false;
};

// Every brick in execution order: time, running total, share, and what the data looks like after it.
class TimelinePanel : public QWidget {
    Q_OBJECT
public:
    explicit TimelinePanel(QWidget *parent = nullptr);
    void refresh(const Graph &g, const QMap<int, NodeStats> &stats, double computeMs, double wallMs, const CacheInfo &cache = {});
    void clear();
signals:
    void nodeActivated(int id);
private:
    QLabel *m_summary;
    QTableWidget *m_table;
};

} // namespace loom

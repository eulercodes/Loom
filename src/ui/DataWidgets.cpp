#include "DataWidgets.h"
#include "Theme.h"
#include <QHeaderView>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <cmath>

namespace loom {

QString formatMs(double ms)
{
    if (ms < 1.0)
        return QString("%1 µs").arg(ms * 1000.0, 0, 'f', 0);
    if (ms < 1000.0)
        return QString("%1 ms").arg(ms, 0, 'f', ms < 10 ? 2 : (ms < 100 ? 1 : 0));
    return QString("%1 s").arg(ms / 1000.0, 0, 'f', 2);
}

QString formatCount(qint64 n)
{
    if (n >= 1000000000)
        return QString("%1B").arg(n / 1e9, 0, 'f', 1);
    if (n >= 1000000)
        return QString("%1M").arg(n / 1e6, 0, 'f', 1);
    if (n >= 1000)
        return QString("%1K").arg(n / 1e3, 0, 'f', 1);
    return QString::number(n);
}

static QString g3(double v) { return QString::number(v, 'g', 3); }

// ───────────────────────────── Histogram ─────────────────────────────

HistogramWidget::HistogramWidget(QWidget *parent) : QWidget(parent) { setMinimumHeight(80); }

void HistogramWidget::setStats(const NodeStats *s)
{
    m_has = s && s->hasValues && !s->hist.isEmpty();
    if (m_has)
        m_s = *s;
    update();
}

void HistogramWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF area(4, 4, width() - 8, height() - 22);
    if (!m_has) {
        p.setPen(palette::muted);
        p.drawText(rect(), Qt::AlignCenter, "No numeric values to plot");
        return;
    }
    const int peak = *std::max_element(m_s.hist.begin(), m_s.hist.end());
    const int n = m_s.hist.size();
    const qreal bw = area.width() / n;
    for (int i = 0; i < n; ++i) {
        const qreal h = peak > 0 ? area.height() * std::sqrt(double(m_s.hist[i]) / peak) : 0;   // sqrt keeps small bins visible
        QColor c = palette::teal;
        c.setAlphaF(0.85);
        p.fillRect(QRectF(area.left() + i * bw + 1, area.bottom() - h, bw - 2, h), c);
    }
    if (m_s.max > m_s.min) {
        const qreal x = area.left() + area.width() * (m_s.mean - m_s.min) / (m_s.max - m_s.min);
        p.setPen(QPen(palette::blue, 2));
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    p.setPen(palette::muted);
    QFont f = font();
    f.setPointSizeF(8);
    p.setFont(f);
    p.drawText(QRectF(4, height() - 18, width() / 3.0, 16), Qt::AlignLeft | Qt::AlignVCenter, g3(m_s.min));
    p.drawText(QRectF(width() / 3.0, height() - 18, width() / 3.0, 16), Qt::AlignCenter, QString("μ %1  σ %2").arg(g3(m_s.mean), g3(m_s.stdev)));
    p.drawText(QRectF(2 * width() / 3.0 - 4, height() - 18, width() / 3.0, 16), Qt::AlignRight | Qt::AlignVCenter, g3(m_s.max));
}

// ───────────────────────────── Training curve ─────────────────────────────

CurveWidget::CurveWidget(QWidget *parent) : QWidget(parent) { setMinimumHeight(100); }

void CurveWidget::setStats(const NodeStats *s)
{
    m_has = s && !s->loss.isEmpty();
    if (m_has)
        m_s = *s;
    update();
}

void CurveWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!m_has) {
        p.setPen(palette::muted);
        p.drawText(rect(), Qt::AlignCenter, "No training run yet");
        return;
    }
    const QRectF area(34, 6, width() - 40, height() - 32);
    double lo = 1e300, hi = -1e300;
    auto scan = [&](const QVector<double> &v) {
        for (double x : v)
            if (std::isfinite(x)) {
                lo = qMin(lo, x);
                hi = qMax(hi, x);
            }
    };
    bool haveLoss = false;
    for (double x : m_s.loss)
        haveLoss |= std::isfinite(x);
    const QVector<double> &main = haveLoss ? m_s.loss : m_s.metric;     // estimators without a loss: plot the metric
    scan(main);
    scan(m_s.valLoss);
    if (hi < lo) {
        lo = 0;
        hi = 1;
    }
    if (hi - lo < 1e-12)
        hi = lo + 1;
    const int n = qMax(main.size(), m_s.valLoss.size());
    auto line = [&](const QVector<double> &v, const QColor &c) {
        QPainterPath path;
        bool started = false;
        for (int i = 0; i < v.size(); ++i) {
            if (!std::isfinite(v[i]))
                continue;
            const QPointF pt(area.left() + area.width() * (n > 1 ? double(i) / (n - 1) : 0.5),
                             area.bottom() - area.height() * (v[i] - lo) / (hi - lo));
            started ? path.lineTo(pt) : path.moveTo(pt);
            started = true;
        }
        p.setPen(QPen(c, 2));
        p.drawPath(path);
    };
    p.setPen(QPen(palette::line, 1));
    p.drawRect(area);
    p.setPen(palette::muted);
    QFont f = font();
    f.setPointSizeF(8);
    p.setFont(f);
    p.drawText(QRectF(0, area.top() - 4, 32, 14), Qt::AlignRight, g3(hi));
    p.drawText(QRectF(0, area.bottom() - 10, 32, 14), Qt::AlignRight, g3(lo));
    line(main, haveLoss ? palette::blue : palette::teal);
    line(m_s.valLoss, palette::warn);                         // non-finite points are skipped
    QString legend = haveLoss ? QString("loss %1").arg(g3(m_s.loss.last()))
                              : QString("%1 %2").arg(m_s.metricName.isEmpty() ? "metric" : m_s.metricName, g3(m_s.metric.last()));
    double lastVal = qQNaN();
    for (double v : m_s.valLoss)
        if (std::isfinite(v))
            lastVal = v;
    if (std::isfinite(lastVal))
        legend += QString("   val %1").arg(g3(lastVal));
    if (haveLoss && !m_s.metric.isEmpty() && std::isfinite(m_s.metric.last()))
        legend += QString("   %1 %2").arg(m_s.metricName.isEmpty() ? "metric" : m_s.metricName, g3(m_s.metric.last()));
    p.setPen(palette::text);
    p.drawText(QRectF(34, height() - 22, width() - 40, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QString("epoch %1/%2   %3").arg(m_s.loss.size()).arg(m_s.epochs > 0 ? m_s.epochs : n).arg(legend));
}

// ───────────────────────────── Timeline ─────────────────────────────

namespace {
// Paints a share-of-total bar inside a table cell.
class BarDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        const double share = idx.data(Qt::UserRole + 1).toDouble();
        const double heat = idx.data(Qt::UserRole + 2).toDouble();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(opt.rect).adjusted(4, 5, -4, -5);
        p->setBrush(palette::line);
        p->setPen(Qt::NoPen);
        p->drawRoundedRect(r, 3, 3);
        p->setBrush(heatColor(heat));
        p->drawRoundedRect(QRectF(r.left(), r.top(), qMax(3.0, r.width() * share), r.height()), 3, 3);
        p->setPen(heat > 0.55 ? palette::bg : palette::text);       // keep the label readable on the bright end of the ramp
        QFont f = opt.font;
        f.setPointSizeF(8);
        p->setFont(f);
        p->drawText(r, Qt::AlignCenter, idx.data(Qt::DisplayRole).toString());
        p->restore();
    }
};
} // namespace

TimelinePanel::TimelinePanel(QWidget *parent) : QWidget(parent)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 6, 8, 6);
    m_summary = new QLabel;
    m_summary->setTextFormat(Qt::RichText);
    m_table = new QTableWidget(0, 9);
    m_table->setHorizontalHeaderLabels({"#", "Brick", "Output", "Time", "Σ", "Share", "Mean", "Std", "Range"});
    m_table->verticalHeader()->hide();
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setShowGrid(false);
    m_table->setItemDelegateForColumn(5, new BarDelegate(m_table));
    auto *h = m_table->horizontalHeader();
    h->setSectionResizeMode(QHeaderView::ResizeToContents);
    h->setSectionResizeMode(1, QHeaderView::Stretch);
    h->setSectionResizeMode(5, QHeaderView::Fixed);
    m_table->setColumnWidth(5, 130);
    l->addWidget(m_summary);
    l->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) {
        emit nodeActivated(m_table->item(row, 0)->data(Qt::UserRole).toInt());
    });
    clear();
}

void TimelinePanel::clear()
{
    m_table->setRowCount(0);
    m_summary->setText("<span style='color:#9AA4B6'>Run a pipeline to see the time of every step and how the data changes along the way.</span>");
}

void TimelinePanel::refresh(const Graph &g, const QMap<int, NodeStats> &stats, double computeMs, double wallMs, const CacheInfo &cache)
{
    QVector<int> ids;
    for (int id : g.topoOrder())
        if (stats.contains(id) && stats[id].done && g.node(id))
            ids << id;
    double sum = 0, maxMs = 0;
    for (int id : ids) {
        sum += stats[id].cost();
        maxMs = qMax(maxMs, stats[id].cost());
    }
    m_table->setRowCount(ids.size());
    double cum = 0;
    int slowest = -1;
    for (int r = 0; r < ids.size(); ++r) {
        const int id = ids[r];
        const NodeStats &s = stats[id];
        cum += s.cost();
        if (slowest < 0 || s.cost() > stats[slowest].cost())
            slowest = id;
        auto cell = [&](int c, const QString &t, Qt::Alignment a = Qt::AlignLeft | Qt::AlignVCenter) {
            auto *it = new QTableWidgetItem(t);
            it->setTextAlignment(a);
            m_table->setItem(r, c, it);
            return it;
        };
        const Qt::Alignment right = Qt::AlignRight | Qt::AlignVCenter;
        cell(0, QString::number(r + 1))->setData(Qt::UserRole, id);
        QPixmap dot(10, 10);
        dot.fill(Qt::transparent);
        {
            QPainter p(&dot);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(categoryColor(g.node(id)->brick.category));
            p.setPen(Qt::NoPen);
            p.drawEllipse(0, 0, 10, 10);
        }
        cell(1, g.node(id)->title)->setIcon(QIcon(dot));
        cell(2, s.shape.isEmpty() ? s.type : s.shape + (s.dtype.isEmpty() ? "" : "  " + s.dtype));
        if (s.params > 0)
            m_table->item(r, 2)->setText(m_table->item(r, 2)->text() + QString("  · %1 params").arg(formatCount(s.params)));
        auto *timeCell = cell(3, (s.cached ? "⚡ " : "") + formatMs(s.cost()), right);
        if (s.cached) {
            timeCell->setForeground(QColor(0xF2, 0xD1, 0x4A));
            timeCell->setToolTip(QString("Reused from the cache. Computing it originally took %1; this run spent %2.")
                                     .arg(formatMs(s.origMs), formatMs(s.ms)));
        }
        cell(4, formatMs(cum), right);
        const double share = sum > 0 ? s.cost() / sum : 0;
        auto *bar = cell(5, QString("%1%").arg(qRound(100 * share)));
        bar->setData(Qt::UserRole + 1, share);
        bar->setData(Qt::UserRole + 2, maxMs > 0 ? s.cost() / maxMs : 0);
        if (s.hasValues) {
            cell(6, g3(s.mean), right);
            cell(7, g3(s.stdev), right);
            cell(8, QString("[%1, %2]").arg(g3(s.min), g3(s.max)), right);
        } else {
            for (int c = 6; c < 9; ++c)
                cell(c, "", right);
        }
        if (s.nan + s.inf > 0)
            for (int c = 0; c < 9; ++c)
                if (auto *it = m_table->item(r, c))
                    it->setForeground(palette::danger);
    }
    QString text = QString("<b>Σ cost %1</b>").arg(formatMs(sum));
    if (cache.hits > 0)
        text += QString(" &nbsp;·&nbsp; this run %1 &nbsp;·&nbsp; <span style='color:#F2D14A'>⚡ %2 of %3 reused, saved %4</span>")
                    .arg(formatMs(computeMs)).arg(cache.hits).arg(cache.hits + cache.misses).arg(formatMs(cache.savedMs));
    if (wallMs > 0)
        text += QString(" &nbsp;·&nbsp; wall clock %1").arg(formatMs(wallMs));
    text += QString(" &nbsp;·&nbsp; %1 steps").arg(ids.size());
    if (slowest > 0 && sum > 0)
        text += QString(" &nbsp;·&nbsp; slowest: <b>%1</b> %2%").arg(g.node(slowest)->title.toHtmlEscaped()).arg(qRound(100 * stats[slowest].cost() / sum));
    m_summary->setText(text);
}

} // namespace loom

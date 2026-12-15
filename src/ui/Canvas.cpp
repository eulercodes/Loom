#include "Canvas.h"
#include "Theme.h"
#include <QApplication>
#include <QDragEnterEvent>
#include <QGraphicsSceneContextMenuEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPathStroker>
#include <QStyleOptionGraphicsItem>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace loom {

static QString fmtMs(double ms)
{
    return ms < 1000 ? QString("%1 ms").arg(ms, 0, 'f', ms < 10 ? 2 : 0) : QString("%1 s").arg(ms / 1000, 0, 'f', 2);
}

// ───────────────────────────── NodeItem ─────────────────────────────

NodeItem::NodeItem(int id, const BrickSpec &spec, const QString &title)
    : m_id(id), m_title(title), m_color(categoryColor(spec.category))
{
    m_sub = spec.package == "loom" ? spec.category : spec.module;
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setAcceptHoverEvents(true);
    setToolTip(QString("%1\n%2\n\n%3").arg(spec.id, spec.category, spec.doc));
    setZValue(2);
}

void NodeItem::setStats(const NodeStats &s)
{
    m_badge = QString(s.cached ? "⚡ " : "") + (s.shape.isEmpty() ? s.type : s.shape) + "  ·  " + fmtMs(s.cost());
    setToolTip(toolTip().section("\n\nRan:", 0, 0).section("\n\nReused:", 0, 0) +
               (s.cached ? QString("\n\nReused from the cache (computing it took %1): %2 %3").arg(fmtMs(s.origMs), s.type, s.shape)
                         : QString("\n\nRan: %1 → %2 %3, %4").arg(fmtMs(s.ms), s.type, s.shape,
                                                                s.bytes >= 0 ? QString("%1 KB").arg(s.bytes / 1024) : "size n/a")));
}

void NodeItem::setError(const QString &message)
{
    m_state = Failed;
    m_badge = "failed: " + message.left(60);
    setToolTip(toolTip().section("\n\nRan:", 0, 0).section("\n\nError:", 0, 0) + "\n\nError: " + message);
    update();
}

void NodeItem::reset()
{
    m_state = Idle;
    m_heat = 0;
    m_badge.clear();
    m_progress.clear();
    m_flagged = false;
    update();
}

void NodeItem::tick(qreal dt)
{
    if (m_state == Running) {
        m_pulse += dt * 4.0;
        update();
    }
}

bool NodeItem::hitOutPort(const QPointF &scenePos) const
{
    return QLineF(scenePos, outPort()).length() <= PORT + 6;
}

QPainterPath NodeItem::shape() const
{
    QPainterPath p;
    p.addRoundedRect(QRectF(0, 0, W, H), 10, 10);
    p.addEllipse(QPointF(W, H / 2), PORT + 6, PORT + 6);
    return p;
}

QVariant NodeItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemPositionHasChanged)
        emit moved();
    return QGraphicsObject::itemChange(change, value);
}

void NodeItem::paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *)
{
    p->setRenderHint(QPainter::Antialiasing);
    const QRectF r(0, 0, W, H);

    if (m_state == Running) {
        QColor g = palette::teal;
        g.setAlphaF(0.25 + 0.2 * std::sin(m_pulse));
        p->setPen(QPen(g, 8));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(r.adjusted(-2, -2, 2, 2), 12, 12);
    }

    QPainterPath body;
    body.addRoundedRect(r, 10, 10);
    p->fillPath(body, palette::raised);

    p->save();
    p->setClipPath(body);
    QColor hc = m_color;
    hc.setAlphaF(0.92);
    p->fillRect(QRectF(0, 0, W, 26), hc);
    if (m_heat > 0.01) {                         // runtime share as a bar along the bottom edge
        p->fillRect(QRectF(0, H - 5, W * qMax(0.04, m_heat), 5), heatColor(m_heat));
    }
    p->restore();

    QColor border = palette::line;
    qreal bw = 1.2;
    if (isSelected())            { border = palette::blue;   bw = 2; }
    if (m_state == Failed)       { border = palette::danger; bw = 2; }
    else if (m_state == Done && !isSelected()) border = m_color.darker(150);
    p->setPen(QPen(border, bw));
    p->setBrush(Qt::NoBrush);
    p->drawPath(body);

    QFont f = p->font();
    f.setPointSizeF(9.5);
    f.setBold(true);
    p->setFont(f);
    p->setPen(palette::bg);
    p->drawText(QRectF(10, 0, W - 34, 26), Qt::AlignVCenter,
                QFontMetrics(f).elidedText(m_title, Qt::ElideRight, int(W - 34)));

    f.setBold(false);
    f.setPointSizeF(8);
    p->setFont(f);
    p->setPen(palette::muted);
    p->drawText(QRectF(10, 31, W - 20, 16), Qt::AlignVCenter,
                QFontMetrics(f).elidedText(m_sub, Qt::ElideMiddle, int(W - 20)));
    p->setPen(m_state == Failed ? palette::danger : palette::text);
    p->drawText(QRectF(10, 49, W - 20, 16), Qt::AlignVCenter,
                m_state == Running ? (m_progress.isEmpty() ? QStringLiteral("running…") : m_progress) : m_badge);

    if (m_noCache) {                                  // this brick never reuses a cached result
        p->setPen(palette::bg);
        QFont nf = p->font();
        nf.setPointSizeF(10);
        nf.setBold(true);
        p->setFont(nf);
        p->drawText(QRectF(W - 40, 0, 18, 26), Qt::AlignCenter, QStringLiteral("↻"));
    }
    if (m_flagged) {
        p->setBrush(palette::warn);
        p->setPen(Qt::NoPen);
        p->drawEllipse(QPointF(W - 13, 13), 5, 5);
    }

    p->setPen(QPen(palette::bg, 2));
    p->setBrush(m_color);
    p->drawEllipse(QPointF(0, H / 2), PORT, PORT);
    p->setBrush(palette::teal);
    p->drawEllipse(QPointF(W, H / 2), PORT, PORT);
}

// ───────────────────────────── EdgeItem ─────────────────────────────

EdgeItem::EdgeItem(int edgeId, NodeItem *from, NodeItem *to, int slot)
    : m_id(edgeId), m_from(from), m_to(to), m_slot(slot)
{
    setFlag(ItemIsSelectable);
    setZValue(1);
    adjust();
}

void EdgeItem::adjust()
{
    prepareGeometryChange();
    const QPointF a = m_from->outPort(), b = m_to->inPort();
    const qreal dx = qMax<qreal>(60, std::abs(b.x() - a.x()) * 0.5);
    QPainterPath p(a);
    p.cubicTo(a + QPointF(dx, 0), b - QPointF(dx, 0), b);
    setPath(p);
}

void EdgeItem::tick(qreal dt)
{
    if (m_flow > 0) {
        m_phase += dt * 0.8;
        m_flow = qMax<qreal>(0, m_flow - dt * 0.7);
        update();
    }
}

QPainterPath EdgeItem::shape() const
{
    QPainterPathStroker s;
    s.setWidth(14);
    return s.createStroke(path());
}

void EdgeItem::paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *)
{
    p->setRenderHint(QPainter::Antialiasing);
    QColor c = isSelected() ? palette::blue : palette::muted;
    c.setAlphaF(isSelected() ? 1.0 : 0.55);
    if (m_flow > 0) {
        c = palette::teal;
        c.setAlphaF(0.4 + 0.6 * qMin<qreal>(1, m_flow));
    }
    p->setPen(QPen(c, m_flow > 0 ? 2.6 : 1.8));
    p->setBrush(Qt::NoBrush);
    p->drawPath(path());

    const QPointF end = path().pointAtPercent(1.0);
    const qreal ang = path().angleAtPercent(1.0) * M_PI / 180.0;
    QPolygonF arrow;
    arrow << end << end - QPointF(std::cos(ang - 0.4), -std::sin(ang - 0.4)) * 9
          << end - QPointF(std::cos(ang + 0.4), -std::sin(ang + 0.4)) * 9;
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    p->drawPolygon(arrow);

    if (m_flow > 0) {                             // particles carrying data downstream
        for (int k = 0; k < 4; ++k) {
            qreal t = std::fmod(m_phase + k * 0.25, 1.0);
            const QPointF pt = path().pointAtPercent(t);
            QColor g = palette::teal;
            g.setAlphaF(0.25 * qMin<qreal>(1, m_flow * 2));
            p->setBrush(g);
            p->drawEllipse(pt, 8, 8);
            p->setBrush(QColor(255, 255, 255, int(255 * qMin<qreal>(1, m_flow * 2))));
            p->drawEllipse(pt, 3.2, 3.2);
        }
    }

    QString tag = m_slot >= 0 ? QString("[%1]").arg(m_slot) : (m_slot == -2 ? "object" : "");
    if (m_order > 0)
        tag = QString("arg %1 %2").arg(m_order).arg(tag).trimmed();
    const QString text = (m_label + (m_label.isEmpty() || tag.isEmpty() ? "" : "  ") + tag).trimmed();
    if (!text.isEmpty()) {
        QFont f = p->font();
        f.setPointSizeF(7.5);
        p->setFont(f);
        const QPointF mid = path().pointAtPercent(0.5);
        const QRectF tr(mid.x() - QFontMetrics(f).horizontalAdvance(text) / 2.0 - 6, mid.y() - 9,
                        QFontMetrics(f).horizontalAdvance(text) + 12, 18);
        p->setBrush(palette::bg);
        p->setPen(QPen(palette::line, 1));
        p->drawRoundedRect(tr, 8, 8);
        p->setPen(palette::text);
        p->drawText(tr, Qt::AlignCenter, text);
    }
}

// ───────────────────────────── CanvasScene ─────────────────────────────

CanvasScene::CanvasScene(Graph *graph, QObject *parent) : QGraphicsScene(parent), m_graph(graph)
{
    setSceneRect(-4000, -3000, 8000, 6000);
    connect(this, &QGraphicsScene::selectionChanged, this, [this] {
        for (QGraphicsItem *it : selectedItems())
            if (auto *n = dynamic_cast<NodeItem *>(it)) {
                emit nodeSelected(n->nodeId());
                return;
            }
        emit nodeSelected(0);
    });
    connect(&m_anim, &QTimer::timeout, this, [this] {
        const qreal dt = qMin<qreal>(0.05, m_clock.restart() / 1000.0);
        for (NodeItem *n : std::as_const(m_nodes)) n->tick(dt);
        for (EdgeItem *e : std::as_const(m_edges)) e->tick(dt);
    });
    m_clock.start();
    m_anim.start(16);
}

NodeItem *CanvasScene::createNodeItem(const Node &n)
{
    auto *item = new NodeItem(n.id, n.brick, n.title);
    item->setPos(n.pos);
    item->setNoCache(n.noCache);
    if (n.brick.package == "onnx") {
        const qint64 params = qint64(n.info["params"].toDouble());
        item->setSubtitle(params > 0 ? QString("ONNX · %1 params").arg(params) : QString("ONNX · %1").arg(n.brick.name));
    }
    addItem(item);
    m_nodes.insert(n.id, item);
    connect(item, &NodeItem::moved, this, [this, item] {
        if (Node *gn = m_graph->node(item->nodeId()))
            gn->pos = item->pos();
        for (EdgeItem *e : edgesOf(item->nodeId()))
            e->adjust();
    });
    return item;
}

EdgeItem *CanvasScene::createEdgeItem(const Edge &e)
{
    auto *item = new EdgeItem(e.id, m_nodes.value(e.from), m_nodes.value(e.to), e.slot);
    addItem(item);
    m_edges.push_back(item);
    refreshOrders();
    return item;
}

void CanvasScene::refreshOrders()
{
    for (EdgeItem *ei : std::as_const(m_edges))
        ei->setOrder(0);
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        const auto ins = m_graph->inputsOf(it.key());
        if (ins.size() < 2)
            continue;
        int k = 1;
        for (const Edge &e : ins)
            if (EdgeItem *ei = edgeItemById(e.id))
                ei->setOrder(k++);
    }
}

int CanvasScene::addBrick(const BrickSpec &spec, const QPointF &pos)
{
    const int id = m_graph->addNode(spec, pos);
    createNodeItem(*m_graph->node(id))->setSelected(true);
    emit graphEdited("Add brick");
    return id;
}

void CanvasScene::rebuild()
{
    clearSelection();
    clear();
    m_nodes.clear();
    m_edges.clear();
    m_temp = nullptr;
    for (const Node &n : m_graph->nodes())
        createNodeItem(n);
    for (const Edge &e : m_graph->edges())
        if (m_nodes.contains(e.from) && m_nodes.contains(e.to))
            createEdgeItem(e);
}

QList<EdgeItem *> CanvasScene::edgesBetween(int from, int to) const
{
    QList<EdgeItem *> r;
    for (EdgeItem *e : m_edges)
        if (e->from()->nodeId() == from && e->to()->nodeId() == to)
            r << e;
    return r;
}

EdgeItem *CanvasScene::edgeItemById(int id) const
{
    for (EdgeItem *e : m_edges)
        if (e->edgeId() == id)
            return e;
    return nullptr;
}

void CanvasScene::syncSlots()
{
    for (EdgeItem *e : std::as_const(m_edges))
        if (Edge *ge = m_graph->edgeById(e->edgeId()))
            e->setSlot(ge->slot);
}

QList<EdgeItem *> CanvasScene::edgesOf(int id) const
{
    QList<EdgeItem *> r;
    for (EdgeItem *e : m_edges)
        if (e->from()->nodeId() == id || e->to()->nodeId() == id)
            r << e;
    return r;
}

void CanvasScene::resetVisuals()
{
    for (NodeItem *n : std::as_const(m_nodes)) n->reset();
    for (EdgeItem *e : std::as_const(m_edges)) e->reset();
}

void CanvasScene::deleteSelection()
{
    bool changed = false;
    for (QGraphicsItem *it : selectedItems()) {
        if (auto *e = dynamic_cast<EdgeItem *>(it)) {
            m_graph->removeEdge(e->edgeId());
            changed = true;
        }
    }
    for (QGraphicsItem *it : selectedItems()) {
        if (auto *n = dynamic_cast<NodeItem *>(it)) {
            m_graph->removeNode(n->nodeId());
            changed = true;
        }
    }
    if (changed) {
        rebuild();
        emit graphEdited("Delete");
    }
}

void CanvasScene::drawBackground(QPainter *p, const QRectF &r)
{
    p->fillRect(r, palette::bg);
    p->setPen(QPen(QColor(0x25, 0x29, 0x36), 1.6));
    const int step = 28;
    const qreal x0 = std::floor(r.left() / step) * step, y0 = std::floor(r.top() / step) * step;
    QVector<QPointF> pts;
    for (qreal x = x0; x < r.right(); x += step)
        for (qreal y = y0; y < r.bottom(); y += step)
            pts << QPointF(x, y);
    p->drawPoints(pts.constData(), pts.size());
}

void CanvasScene::mousePressEvent(QGraphicsSceneMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) {
        for (QGraphicsItem *it : items(e->scenePos())) {
            auto *n = dynamic_cast<NodeItem *>(it);
            if (n && n->hitOutPort(e->scenePos())) {
                m_dragFrom = n;
                m_temp = addPath(QPainterPath(), QPen(palette::teal, 2, Qt::DashLine));
                m_temp->setZValue(5);
                e->accept();
                return;
            }
        }
    }
    QGraphicsScene::mousePressEvent(e);
    m_pressPos.clear();                           // remember where the selected bricks started
    for (QGraphicsItem *it : selectedItems())
        if (auto *n = dynamic_cast<NodeItem *>(it))
            m_pressPos[n->nodeId()] = n->pos();
}

void CanvasScene::mouseMoveEvent(QGraphicsSceneMouseEvent *e)
{
    if (m_dragFrom && m_temp) {
        const QPointF a = m_dragFrom->outPort(), b = e->scenePos();
        const qreal dx = qMax<qreal>(60, std::abs(b.x() - a.x()) * 0.5);
        QPainterPath p(a);
        p.cubicTo(a + QPointF(dx, 0), b - QPointF(dx, 0), b);
        m_temp->setPath(p);
        return;
    }
    QGraphicsScene::mouseMoveEvent(e);
}

void CanvasScene::mouseReleaseEvent(QGraphicsSceneMouseEvent *e)
{
    if (m_dragFrom) {
        NodeItem *target = nullptr;
        for (QGraphicsItem *it : items(e->scenePos()))
            if ((target = dynamic_cast<NodeItem *>(it)))
                break;
        removeItem(m_temp);
        delete m_temp;
        m_temp = nullptr;
        if (target && target != m_dragFrom) {
            if (m_graph->addEdge(m_dragFrom->nodeId(), target->nodeId())) {
                createEdgeItem(m_graph->edges().last());
                syncSlots();
                emit graphEdited("Connect bricks");
            }
        }
        m_dragFrom = nullptr;
        return;
    }
    QGraphicsScene::mouseReleaseEvent(e);
    bool moved = false;
    for (auto it = m_pressPos.begin(); it != m_pressPos.end(); ++it)
        if (NodeItem *n = m_nodes.value(it.key()))
            moved |= QLineF(it.value(), n->pos()).length() > 0.5;
    m_pressPos.clear();
    if (moved)
        emit nodesMoved();
}

QVector<int> CanvasScene::selectedNodeIds() const
{
    QVector<int> ids;
    for (QGraphicsItem *it : selectedItems())
        if (auto *n = dynamic_cast<NodeItem *>(it))
            ids << n->nodeId();
    std::sort(ids.begin(), ids.end());
    return ids;
}

void CanvasScene::selectAllNodes()
{
    for (NodeItem *n : std::as_const(m_nodes))
        n->setSelected(true);
}

void CanvasScene::contextMenuEvent(QGraphicsSceneContextMenuEvent *e)
{
    QGraphicsItem *hit = itemAt(e->scenePos(), QTransform());
    QMenu menu;
    if (auto *ed = dynamic_cast<EdgeItem *>(hit)) {
        Edge *ge = m_graph->edgeById(ed->edgeId());
        if (!ge)
            return;
        auto setSlot = [this, ed, ge](int s) {
            ge->slot = s;
            ed->setSlot(s);
            emit graphEdited("Change connection");
        };
        menu.addSection("What this edge carries");
        menu.addAction("Whole output", [=] { setSlot(-1); });
        for (int i = 0; i < 4; ++i)
            menu.addAction(QString("Item [%1] of a tuple/list (e.g. train_test_split)").arg(i), [=] { setSlot(i); });
        menu.addAction("Item [n]…", [=] {
            bool ok = false;
            const int n = QInputDialog::getInt(nullptr, "Output item", "Index:", qMax(0, ge->slot), 0, 99, 1, &ok);
            if (ok) setSlot(n);
        });
        menu.addAction("Object itself (fitted object, or a function / model instance)", [=] { setSlot(-2); });
        menu.addSeparator();
        menu.addAction("Disconnect", [=] {
            m_graph->removeEdge(ed->edgeId());
            rebuild();
            emit graphEdited("Disconnect");
        });
    } else if (auto *nd = dynamic_cast<NodeItem *>(hit)) {
        nd->setSelected(true);
        auto *nc = menu.addAction("Always re-run this brick");
        nc->setCheckable(true);
        nc->setChecked(m_graph->node(nd->nodeId())->noCache);
        nc->setToolTip("Never reuse this brick's cached result. Use it for bricks with side effects or randomness.");
        connect(nc, &QAction::toggled, this, [this, nd](bool on) {
            Node *gn = m_graph->node(nd->nodeId());
            gn->noCache = on;
            nd->setNoCache(on);
            emit graphEdited(on ? "Always re-run " + gn->title : "Reuse cache for " + gn->title);
        });
        menu.addAction("Rename…", [this, nd] {
            bool ok = false;
            Node *gn = m_graph->node(nd->nodeId());
            const QString t = QInputDialog::getText(nullptr, "Rename brick", "Name:", QLineEdit::Normal, gn->title, &ok);
            if (ok && !t.isEmpty()) {
                gn->title = t;
                nd->setTitle(t);
                emit graphEdited("Rename brick");
                emit nodeSelected(nd->nodeId());
            }
        });
        menu.addAction("Delete", [this] { deleteSelection(); });
    } else {
        return;
    }
    menu.exec(e->screenPos());
}

// ───────────────────────────── CanvasView ─────────────────────────────

CanvasView::CanvasView(CanvasScene *scene, QWidget *parent) : QGraphicsView(scene, parent)
{
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    setDragMode(RubberBandDrag);
    setTransformationAnchor(AnchorUnderMouse);
    setViewportUpdateMode(SmartViewportUpdate);
    setAcceptDrops(true);
    setFrameShape(NoFrame);
}

void CanvasView::fitAll()
{
    const QRectF r = scene()->itemsBoundingRect();
    if (r.isEmpty())
        return;
    fitInView(r.adjusted(-70, -70, 70, 70), Qt::KeepAspectRatio);
    if (transform().m11() > 1.1)
        setTransform(QTransform::fromScale(1.1, 1.1));
}

void CanvasView::showStart(qreal scale)
{
    const QRectF r = scene()->itemsBoundingRect();
    if (r.isEmpty())
        return;
    setTransform(QTransform::fromScale(scale, scale));
    centerOn(QPointF(r.left() + viewport()->width() / (2 * scale) - 80, r.center().y()));
}

void CanvasView::wheelEvent(QWheelEvent *e)
{
    const qreal f = std::pow(1.0015, e->angleDelta().y());
    const qreal s = transform().m11() * f;
    if (s > 0.2 && s < 2.5)
        scale(f, f);
}

void CanvasView::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasFormat("application/x-loom-brick"))
        e->acceptProposedAction();
}
void CanvasView::dragMoveEvent(QDragMoveEvent *e)
{
    if (e->mimeData()->hasFormat("application/x-loom-brick"))
        e->acceptProposedAction();
}
void CanvasView::dropEvent(QDropEvent *e)
{
    const QByteArray id = e->mimeData()->data("application/x-loom-brick");
    if (id.isEmpty())
        return;
    emit brickDropped(QString::fromUtf8(id), mapToScene(e->position().toPoint()) - QPointF(NodeItem::W / 2, NodeItem::H / 2));
    e->acceptProposedAction();
}

void CanvasView::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        static_cast<CanvasScene *>(scene())->deleteSelection();
        return;
    }
    QGraphicsView::keyPressEvent(e);
}

void CanvasView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::MiddleButton) {            // middle-drag pans
        setDragMode(ScrollHandDrag);
        QMouseEvent fake(e->type(), e->position(), e->globalPosition(), Qt::LeftButton, Qt::LeftButton, e->modifiers());
        QGraphicsView::mousePressEvent(&fake);
        return;
    }
    QGraphicsView::mousePressEvent(e);
}

void CanvasView::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::MiddleButton) {
        QMouseEvent fake(e->type(), e->position(), e->globalPosition(), Qt::LeftButton, Qt::NoButton, e->modifiers());
        QGraphicsView::mouseReleaseEvent(&fake);
        setDragMode(RubberBandDrag);
        return;
    }
    QGraphicsView::mouseReleaseEvent(e);
}

} // namespace loom

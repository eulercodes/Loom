#pragma once
#include "core/Graph.h"
#include "core/RunSession.h"
#include <QElapsedTimer>
#include <QGraphicsObject>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QTimer>

namespace loom {

class CanvasScene;

class NodeItem : public QGraphicsObject {
    Q_OBJECT
public:
    enum State { Idle, Running, Done, Failed };
    static constexpr qreal W = 196, H = 76, PORT = 7;

    NodeItem(int id, const BrickSpec &spec, const QString &title);
    int nodeId() const { return m_id; }
    void setTitle(const QString &t) { m_title = t; update(); }
    void setState(State s) { m_state = s; update(); }
    void setStats(const NodeStats &s);
    void setHeat(qreal h) { m_heat = h; update(); }
    void setProgress(const QString &t) { m_progress = t; update(); }
    void setNoCache(bool on) { m_noCache = on; update(); }
    void setSubtitle(const QString &t) { m_sub = t; update(); }
    void setFlagged(bool f) { m_flagged = f; update(); }
    void setError(const QString &message);          // failed state with the message in the tooltip
    void reset();
    void tick(qreal dt);
    QPointF inPort() const { return mapToScene(0, H / 2); }
    QPointF outPort() const { return mapToScene(W, H / 2); }
    bool hitOutPort(const QPointF &scenePos) const;

    QRectF boundingRect() const override { return {-14, -14, W + 28, H + 28}; }
    QPainterPath shape() const override;
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override;

signals:
    void moved();
protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;
private:
    int m_id;
    QString m_title, m_sub, m_badge, m_progress;
    QColor m_color;
    State m_state = Idle;
    qreal m_heat = 0, m_pulse = 0;
    bool m_flagged = false, m_noCache = false;
};

class EdgeItem : public QGraphicsPathItem {
public:
    EdgeItem(int edgeId, NodeItem *from, NodeItem *to, int slot);
    int edgeId() const { return m_id; }
    NodeItem *from() const { return m_from; }
    NodeItem *to() const { return m_to; }
    int slot() const { return m_slot; }
    void setSlot(int s) { m_slot = s; update(); }
    void setLabel(const QString &l) { m_label = l; update(); }
    void setOrder(int o) { m_order = o; update(); }
    void pulse() { m_flow = 1.0; }
    void reset() { m_flow = 0; m_label.clear(); update(); }
    void adjust();
    void tick(qreal dt);
    QPainterPath shape() const override;
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override;
private:
    int m_id;
    NodeItem *m_from, *m_to;
    int m_slot, m_order = 0;
    qreal m_flow = 0, m_phase = 0;
    QString m_label;
};

class CanvasScene : public QGraphicsScene {
    Q_OBJECT
public:
    explicit CanvasScene(Graph *graph, QObject *parent = nullptr);

    int addBrick(const BrickSpec &spec, const QPointF &pos);
    void rebuild();                              // recreate items from the graph
    NodeItem *nodeItem(int id) const { return m_nodes.value(id); }
    QList<EdgeItem *> edgesBetween(int from, int to) const;
    EdgeItem *edgeItemById(int id) const;
    QList<EdgeItem *> edgesOf(int id) const;
    void resetVisuals();
    void deleteSelection();
    QVector<int> selectedNodeIds() const;
    void selectAllNodes();

signals:
    void nodeSelected(int id);                   // 0 when none
    void graphEdited(const QString &what);       // `what` becomes the undo label
    void nodesMoved();

protected:
    void drawBackground(QPainter *p, const QRectF &r) override;
    void mousePressEvent(QGraphicsSceneMouseEvent *e) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *e) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *e) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent *e) override;

private:
    NodeItem *createNodeItem(const Node &n);
    EdgeItem *createEdgeItem(const Edge &e);
    void refreshOrders();
    void syncSlots();

    Graph *m_graph;
    QMap<int, NodeItem *> m_nodes;
    QList<EdgeItem *> m_edges;
    QMap<int, QPointF> m_pressPos;               // positions at mouse press, to detect a finished move
    NodeItem *m_dragFrom = nullptr;
    QGraphicsPathItem *m_temp = nullptr;
    QTimer m_anim;
    QElapsedTimer m_clock;
};

class CanvasView : public QGraphicsView {
    Q_OBJECT
public:
    explicit CanvasView(CanvasScene *scene, QWidget *parent = nullptr);
    void fitAll();
    void showStart(qreal scale = 0.6);          // big graphs: readable zoom at the first brick
signals:
    void brickDropped(const QString &brickId, const QPointF &scenePos);
protected:
    void wheelEvent(QWheelEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
};

} // namespace loom

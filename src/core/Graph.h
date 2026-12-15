#pragma once
#include "Brick.h"
#include <QHash>
#include <QPointF>
#include <QVariantMap>

namespace loom {

struct Node {
    int id = 0;
    BrickSpec brick;
    QString title;
    QPointF pos;
    QMap<QString, QString> params;   // only values the user set; Python literals
    bool noCache = false;            // "Always re-run": never reuse this brick's result from the cache
    QJsonObject info;                // read-only facts: ONNX weights, parameter counts, output shapes
};

struct Edge {
    int id = 0;      // stable identity; not serialised
    int from = 0;
    int to = 0;
    int slot = -1;   // -1: whole output; >=0: index into tuple/list output; -2: fitted object
};

// Plain data model of a pipeline. The canvas edits it; runner/analyzer read it.
class Graph {
public:
    int addNode(const BrickSpec &b, const QPointF &pos);
    void removeNode(int id);
    // Returns the new edge id, or 0 for self loops and cycles. A second edge between the same two
    // bricks gets the next output slot (the first one becomes slot 0), e.g. load_iris -> X, y.
    int addEdge(int from, int to);
    void removeEdge(int edgeId);
    Edge *edgeById(int id);

    const QMap<int, Node> &nodes() const { return m_nodes; }
    QMap<int, Node> &nodes() { return m_nodes; }
    const QVector<Edge> &edges() const { return m_edges; }
    QVector<Edge> &edges() { return m_edges; }
    Node *node(int id);
    const Node *node(int id) const;

    QVector<Edge> inputsOf(int id) const;
    QVector<Edge> outputsOf(int id) const;
    QVector<int> topoOrder(bool *ok = nullptr) const;
    bool reaches(int from, int to) const;        // is `to` downstream of `from`?
    void clear();

    QString customCode;              // user's own functions/classes, run as module `loom_custom`
    QJsonObject meta;                // {"model": {...}} when this graph is a model view (ONNX)
    bool isModelView() const { return meta.contains("model"); }

    // Copy/paste: the selected nodes and the edges between them.
    QJsonObject subgraph(const QVector<int> &ids) const;
    QVector<int> paste(const QJsonObject &sub, QPointF offset);       // adds copies with fresh ids; returns them

    // Layered left-to-right layout (longest-path columns, barycentre ordering). Keeps the overall centre.
    // Returns false for cyclic graphs, which are left alone.
    bool autoLayout(double columnGap = 250, double rowGap = 110);

    QJsonObject toJson() const;
    static Graph fromJson(const QJsonObject &o);
    QString toPython() const;                    // readable script mirroring runner.py

private:
    static Node nodeFromJson(const QJsonObject &no);
    QMap<int, Node> m_nodes;
    QVector<Edge> m_edges;
    int m_nextId = 1;
    int m_nextEdgeId = 1;
};

} // namespace loom

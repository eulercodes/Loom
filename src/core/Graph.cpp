#include "Graph.h"
#include <QHash>
#include <QRectF>
#include <QSet>
#include <algorithm>

namespace loom {

int Graph::addNode(const BrickSpec &b, const QPointF &pos)
{
    Node n;
    n.id = m_nextId++;
    n.brick = b;
    n.title = b.name;
    n.pos = pos;
    m_nodes.insert(n.id, n);
    return n.id;
}

void Graph::removeNode(int id)
{
    m_nodes.remove(id);
    m_edges.erase(std::remove_if(m_edges.begin(), m_edges.end(),
                                 [id](const Edge &e) { return e.from == id || e.to == id; }),
                  m_edges.end());
}

bool Graph::reaches(int from, int to) const
{
    QSet<int> seen;
    QVector<int> stack{from};
    while (!stack.isEmpty()) {
        const int cur = stack.takeLast();
        if (cur == to)
            return true;
        if (seen.contains(cur))
            continue;
        seen.insert(cur);
        for (const Edge &e : m_edges)
            if (e.from == cur)
                stack.push_back(e.to);
    }
    return false;
}

int Graph::addEdge(int from, int to)
{
    if (from == to || !m_nodes.contains(from) || !m_nodes.contains(to) || reaches(to, from))
        return 0;
    int slot = -1, count = 0, maxSlot = -1;
    Edge *only = nullptr;
    for (Edge &e : m_edges)
        if (e.from == from && e.to == to) {
            ++count;
            only = &e;
            maxSlot = qMax(maxSlot, e.slot);
        }
    if (count == 1 && only->slot == -1) {
        only->slot = 0;
        slot = 1;
    } else if (count > 0) {
        slot = maxSlot + 1;
    }
    Edge e;
    e.id = m_nextEdgeId++;
    e.from = from;
    e.to = to;
    e.slot = slot;
    m_edges.push_back(e);
    return e.id;
}

void Graph::removeEdge(int edgeId)
{
    m_edges.erase(std::remove_if(m_edges.begin(), m_edges.end(), [&](const Edge &e) { return e.id == edgeId; }),
                  m_edges.end());
}

Edge *Graph::edgeById(int id)
{
    for (Edge &e : m_edges)
        if (e.id == id)
            return &e;
    return nullptr;
}

Node *Graph::node(int id) { return m_nodes.contains(id) ? &m_nodes[id] : nullptr; }
const Node *Graph::node(int id) const
{
    auto it = m_nodes.constFind(id);
    return it == m_nodes.constEnd() ? nullptr : &it.value();
}

QVector<Edge> Graph::inputsOf(int id) const
{
    QVector<Edge> r;
    for (const Edge &e : m_edges)
        if (e.to == id)
            r.push_back(e);
    return r;
}

QVector<Edge> Graph::outputsOf(int id) const
{
    QVector<Edge> r;
    for (const Edge &e : m_edges)
        if (e.from == id)
            r.push_back(e);
    return r;
}

QVector<int> Graph::topoOrder(bool *ok) const
{
    QHash<int, int> indeg;
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it)
        indeg[it.key()] = 0;
    for (const Edge &e : m_edges)
        indeg[e.to]++;
    QVector<int> ready, order;
    for (auto it = indeg.begin(); it != indeg.end(); ++it)
        if (it.value() == 0)
            ready.push_back(it.key());
    std::sort(ready.begin(), ready.end());
    while (!ready.isEmpty()) {
        const int n = ready.takeFirst();
        order.push_back(n);
        for (const Edge &e : m_edges)
            if (e.from == n && --indeg[e.to] == 0)
                ready.push_back(e.to);
    }
    if (ok)
        *ok = order.size() == m_nodes.size();
    return order;
}

void Graph::clear()
{
    m_nodes.clear();
    m_edges.clear();
    m_nextId = 1;
    m_nextEdgeId = 1;
}

QJsonObject Graph::toJson() const
{
    QJsonArray ns, es;
    for (const Node &n : m_nodes) {
        QJsonObject ps;
        for (auto it = n.params.begin(); it != n.params.end(); ++it)
            ps[it.key()] = it.value();
        ns.append(QJsonObject{{"id", n.id}, {"target", n.brick.id}, {"kind", n.brick.kind},
                              {"title", n.title}, {"category", n.brick.category},
                              {"package", n.brick.package}, {"x", n.pos.x()}, {"y", n.pos.y()},
                              {"params", ps}, {"brick", n.brick.toJson()}, {"info", n.info}});
        if (n.noCache)
            ns[ns.size() - 1] = [&] { QJsonObject o = ns.last().toObject(); o["cache"] = false; return o; }();
    }
    for (const Edge &e : m_edges) {
        QJsonObject eo{{"from", e.from}, {"to", e.to}};
        if (e.slot >= 0) eo["slot"] = e.slot;
        else if (e.slot == -2) eo["slot"] = "obj";
        else eo["slot"] = QJsonValue(QJsonValue::Null);
        es.append(eo);
    }
    QJsonObject o{{"format", "loom-graph"}, {"version", 1}, {"nodes", ns}, {"edges", es}};
    if (!customCode.isEmpty())
        o["custom_code"] = customCode;
    if (!meta.isEmpty())
        o["meta"] = meta;
    return o;
}

Node Graph::nodeFromJson(const QJsonObject &no)
{
    Node n;
    n.id = no["id"].toInt();
    n.brick = BrickSpec::fromJson(no["brick"].toObject());
    if (n.brick.id.isEmpty()) {          // graphs written by hand / the web viewer
        n.brick.id = no["target"].toString();
        n.brick.kind = no["kind"].toString("class");
        n.brick.category = no["category"].toString();
        n.brick.package = no["package"].toString();
        n.brick.name = n.brick.id.section('.', -1);
    }
    n.title = no["title"].toString(n.brick.name);
    n.pos = QPointF(no["x"].toDouble(), no["y"].toDouble());
    n.info = no["info"].toObject();
    n.noCache = no.contains("cache") && !no["cache"].toBool(true);
    const QJsonObject ps = no["params"].toObject();
    for (auto it = ps.begin(); it != ps.end(); ++it)
        n.params.insert(it.key(), it.value().toString());
    return n;
}

static int slotFromJson(const QJsonValue &v)
{
    return v.isString() ? -2 : (v.isNull() ? -1 : v.toInt(-1));
}

Graph Graph::fromJson(const QJsonObject &o)
{
    Graph g;
    int maxId = 0;
    for (const auto &v : o["nodes"].toArray()) {
        Node n = nodeFromJson(v.toObject());
        maxId = std::max(maxId, n.id);
        g.m_nodes.insert(n.id, n);
    }
    for (const auto &v : o["edges"].toArray()) {
        const QJsonObject eo = v.toObject();
        g.m_edges.push_back({g.m_nextEdgeId++, eo["from"].toInt(), eo["to"].toInt(), slotFromJson(eo["slot"])});
    }
    g.m_nextId = maxId + 1;
    g.customCode = o["custom_code"].toString();
    g.meta = o["meta"].toObject();
    return g;
}

QJsonObject Graph::subgraph(const QVector<int> &ids) const
{
    const QSet<int> keep(ids.begin(), ids.end());
    QJsonArray ns, es;
    for (const Node &n : m_nodes)
        if (keep.contains(n.id)) {
            QJsonObject ps;
            for (auto it = n.params.begin(); it != n.params.end(); ++it)
                ps[it.key()] = it.value();
            QJsonObject no{{"id", n.id}, {"target", n.brick.id}, {"kind", n.brick.kind}, {"title", n.title},
                           {"category", n.brick.category}, {"package", n.brick.package}, {"x", n.pos.x()},
                           {"y", n.pos.y()}, {"params", ps}, {"brick", n.brick.toJson()}, {"info", n.info}};
            if (n.noCache)
                no["cache"] = false;
            ns.append(no);
        }
    for (const Edge &e : m_edges)
        if (keep.contains(e.from) && keep.contains(e.to)) {
            QJsonObject eo{{"from", e.from}, {"to", e.to}};
            if (e.slot >= 0) eo["slot"] = e.slot;
            else if (e.slot == -2) eo["slot"] = "obj";
            else eo["slot"] = QJsonValue(QJsonValue::Null);
            es.append(eo);
        }
    return {{"format", "loom-clipboard"}, {"version", 1}, {"nodes", ns}, {"edges", es}};
}

QVector<int> Graph::paste(const QJsonObject &sub, QPointF offset)
{
    QHash<int, int> remap;
    QVector<int> created;
    for (const auto &v : sub["nodes"].toArray()) {
        Node n = nodeFromJson(v.toObject());
        const int oldId = n.id;
        n.id = m_nextId++;
        n.pos += offset;
        remap.insert(oldId, n.id);
        m_nodes.insert(n.id, n);
        created << n.id;
    }
    for (const auto &v : sub["edges"].toArray()) {
        const QJsonObject eo = v.toObject();
        if (!remap.contains(eo["from"].toInt()) || !remap.contains(eo["to"].toInt()))
            continue;
        m_edges.push_back({m_nextEdgeId++, remap[eo["from"].toInt()], remap[eo["to"].toInt()], slotFromJson(eo["slot"])});
    }
    return created;
}

bool Graph::autoLayout(double columnGap, double rowGap)
{
    bool ok = false;
    const QVector<int> order = topoOrder(&ok);
    if (!ok || m_nodes.isEmpty())
        return ok;
    QHash<int, int> depth;
    for (int id : order) {
        int d = 0;
        for (const Edge &e : m_edges)
            if (e.to == id)
                d = std::max(d, depth.value(e.from) + 1);
        depth[id] = d;
    }
    QMap<int, QVector<int>> cols;
    for (int id : order)
        cols[depth[id]].push_back(id);
    for (auto &c : cols)                                          // start from the current vertical order
        std::stable_sort(c.begin(), c.end(), [&](int a, int b) { return m_nodes[a].pos.y() < m_nodes[b].pos.y(); });
    QHash<int, double> row;                                       // barycentre ordering to reduce crossings
    for (int pass = 0; pass < 3; ++pass)
        for (auto it = cols.begin(); it != cols.end(); ++it) {
            QVector<int> &c = it.value();
            for (int k = 0; k < c.size(); ++k)
                row[c[k]] = k;
            if (it == cols.begin())
                continue;
            QHash<int, double> bary;
            for (int id : c) {
                double sum = 0;
                int n = 0;
                for (const Edge &e : m_edges)
                    if (e.to == id) {
                        sum += row.value(e.from);
                        ++n;
                    }
                bary[id] = n ? sum / n : row.value(id);
            }
            std::stable_sort(c.begin(), c.end(), [&](int a, int b) { return bary[a] < bary[b]; });
            for (int k = 0; k < c.size(); ++k)
                row[c[k]] = k;
        }
    QRectF before, after;
    bool first = true;
    QHash<int, QPointF> target;
    for (auto it = cols.begin(); it != cols.end(); ++it)
        for (int k = 0; k < it.value().size(); ++k) {
            const int id = it.value()[k];
            target[id] = QPointF(it.key() * columnGap, (k - (it.value().size() - 1) / 2.0) * rowGap);
            const QRectF b(m_nodes[id].pos, QSizeF(1, 1)), a(target[id], QSizeF(1, 1));
            before = first ? b : before.united(b);
            after = first ? a : after.united(a);
            first = false;
        }
    const QPointF shift = before.center() - after.center();      // do not make the graph jump across the canvas
    for (auto it = target.begin(); it != target.end(); ++it)
        m_nodes[it.key()].pos = it.value() + shift;
    return true;
}

QString Graph::toPython() const
{
    if (isModelView())
        return "# This is a model view (ONNX). Open the model file directly with onnxruntime to run it.\n";
    bool ok = false;
    const QVector<int> order = topoOrder(&ok);
    QStringList imports, body;
    imports << "# Generated by Loom. Mirrors the dispatch rules of runner.py.";
    if (!customCode.isEmpty())
        body << "# ── your custom code ──" << customCode.trimmed() << "# ── pipeline ──";
    for (int id : order) {
        const Node &n = *node(id);
        const BrickSpec &b = n.brick;
        QStringList args;
        for (const Edge &e : inputsOf(id))
            args << (e.slot == -2 ? QString("n%1_obj").arg(e.from)
                                  : QString("n%1%2").arg(e.from).arg(e.slot >= 0 ? QString("[%1]").arg(e.slot) : ""));
        QStringList kw;
        for (auto it = n.params.begin(); it != n.params.end(); ++it)
            if (!it.value().isEmpty())
                kw << QString("%1=%2").arg(it.key(), it.value());
        const QString var = QString("n%1").arg(id);
        if (b.package == "loom" && (b.name == "ModelInput" || b.name == "Model" || b.name == "Train")) {
            body << QString("%1 = None  # %2: model building and training run in Loom's runner; not exported yet").arg(var, n.title);
            continue;
        }
        if (b.package == "loom") {
            if (b.name == "Transform")
                body << QString("%1 = %2.transform(%3)  # %4").arg(var, args.value(0), args.value(1), n.title);
            else if (b.name == "Predict")
                body << QString("%1 = %2.predict(%3)  # %4").arg(var, args.value(0), args.value(1), n.title);
            else if (b.name == "Select")
                body << QString("%1 = %2[%3]  # %4").arg(var, args.value(0), n.params.value("index", "0"), n.title);
            else
                body << QString("%1 = %2  # %3").arg(var, args.value(0), n.title);
            continue;
        }
        const QString mod = b.module.isEmpty() ? b.id.section('.', 0, -2) : b.module;
        const QString imp = QString("from %1 import %2").arg(mod, b.name);
        if (b.package != "custom" && !imports.contains(imp))     // custom bricks are defined in the script itself
            imports << imp;
        if (b.kind == "function") {
            args << kw;
            body << QString("%1 = %2(%3)  # %4").arg(var, b.name, args.join(", "), n.title);
        } else {
            body << QString("%1_obj = %2(%3)  # %4").arg(var, b.name, kw.join(", "), n.title);
            if (b.hasCap("fit_transform"))
                body << QString("%1 = %1_obj.fit_transform(%2)").arg(var, args.join(", "));
            else if (b.hasCap("fit"))
                body << QString("%1 = %1_obj.fit(%2) or %1_obj").arg(var, args.mid(0, 2).join(", "));
            else if (b.hasCap("__call__") || b.hasCap("forward"))
                body << QString("%1 = %1_obj(%2)").arg(var, args.join(", "));
            else if (b.hasCap("transform"))
                body << QString("%1 = %1_obj.transform(%2)").arg(var, args.join(", "));
            else
                body << QString("%1 = %1_obj").arg(var);
        }
    }
    if (!ok)
        body.prepend("# WARNING: graph has a cycle; order below is incomplete.");
    return imports.join('\n') + "\n\n" + body.join('\n') + "\n";
}

} // namespace loom

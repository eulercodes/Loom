#include "Analyzer.h"
#include <QSet>

namespace loom {

QString Finding::severityName(Severity s)
{
    switch (s) {
    case High: return "high";
    case Warning: return "warning";
    default: return "info";
    }
}

bool Analyzer::isSplitter(const BrickSpec &b)
{
    static const QSet<QString> names = {
        "train_test_split", "KFold", "StratifiedKFold", "ShuffleSplit", "StratifiedShuffleSplit",
        "GroupKFold", "TimeSeriesSplit", "RepeatedKFold", "LeaveOneOut", "cross_val_score",
        "cross_validate", "cross_val_predict", "random_split"};
    return names.contains(b.name);
}

bool Analyzer::learnsFromData(const BrickSpec &b)
{
    if (!b.isClass() || !(b.hasCap("fit_transform") || (b.hasCap("fit") && b.hasCap("transform"))))
        return false;
    static const QSet<QString> cats = {"Preprocessing", "Transformers", "Decomposition"};
    return cats.contains(b.category);
}

QVector<Finding> Analyzer::analyze(const Graph &g, const QMap<int, NodeStats> &stats)
{
    QVector<Finding> out;
    auto label = [&](int id) { return QString("%1 (#%2)").arg(g.node(id)->title).arg(id); };

    bool acyclic = true;
    g.topoOrder(&acyclic);
    if (!acyclic)
        out.push_back({Finding::High, "structure", "The graph contains a cycle",
                       "Bricks must form a directed acyclic graph before they can run.", {}});

    QVector<int> splitters, models, metrics;
    for (const Node &n : g.nodes()) {
        if (isSplitter(n.brick)) splitters << n.id;
        if (n.brick.isClass() && n.brick.hasCap("fit") && n.brick.hasCap("predict")) models << n.id;
        if (n.brick.category == "Metrics") metrics << n.id;
    }

    // 1. Fit-before-split leakage
    for (const Node &n : g.nodes()) {
        if (!learnsFromData(n.brick))
            continue;
        for (int s : splitters) {
            if (g.reaches(n.id, s)) {
                out.push_back({Finding::High, "leakage",
                               QString("%1 learns from all rows before the split").arg(label(n.id)),
                               QString("%1 is fitted upstream of %2, so its statistics (means, vocabularies, "
                                       "components...) include the held-out rows. Move it after the split and fit it "
                                       "on the training partition only, or wrap both in a Pipeline.")
                                   .arg(n.title, g.node(s)->title),
                               {n.id, s}});
                break;
            }
        }
    }

    // 2. No holdout at all
    if (!models.isEmpty() && splitters.isEmpty())
        out.push_back({Finding::Warning, "leakage", "No train/test split in the pipeline",
                       "A model is fitted but nothing separates training data from evaluation data, "
                       "so any metric will be optimistic.", models});

    // 3. Scoring on the training partition of train_test_split (slots 0 and 2)
    for (int m : metrics) {
        for (const Edge &e : g.inputsOf(m)) {
            const Node *src = g.node(e.from);
            if (src && src->brick.name == "train_test_split" && (e.slot == 0 || e.slot == 2))
                out.push_back({Finding::Warning, "leakage",
                               QString("%1 scores the training partition").arg(label(m)),
                               "Output slot 0/2 of train_test_split is the training half. Use the test "
                               "slots (1 and 3) for evaluation.", {m, e.from}});
        }
    }

    // 4. Structure
    for (const Node &n : g.nodes()) {
        const auto in = g.inputsOf(n.id);
        if (g.nodes().size() > 1 && in.isEmpty() && g.outputsOf(n.id).isEmpty())
            out.push_back({Finding::Info, "structure", QString("%1 is not connected").arg(label(n.id)),
                           "It will run on its own and its result is unused.", {n.id}});
        QStringList missing;
        for (const ParamSpec &p : n.brick.params)
            if (p.required && n.params.value(p.name).isEmpty())
                missing << p.name;
        const int need = n.brick.isClass() ? missing.size() : missing.size() - in.size();
        if (need > 0 && n.brick.package != "loom")
            out.push_back({Finding::Warning, "structure",
                           QString("%1 has unset required parameters").arg(label(n.id)),
                           "Set: " + missing.join(", "), {n.id}});
        if (n.brick.isClass() && n.brick.hasCap("fit") && n.brick.hasCap("predict") && in.size() < 2)
            out.push_back({Finding::Warning, "structure",
                           QString("%1 has %2 input(s)").arg(label(n.id)).arg(in.size()),
                           "Supervised estimators are fitted with features and targets (two inputs).", {n.id}});
    }

    // 5. Runtime bottlenecks
    double total = 0;
    for (const NodeStats &s : stats)
        total += s.ms;
    for (auto it = stats.begin(); it != stats.end(); ++it) {
        if (!g.node(it.key()))
            continue;
        const NodeStats &s = it.value();
        if (total > 0 && s.ms >= 50 && s.ms / total >= 0.4)
            out.push_back({Finding::Warning, "bottleneck",
                           QString("%1 takes %2% of the run").arg(label(it.key())).arg(qRound(100 * s.ms / total)),
                           QString("%1 ms of %2 ms in total. Consider subsampling, a cheaper estimator, "
                                   "caching the result or moving it out of the loop.")
                               .arg(s.ms, 0, 'f', 0).arg(total, 0, 'f', 0),
                           {it.key()}});
        if (s.bytes > 256LL * 1024 * 1024)
            out.push_back({Finding::Warning, "bottleneck",
                           QString("%1 produces %2 MB").arg(label(it.key())).arg(s.bytes / 1048576),
                           "Large intermediate results slow every downstream brick. Consider sparse "
                           "matrices, float32, or fewer columns.", {it.key()}});
    }
    return out;
}

} // namespace loom

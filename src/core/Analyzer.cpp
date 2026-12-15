#include "Analyzer.h"
#include <QSet>
#include <cmath>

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
        total += s.cost();
    for (auto it = stats.begin(); it != stats.end(); ++it) {
        if (!g.node(it.key()))
            continue;
        const NodeStats &s = it.value();
        if (total > 0 && s.cost() >= 50 && s.cost() / total >= 0.4)
            out.push_back({Finding::Warning, "bottleneck",
                           QString("%1 takes %2% of the run").arg(label(it.key())).arg(qRound(100 * s.cost() / total)),
                           QString("%1 ms of %2 ms in total. Consider subsampling, a cheaper estimator, "
                                   "caching the result or moving it out of the loop.")
                               .arg(s.cost(), 0, 'f', 0).arg(total, 0, 'f', 0),
                           {it.key()}});
        if (s.bytes > 256LL * 1024 * 1024)
            out.push_back({Finding::Warning, "bottleneck",
                           QString("%1 produces %2 MB").arg(label(it.key())).arg(s.bytes / 1048576),
                           "Large intermediate results slow every downstream brick. Consider sparse "
                           "matrices, float32, or fewer columns.", {it.key()}});
    }

    // 6. Value statistics: how the data changes along the way
    for (auto it = stats.begin(); it != stats.end(); ++it) {
        const Node *n = g.node(it.key());
        if (!n)
            continue;
        const NodeStats &s = it.value();
        if (s.nan + s.inf > 0)
            out.push_back({Finding::High, "numerics", QString("%1 outputs NaN or Inf").arg(label(it.key())),
                           QString("%1 NaN and %2 Inf values. Everything downstream is poisoned. Check for division by zero, "
                                   "log of non-positive values, exploding activations or a learning rate that is too high.")
                               .arg(s.nan).arg(s.inf), {it.key()}});
        if (!s.hasValues)
            continue;
        if (n->brick.category == "Activations" && s.zeroFrac > 0.9)
            out.push_back({Finding::Warning, "numerics", QString("%1 is %2% zeros").arg(label(it.key())).arg(qRound(100 * s.zeroFrac)),
                           "Most units are inactive (dead activations). Try a smaller learning rate, a better initialisation, "
                           "normalisation before this layer, or LeakyReLU/GELU.", {it.key()}});
        else if (s.stdev > 0 && s.stdev < 1e-6)
            out.push_back({Finding::Warning, "numerics", QString("%1 output is almost constant").arg(label(it.key())),
                           QString("Standard deviation %1. The signal has collapsed; later bricks cannot learn from it.").arg(s.stdev, 0, 'g', 3),
                           {it.key()}});
        if (qMax(qAbs(s.min), qAbs(s.max)) > 1e6)
            out.push_back({Finding::Warning, "numerics", QString("%1 has very large values").arg(label(it.key())),
                           QString("Range [%1, %2]. Values this large usually mean exploding activations or missing scaling.")
                               .arg(s.min, 0, 'g', 3).arg(s.max, 0, 'g', 3), {it.key()}});
    }

    // 7. Training curves. NaN = the estimator reports no loss (ignored); +/-inf = the trainer diverged.
    for (auto it = stats.begin(); it != stats.end(); ++it) {
        const NodeStats &s = it.value();
        if (s.loss.isEmpty() || !g.node(it.key()))
            continue;
        const int id = it.key();
        QVector<double> loss, val;
        bool diverged = false;
        for (double v : s.loss) {
            diverged |= qIsInf(v);
            if (std::isfinite(v))
                loss << v;
        }
        for (double v : s.valLoss)
            if (std::isfinite(v))
                val << v;
        if (diverged) {
            out.push_back({Finding::High, "training", QString("%1: the loss became NaN or Inf").arg(label(id)),
                           "Training diverged. Lower the learning rate, clip gradients, or check the data for NaN and huge values.", {id}});
            continue;
        }
        const int n = loss.size();
        if (n >= 6 && loss.last() > loss.first() * 0.95)
            out.push_back({Finding::Warning, "training", QString("%1: the loss barely moved").arg(label(id)),
                           QString("%1 to %2 over %3 epochs. The model may be too small, the learning rate too low or too high, "
                                   "or the targets unrelated to the inputs.").arg(loss.first(), 0, 'g', 3).arg(loss.last(), 0, 'g', 3).arg(n),
                           {id}});
        if (n >= 6 && val.size() == n) {
            int best = 0;
            for (int i = 1; i < n; ++i)
                if (val[i] < val[best])
                    best = i;
            if (best < n - 3 && val.last() > val[best] * 1.15 && loss.last() < loss[best])
                out.push_back({Finding::Warning, "training", QString("%1: overfitting").arg(label(id)),
                               QString("Validation loss was best at epoch %1 (%2) and has risen to %3 while the training loss kept falling. "
                                       "Use early stopping, regularisation or more data.")
                                   .arg(best + 1).arg(val[best], 0, 'g', 3).arg(val.last(), 0, 'g', 3), {id}});
        }
    }
    return out;
}

} // namespace loom

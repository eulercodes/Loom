#pragma once
#include "BrickLibrary.h"
#include "Graph.h"
#include "RunSession.h"

namespace loom {

struct Finding {
    enum Severity { Info, Warning, High };
    Severity severity = Info;
    QString kind;      // leakage | bottleneck | structure
    QString title;
    QString detail;
    QVector<int> nodes;
    static QString severityName(Severity s);
};

// Deterministic checks that run instantly and offline. The LLM gets these as context.
class Analyzer {
public:
    static QVector<Finding> analyze(const Graph &g, const QMap<int, NodeStats> &stats);
    static bool isSplitter(const BrickSpec &b);
    static bool learnsFromData(const BrickSpec &b);   // preprocessing that fits statistics
};

} // namespace loom

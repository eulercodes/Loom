#include "LlmClient.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QUrl>
#include <algorithm>

namespace loom {

LlmClient::LlmClient(QObject *parent) : QObject(parent) {}

LlmClient::Settings LlmClient::Settings::load()
{
    QSettings s;
    Settings r;
    r.baseUrl = s.value("llm/baseUrl", r.baseUrl).toString();
    r.model = s.value("llm/model", r.model).toString();
    r.apiKey = s.value("llm/apiKey").toString();
    if (r.apiKey.isEmpty())
        r.apiKey = qEnvironmentVariable("LOOM_LLM_API_KEY");
    return r;
}

void LlmClient::Settings::save() const
{
    QSettings s;
    s.setValue("llm/baseUrl", baseUrl);
    s.setValue("llm/model", model);
    s.setValue("llm/apiKey", apiKey);
}

QString LlmClient::buildPrompt(const Graph &g, const QVector<Finding> &findings,
                               const QMap<int, NodeStats> &stats, const BrickLibrary &lib)
{
    QStringList p;
    p << "## Pipeline (bricks run in topological order)";
    bool ok = true;
    for (int id : g.topoOrder(&ok)) {
        const Node &n = *g.node(id);
        QStringList in;
        for (const Edge &e : g.inputsOf(id))
            in << QString("#%1%2").arg(e.from).arg(e.slot >= 0 ? QString("[%1]").arg(e.slot) : (e.slot == -2 ? "(fitted)" : ""));
        QStringList kv;
        for (auto it = n.params.begin(); it != n.params.end(); ++it)
            kv << it.key() + "=" + it.value();
        QString line = QString("- #%1 `%2` (%3, %4) inputs: [%5] params: {%6}")
                           .arg(id).arg(n.brick.id, n.brick.kind, n.brick.category, in.join(", "), kv.join(", "));
        if (stats.contains(id)) {
            const NodeStats &s = stats[id];
            line += QString(" -> %1 %2 in %3 ms%4").arg(s.type, s.shape).arg(s.cost(), 0, 'f', 1).arg(s.cached ? " (reused from cache)" : "");
            if (s.bytes >= 0)
                line += QString(", %1 KB").arg(s.bytes / 1024);
            if (s.hasValues)
                line += QString("; values mean=%1 std=%2 range=[%3, %4] zeros=%5%")
                            .arg(s.mean, 0, 'g', 3).arg(s.stdev, 0, 'g', 3).arg(s.min, 0, 'g', 3).arg(s.max, 0, 'g', 3).arg(qRound(100 * s.zeroFrac));
            if (s.nan + s.inf > 0)
                line += QString("; NaN=%1 Inf=%2").arg(s.nan).arg(s.inf);
            if (s.params > 0)
                line += QString("; %1 parameters").arg(s.params);
            if (!s.loss.isEmpty()) {
                line += QString("; training %1 epochs, loss %2 -> %3").arg(s.loss.size()).arg(s.loss.first(), 0, 'g', 3).arg(s.loss.last(), 0, 'g', 3);
                if (s.valLoss.size() == s.loss.size())
                    line += QString(", val_loss %1 -> %2 (best %3)").arg(s.valLoss.first(), 0, 'g', 3).arg(s.valLoss.last(), 0, 'g', 3)
                                .arg(*std::min_element(s.valLoss.begin(), s.valLoss.end()), 0, 'g', 3);
                if (!s.metric.isEmpty() && !qIsNaN(s.metric.last()))
                    line += QString(", %1 %2").arg(s.metricName.isEmpty() ? "metric" : s.metricName).arg(s.metric.last(), 0, 'g', 3);
            }
        }
        p << line;
    }
    if (!findings.isEmpty()) {
        p << "\n## Automatic findings";
        for (const Finding &f : findings)
            p << QString("- [%1/%2] %3: %4").arg(Finding::severityName(f.severity), f.kind, f.title, f.detail);
    }
    // Offer a small, relevant catalogue so suggestions are bricks the user can actually drag in.
    QStringList cat;
    QMap<QString, int> perCat;
    for (const BrickSpec &b : lib.all())
        if (perCat[b.category]++ < 6 && cat.size() < 80)
            cat << QString("%1 [%2]").arg(b.id, b.category);
    p << "\n## Bricks available in the library (sample)\n" + cat.join("; ");
    return p.join('\n');
}

void LlmClient::review(const QString &prompt)
{
    if (m_reply)
        return;
    const Settings s = Settings::load();
    QNetworkRequest req(QUrl(s.baseUrl + "/chat/completions"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!s.apiKey.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + s.apiKey.toUtf8());
    req.setTransferTimeout(180000);

    const QString system =
        "You are a senior machine-learning engineer reviewing a model pipeline built from visual bricks. "
        "You only see metadata: brick names, parameters, output shapes and timings, never the data. "
        "Answer in concise Markdown with exactly these sections: "
        "'## Data leakage' (confirm or refute the automatic findings, and point out others such as target "
        "leakage, scaling or encoding before the split, leakage through cross-validation or time ordering), "
        "'## Bottlenecks' (use the timings and shapes; say what is slow and why), "
        "'## Suggestions' (a short prioritised list; name concrete bricks from the library when possible). "
        "When training curves are present, judge convergence, overfitting and learning-rate issues. "
        "When value statistics are present, say where activations vanish, explode or die. "
        "Custom bricks (package 'custom') are the user's own code; you only see their names and signatures. "
        "If a section has nothing to report, say so in one line. Do not invent facts about the data.";
    const QJsonObject body{
        {"model", s.model},
        {"temperature", 0.2},
        {"messages", QJsonArray{QJsonObject{{"role", "system"}, {"content", system}},
                                QJsonObject{{"role", "user"}, {"content", prompt}}}}};
    m_reply = m_net.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        const QByteArray data = r->readAll();
        if (r->error() != QNetworkReply::NoError && data.isEmpty()) {
            if (r->error() != QNetworkReply::OperationCanceledError)
                emit failed(QString("Request failed: %1").arg(r->errorString()));
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(data).object();
        const QString text = o["choices"].toArray().at(0).toObject()["message"].toObject()["content"].toString();
        if (text.isEmpty())
            emit failed(QString("Unexpected response: %1").arg(QString::fromUtf8(data.left(400))));
        else
            emit reply(text);
    });
}

void LlmClient::cancel()
{
    if (m_reply)
        m_reply->abort();
}

} // namespace loom

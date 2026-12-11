#pragma once
#include "Analyzer.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>

namespace loom {

// Talks to any OpenAI-compatible /chat/completions endpoint (Ollama, LM Studio, vLLM, OpenAI, ...).
// Only graph metadata is sent: brick names, parameters, shapes, timings. Never your data.
class LlmClient : public QObject {
    Q_OBJECT
public:
    explicit LlmClient(QObject *parent = nullptr);

    struct Settings {
        QString baseUrl = "http://localhost:11434/v1";
        QString model = "llama3.1";
        QString apiKey;
        static Settings load();
        void save() const;
    };

    static QString buildPrompt(const Graph &g, const QVector<Finding> &findings,
                               const QMap<int, NodeStats> &stats, const BrickLibrary &lib);
    bool busy() const { return m_reply != nullptr; }

public slots:
    void review(const QString &prompt);
    void cancel();

signals:
    void reply(const QString &markdown);
    void failed(const QString &message);

private:
    QNetworkAccessManager m_net;
    QNetworkReply *m_reply = nullptr;
};

} // namespace loom

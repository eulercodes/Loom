#pragma once
#include "Brick.h"
#include <QObject>
#include <QProcess>

namespace loom {

struct CodeError {
    int line = 1;
    QString message;
};

// Runs resources/python/introspect.py inside the venv and parses the result.
class Introspector : public QObject {
    Q_OBJECT
public:
    explicit Introspector(QObject *parent = nullptr) : QObject(parent) {}
    bool busy() const { return m_proc && m_proc->state() != QProcess::NotRunning; }

    static QString extractScript(const QString &resourceName);  // -> path on disk
    // A directory only this process can read or write, with an unpredictable name, removed on exit. Every temporary
    // file goes here: predictable names in the shared temp directory invite races and symlink attacks.
    static QString scratchDir();

public slots:
    void scan(const QString &python, const QString &module);
    void scanCode(const QString &python, const QString &code);      // AST only; never executes the code
    void inspectModel(const QString &python, const QString &modelPath);

signals:
    void scanned(const QString &package, const QVector<loom::BrickSpec> &bricks,
                 const QString &version, const QStringList &errors);
    void failed(const QString &message);
    void codeParsed(const QVector<loom::BrickSpec> &bricks, const QVector<loom::CodeError> &errors);
    void modelGraph(const QJsonObject &graph);
    void modelFailed(const QString &message);

private:
    QProcess *m_proc = nullptr;
    QProcess *m_codeProc = nullptr;
    QProcess *m_modelProc = nullptr;
    QString m_outFile;
    QString m_module;
};

} // namespace loom

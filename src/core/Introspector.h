#pragma once
#include "Brick.h"
#include <QObject>
#include <QProcess>

namespace loom {

// Runs resources/python/introspect.py inside the venv and parses the result.
class Introspector : public QObject {
    Q_OBJECT
public:
    explicit Introspector(QObject *parent = nullptr) : QObject(parent) {}
    bool busy() const { return m_proc && m_proc->state() != QProcess::NotRunning; }

    static QString extractScript(const QString &resourceName);  // -> path on disk

public slots:
    void scan(const QString &python, const QString &module);

signals:
    void scanned(const QString &package, const QVector<loom::BrickSpec> &bricks,
                 const QString &version, const QStringList &errors);
    void failed(const QString &message);

private:
    QProcess *m_proc = nullptr;
    QString m_outFile;
    QString m_module;
};

} // namespace loom

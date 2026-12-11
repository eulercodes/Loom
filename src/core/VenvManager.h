#pragma once
#include <QObject>
#include <QPair>
#include <QProcess>
#include <QVector>

namespace loom {

// Creates a Python virtual environment and runs pip inside it.
class VenvManager : public QObject {
    Q_OBJECT
public:
    explicit VenvManager(QObject *parent = nullptr);

    QString envDir() const { return m_envDir; }
    void setEnvDir(const QString &dir);
    bool exists() const;
    QString python() const;                 // interpreter inside the venv
    bool busy() const { return m_proc && m_proc->state() != QProcess::NotRunning; }

    static QString defaultEnvDir();
    static QStringList findBasePythons();   // interpreters on PATH usable for `-m venv`
    static QString importNameFor(const QString &pipName);  // scikit-learn -> sklearn

public slots:
    void create(const QString &basePython);
    void pipInstall(const QStringList &packages);
    void pipList();
    void cancel();

signals:
    void output(const QString &text);
    void finished(bool ok, const QString &what);
    void packagesListed(const QVector<QPair<QString, QString>> &pkgs);

private:
    void start(const QString &program, const QStringList &args, const QString &tag);
    QProcess *m_proc = nullptr;
    QString m_envDir;
    QString m_tag;
    QByteArray m_stdout;
};

} // namespace loom

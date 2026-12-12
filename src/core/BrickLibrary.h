#pragma once
#include "Brick.h"
#include <QMap>
#include <QObject>

namespace loom {

// All known bricks, grouped package -> category. Cached next to the venv.
class BrickLibrary : public QObject {
    Q_OBJECT
public:
    explicit BrickLibrary(QObject *parent = nullptr);

    void setCacheDir(const QString &dir);          // <env>/.loom
    void loadCache();
    void addPackage(const QString &package, const QVector<BrickSpec> &bricks, const QString &version, bool persist = true);
    void removePackage(const QString &package);

    QStringList packages() const { return m_byPackage.keys(); }
    const QVector<BrickSpec> &bricksOf(const QString &package) const;
    QVector<BrickSpec> all() const;
    const BrickSpec *find(const QString &id) const;
    int count() const;
    QString version(const QString &package) const { return m_versions.value(package); }

    // Case-insensitive match over name, module, category and doc line.
    static bool matches(const BrickSpec &b, const QString &query);

signals:
    void changed();

private:
    QMap<QString, QVector<BrickSpec>> m_byPackage;
    QMap<QString, QString> m_versions;
    QString m_cacheDir;
    QVector<BrickSpec> m_empty;
};

} // namespace loom

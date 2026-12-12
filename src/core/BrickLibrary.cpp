#include "BrickLibrary.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>

namespace loom {

BrickLibrary::BrickLibrary(QObject *parent) : QObject(parent)
{
    m_byPackage.insert("loom", builtinBricks());
}

void BrickLibrary::setCacheDir(const QString &dir) { m_cacheDir = dir; }

void BrickLibrary::loadCache()
{
    const auto builtin = m_byPackage.value("loom");
    m_byPackage.clear();
    m_versions.clear();
    m_byPackage.insert("loom", builtin);
    const QDir d(m_cacheDir);
    for (const QString &f : d.entryList({"*.json"}, QDir::Files)) {
        QFile file(d.filePath(f));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        QVector<BrickSpec> bs;
        for (const auto &v : o["bricks"].toArray())
            bs.push_back(BrickSpec::fromJson(v.toObject()));
        const QString pkg = o["package"].toString();
        if (!pkg.isEmpty()) {
            m_byPackage.insert(pkg, bs);
            m_versions.insert(pkg, o["version"].toString());
        }
    }
    emit changed();
}

void BrickLibrary::addPackage(const QString &package, const QVector<BrickSpec> &bricks, const QString &version, bool persist)
{
    m_byPackage.insert(package, bricks);
    m_versions.insert(package, version);
    if (persist && !m_cacheDir.isEmpty()) {
        QDir().mkpath(m_cacheDir);
        QJsonArray arr;
        for (const auto &b : bricks)
            arr.append(b.toJson());
        QFile f(m_cacheDir + "/" + package + ".json");
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(QJsonObject{{"package", package}, {"version", version}, {"bricks", arr}}).toJson(QJsonDocument::Compact));
    }
    emit changed();
}

void BrickLibrary::removePackage(const QString &package)
{
    if (package == "loom")
        return;
    m_byPackage.remove(package);
    QFile::remove(m_cacheDir + "/" + package + ".json");
    emit changed();
}

const QVector<BrickSpec> &BrickLibrary::bricksOf(const QString &package) const
{
    auto it = m_byPackage.constFind(package);
    return it == m_byPackage.constEnd() ? m_empty : it.value();
}

QVector<BrickSpec> BrickLibrary::all() const
{
    QVector<BrickSpec> r;
    for (const auto &v : m_byPackage)
        r += v;
    return r;
}

const BrickSpec *BrickLibrary::find(const QString &id) const
{
    for (const auto &v : m_byPackage)
        for (const auto &b : v)
            if (b.id == id)
                return &b;
    return nullptr;
}

int BrickLibrary::count() const
{
    int n = 0;
    for (const auto &v : m_byPackage)
        n += v.size();
    return n;
}

bool BrickLibrary::matches(const BrickSpec &b, const QString &query)
{
    const QStringList terms = query.toLower().split(' ', Qt::SkipEmptyParts);
    const QString hay = (b.name + ' ' + b.module + ' ' + b.category + ' ' + b.kind + ' ' + b.doc).toLower();
    for (const QString &t : terms)
        if (!hay.contains(t))
            return false;
    return true;
}

} // namespace loom

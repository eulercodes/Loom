#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace loom {

struct ParamSpec {
    QString name;
    QString defaultValue;   // Python repr, empty when required
    QString annotation;
    bool required = false;
};

// One "lego brick": a public class or function discovered in a package.
struct BrickSpec {
    QString id;        // fully qualified import target, e.g. sklearn.preprocessing.StandardScaler
    QString package;   // top-level package
    QString module;
    QString name;
    QString kind;      // "class" | "function"
    QString category;
    QString doc;
    QVector<ParamSpec> params;
    QStringList caps;  // fit, transform, predict, forward, ...

    bool isClass() const { return kind == QLatin1String("class"); }
    bool hasCap(const QString &c) const { return caps.contains(c); }

    static BrickSpec fromJson(const QJsonObject &o);
    QJsonObject toJson() const;
};

// Built-in helper bricks that glue estimators together; they need no package.
QVector<BrickSpec> builtinBricks();

} // namespace loom

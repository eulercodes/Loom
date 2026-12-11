#include "Brick.h"

namespace loom {

BrickSpec BrickSpec::fromJson(const QJsonObject &o)
{
    BrickSpec b;
    b.id = o["id"].toString();
    b.package = o["package"].toString();
    b.module = o["module"].toString();
    b.name = o["name"].toString();
    b.kind = o["kind"].toString();
    b.category = o["category"].toString();
    b.doc = o["doc"].toString();
    for (const auto &p : o["params"].toArray()) {
        const QJsonObject po = p.toObject();
        b.params.push_back({po["name"].toString(), po["default"].toString(),
                            po["annotation"].toString(), po["required"].toBool()});
    }
    for (const auto &c : o["caps"].toArray())
        b.caps << c.toString();
    return b;
}

QJsonObject BrickSpec::toJson() const
{
    QJsonArray ps, cs;
    for (const auto &p : params)
        ps.append(QJsonObject{{"name", p.name}, {"default", p.defaultValue},
                              {"annotation", p.annotation}, {"required", p.required}});
    for (const auto &c : caps)
        cs.append(c);
    return {{"id", id}, {"package", package}, {"module", module}, {"name", name},
            {"kind", kind}, {"category", category}, {"doc", doc}, {"params", ps}, {"caps", cs}};
}

QVector<BrickSpec> builtinBricks()
{
    auto mk = [](const QString &name, const QString &doc, QVector<ParamSpec> params = {}) {
        BrickSpec b;
        b.id = "loom." + name;
        b.package = "loom";
        b.module = "loom";
        b.name = name;
        b.kind = "function";
        b.category = "Glue";
        b.doc = doc;
        b.params = std::move(params);
        return b;
    };
    return {
        mk("Predict", "Takes (model, X) and returns model.predict(X), or model(X) for callables."),
        mk("Transform", "Takes (fitted, X) and returns fitted.transform(X). Connect the fitted preprocessor "
                        "with the 'fitted object' edge mode so the test split reuses training statistics."),
        mk("Select", "Picks one item from a tuple/list output.", {{"index", "0", "int", false}}),
        mk("Show", "Passes its input through and reports its shape. Handy as a probe."),
    };
}

} // namespace loom

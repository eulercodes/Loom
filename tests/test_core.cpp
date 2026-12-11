#include "core/Analyzer.h"
#include "core/Graph.h"
#include "core/BrickLibrary.h"
#include "core/LlmClient.h"
#include "core/VenvManager.h"
#include "core/Resources.h"
#include "core/Introspector.h"
#include <QTemporaryDir>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QFile>
#include <QJsonDocument>
#include <QDir>
#include <QRegularExpression>
#include <QtTest>

using namespace loom;

static BrickSpec brick(const QString &id, const QString &cat, const QString &kind, const QStringList &caps)
{
    BrickSpec b;
    b.id = id;
    b.module = id.section('.', 0, -2);
    b.name = id.section('.', -1);
    b.package = id.section('.', 0, 0);
    b.category = cat;
    b.kind = kind;
    b.caps = caps;
    return b;
}

static Graph loadExample(const QString &name)
{
    QFile f(QStringLiteral(LOOM_SOURCE_DIR "/examples/") + name);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("cannot open %s", qPrintable(f.fileName()));
    return Graph::fromJson(QJsonDocument::fromJson(f.readAll()).object());
}

class CoreTest : public QObject {
    Q_OBJECT
private slots:
    void rejectsCyclesAndSelfLoops()
    {
        Graph g;
        const auto b = brick("m.A", "Utilities", "function", {});
        int a = g.addNode(b, {}), c = g.addNode(b, {}), d = g.addNode(b, {});
        QVERIFY(g.addEdge(a, c));
        QVERIFY(g.addEdge(c, d));
        QVERIFY(!g.addEdge(d, a));   // would close a cycle
        QVERIFY(!g.addEdge(a, a));
    }

    void secondEdgeGetsNextSlot()
    {
        Graph g;
        const auto b = brick("m.A", "Utilities", "function", {});
        int a = g.addNode(b, {}), c = g.addNode(b, {});
        g.addEdge(a, c);
        QCOMPARE(g.edges()[0].slot, -1);
        g.addEdge(a, c);
        QCOMPARE(g.edges()[0].slot, 0);
        QCOMPARE(g.edges()[1].slot, 1);
    }

    void jsonRoundTrip()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        QVERIFY(g.nodes().size() == 7);
        Graph h = Graph::fromJson(g.toJson());
        QCOMPARE(h.nodes().size(), g.nodes().size());
        QCOMPARE(h.edges().size(), g.edges().size());
        bool fitted = false;
        for (const Edge &e : h.edges())
            fitted |= e.slot == -2;
        QVERIFY(fitted);
    }

    void topoOrderIsValid()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        bool ok = false;
        const auto order = g.topoOrder(&ok);
        QVERIFY(ok);
        QCOMPARE(order.size(), g.nodes().size());
        for (const Edge &e : g.edges())
            QVERIFY(order.indexOf(e.from) < order.indexOf(e.to));
    }

    void detectsFitBeforeSplit()
    {
        const auto findings = Analyzer::analyze(loadExample("leaky_pipeline.loom.json"), {});
        bool leak = false;
        for (const Finding &f : findings)
            leak |= f.kind == "leakage" && f.severity == Finding::High;
        QVERIFY(leak);
    }

    void cleanPipelineHasNoHighFindings()
    {
        for (const Finding &f : Analyzer::analyze(loadExample("clean_pipeline.loom.json"), {}))
            QVERIFY2(f.severity != Finding::High, qPrintable(f.title));
    }

    void flagsScoringOnTrainingPartition()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        for (Edge &e : g.edges())          // point the metric at the training labels (slot 2)
            if (g.node(e.to)->brick.name == "accuracy_score" && e.slot == 3)
                e.slot = 2;
        bool hit = false;
        for (const Finding &f : Analyzer::analyze(g, {}))
            hit |= f.title.contains("training partition");
        QVERIFY(hit);
    }

    void flagsBottleneckFromTimings()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        QMap<int, NodeStats> st;
        for (const Node &n : g.nodes())
            st[n.id].ms = 10;
        st[5].ms = 5000;
        bool hit = false;
        for (const Finding &f : Analyzer::analyze(g, st))
            hit |= f.kind == "bottleneck" && f.nodes.contains(5);
        QVERIFY(hit);
    }

    void promptContainsGraphFacts()
    {
        Graph g = loadExample("leaky_pipeline.loom.json");
        BrickLibrary lib;
        const QString p = LlmClient::buildPrompt(g, Analyzer::analyze(g, {}), {}, lib);
        QVERIFY(p.contains("sklearn.preprocessing.StandardScaler"));
        QVERIFY(p.contains("test_size=0.25"));
        QVERIFY(p.contains("[high/leakage]"));
    }

    void llmClientTalksOpenAiDialect()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray request;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *c = server.nextPendingConnection();
            connect(c, &QTcpSocket::readyRead, this, [&request, c] {
                request += c->readAll();
                const int hdrEnd = request.indexOf("\r\n\r\n");
                if (hdrEnd < 0) return;
                const int cl = QRegularExpression("Content-Length: (\\d+)", QRegularExpression::CaseInsensitiveOption)
                                   .match(QString::fromLatin1(request)).captured(1).toInt();
                if (request.size() - hdrEnd - 4 < cl) return;
                const QByteArray body = R"({"choices":[{"message":{"content":"## Data leakage\nNone."}}]})";
                c->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                         + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                c->disconnectFromHost();
            });
        });
        LlmClient::Settings s;
        s.baseUrl = QString("http://127.0.0.1:%1/v1").arg(server.serverPort());
        s.model = "test-model";
        s.apiKey = "secret";
        s.save();

        LlmClient client;
        QSignalSpy ok(&client, &LlmClient::reply), bad(&client, &LlmClient::failed);
        client.review("pipeline text mentioning StandardScaler");
        QTRY_VERIFY_WITH_TIMEOUT(ok.count() + bad.count() == 1, 8000);
        QVERIFY2(bad.isEmpty(), "request failed");
        QVERIFY(ok.first().first().toString().contains("Data leakage"));
        QVERIFY(request.startsWith("POST /v1/chat/completions"));
        QVERIFY(request.contains("Bearer secret"));
        QVERIFY(request.contains("\"model\":\"test-model\""));
        QVERIFY(request.contains("StandardScaler"));
    }

    void venvIsCreatedAndPipListsPackages()
    {
        const QStringList pythons = VenvManager::findBasePythons();
        if (pythons.isEmpty())
            QSKIP("no system Python on PATH");
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        VenvManager venv;
        venv.setEnvDir(tmp.path() + "/env");
        QVERIFY(!venv.exists());

        QSignalSpy done(&venv, &VenvManager::finished);
        venv.create(pythons.first());
        QTRY_VERIFY_WITH_TIMEOUT(done.count() == 1, 120000);
        QVERIFY2(done.first().at(0).toBool(), "venv creation failed");
        QVERIFY(venv.exists());

        QSignalSpy listed(&venv, &VenvManager::packagesListed);
        venv.pipList();
        QTRY_VERIFY_WITH_TIMEOUT(listed.count() == 1, 60000);
        bool hasPip = false;
        for (const auto &p : listed.first().first().value<QVector<QPair<QString, QString>>>())
            hasPip |= p.first == "pip";
        QVERIFY(hasPip);

        // The introspector works inside the fresh environment (stdlib-only package, no network).
        Introspector in;
        QSignalSpy scanned(&in, &Introspector::scanned), failed(&in, &Introspector::failed);
        in.scan(venv.python(), "json");
        QTRY_VERIFY_WITH_TIMEOUT(scanned.count() + failed.count() == 1, 60000);
        QVERIFY2(failed.isEmpty(), "scan failed");
        QCOMPARE(scanned.first().at(0).toString(), QString("json"));
    }

    void embeddedResourcesAreAvailable()
    {
        // Regression: resources in a static library were silently dropped by the linker.
        for (const char *name : {"introspect.py", "runner.py"}) {
            const QString path = Introspector::extractScript(name);
            QVERIFY2(QFileInfo(path).size() > 500, qPrintable("missing embedded " + QString(name)));
        }
        loomInitResources();
        QVERIFY(QFile::exists(":/icons/loom.png"));
        QVERIFY(QFile::exists(":/icons/logo.png"));
        QVERIFY(QFile::exists(":/examples/clean_pipeline.loom.json"));
        QVERIFY(QFile::exists(":/examples/leaky_pipeline.loom.json"));
    }

    void libraryCacheRoundTripAndSearch()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        BrickSpec scaler = brick("sklearn.preprocessing.StandardScaler", "Preprocessing", "class", {"fit", "transform"});
        scaler.doc = "Standardize features by removing the mean and scaling to unit variance.";
        scaler.params.push_back({"with_mean", "True", "bool", false});
        BrickSpec tree = brick("sklearn.tree.DecisionTreeClassifier", "Models", "class", {"fit", "predict"});
        {
            BrickLibrary lib;
            lib.setCacheDir(tmp.path() + "/.loom");
            lib.addPackage("sklearn", {scaler, tree}, "1.5.0");
        }
        BrickLibrary fresh;
        fresh.setCacheDir(tmp.path() + "/.loom");
        fresh.loadCache();
        QVERIFY(fresh.packages().contains("sklearn"));
        QVERIFY(fresh.packages().contains("loom"));                  // built-in glue bricks always present
        const BrickSpec *found = fresh.find("sklearn.preprocessing.StandardScaler");
        QVERIFY(found);
        QCOMPARE(found->params.size(), 1);
        QCOMPARE(fresh.version("sklearn"), QString("1.5.0"));
        QVERIFY(BrickLibrary::matches(*found, "standard scaler"));             // every word must match somewhere
        QVERIFY(BrickLibrary::matches(*found, "standardscaler"));
        QVERIFY(BrickLibrary::matches(*found, "preprocessing mean"));          // category + doc words, any order
        QVERIFY(!BrickLibrary::matches(*found, "forest"));
    }

    void importNamesMapPipNames()
    {
        QCOMPARE(VenvManager::importNameFor("scikit-learn"), QString("sklearn"));
        QCOMPARE(VenvManager::importNameFor("Pillow>=10"), QString("PIL"));
        QCOMPARE(VenvManager::importNameFor("my-pkg[extra]"), QString("my_pkg"));
    }

    void pythonExportMentionsEveryBrick()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        const QString py = g.toPython();
        QVERIFY(py.contains("from sklearn.preprocessing import StandardScaler"));
        QVERIFY(py.contains("fit_transform"));
        QVERIFY(py.contains(".predict("));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("loom-tests");   // never touch a real user's settings
    QCoreApplication::setApplicationName("loom-tests");
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::tempPath() + "/loom-test-settings");
    CoreTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "test_core.moc"

#include "core/Analyzer.h"
#include "core/Graph.h"
#include "core/History.h"
#include "core/BrickLibrary.h"
#include "core/LlmClient.h"
#include "core/VenvManager.h"
#include "core/Resources.h"
#include <cmath>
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

    // ───────────── 0.2: stats, training, custom code, models ─────────────
    void nodeStatsRoundTripKeepsValuesAndCurves()
    {
        NodeStats s;
        s.done = true; s.ms = 12.5; s.type = "ndarray"; s.shape = "(150, 4)"; s.dtype = "float64"; s.bytes = 4800; s.params = 97;
        s.hasValues = true; s.min = -2; s.max = 3; s.mean = 0.5; s.stdev = 1.25; s.zeroFrac = 0.1; s.nan = 2;
        s.hist = {1, 5, 9, 5, 1};
        s.loss = {1.0, 0.5, qInf()}; s.valLoss = {qQNaN(), 0.6, 0.7}; s.metric = {0.1, 0.2, 0.3};
        s.metricName = "accuracy"; s.epochs = 3; s.preview = "[[1 2]]";
        const NodeStats r = NodeStats::fromJson(QJsonDocument::fromJson(QJsonDocument(s.toJson()).toJson()).object());
        QCOMPARE(r.shape, s.shape);
        QCOMPARE(r.params, qint64(97));
        QCOMPARE(r.hist, s.hist);
        QCOMPARE(r.nan, qint64(2));
        QVERIFY(qFuzzyCompare(r.stdev, 1.25));
        QCOMPARE(r.loss.size(), 3);
        QVERIFY(std::isinf(r.loss[2]));            // diverged survives as inf
        QVERIFY(std::isnan(r.valLoss[0]));         // unknown stays unknown
        QCOMPARE(r.metricName, QString("accuracy"));
        QCOMPARE(r.preview, s.preview);
    }

    void statsFromRunnerSummary()
    {
        const QJsonObject sm = QJsonDocument::fromJson(
            R"({"type":"ndarray","shape":[112,4],"dtype":"float64","bytes":3584,"params":0,
                "stats":{"min":-2.4,"max":3.1,"mean":0.0,"std":1.0,"nan":0,"inf":0,"zero_frac":0.0,"hist":[1,2,3]},
                "preview":"[[0.1]]"})").object();
        const NodeStats s = NodeStats::fromSummary(1.5, sm);
        QCOMPARE(s.shape, QString("(112, 4)"));
        QVERIFY(s.hasValues);
        QCOMPARE(s.hist.size(), 3);
        QCOMPARE(NodeStats::fromSummary(1, QJsonDocument::fromJson(R"({"type":"list","len":4,"items":["a","b"]})").object()).shape,
                 QString("len 4"));
    }

    void graphKeepsCustomCodeModelMetaAndNodeInfo()
    {
        Graph g;
        BrickSpec b = brick("onnx::Conv", "Layers", "op", {});
        const int id = g.addNode(b, {});
        g.node(id)->info = QJsonObject{{"params", 112}};
        g.customCode = "def f(x):\n    return x\n";
        g.meta = QJsonObject{{"model", QJsonObject{{"path", "m.onnx"}}}};
        const Graph r = Graph::fromJson(QJsonDocument::fromJson(QJsonDocument(g.toJson()).toJson()).object());
        QCOMPARE(r.customCode, g.customCode);
        QVERIFY(r.isModelView());
        QCOMPARE(r.nodes().first().info["params"].toInt(), 112);
        QVERIFY(r.toPython().contains("model view"));
    }

    void pythonExportEmbedsCustomCodeAndSkipsItsImport()
    {
        Graph g = loadExample("custom_code_pipeline.loom.json");
        QVERIFY(!g.customCode.isEmpty());
        const QString py = g.toPython();
        QVERIFY(py.contains("class ClipOutliers"));
        QVERIFY(py.contains("ClipOutliers(k=1.5)"));
        QVERIFY(!py.contains("from loom_custom"));        // defined in the script itself
        QVERIFY(py.contains("balanced_error("));
    }

    void trainingBricksExportAsExplicitPlaceholders()
    {
        const QString py = loadExample("training_pipeline.loom.json").toPython();
        QVERIFY(py.contains("not exported yet"));
    }

    void customBricksAreAnalyzedLikeAnyOther()
    {
        // the custom ClipOutliers is a "Transformers" brick: scaling before the split is still leakage
        Graph g = loadExample("custom_code_pipeline.loom.json");
        QVERIFY(!g.nodes().isEmpty());
        for (const Finding &f : Analyzer::analyze(g, {}))
            QVERIFY2(f.severity != Finding::High, qPrintable(f.title));      // the example fits after the split
    }

    void analyzerFlagsNanAndDeadActivations()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        QMap<int, NodeStats> st;
        for (const Node &n : g.nodes()) { st[n.id].done = true; st[n.id].ms = 1; }
        st[3].nan = 5;
        BrickSpec relu = brick("torch.nn.ReLU", "Activations", "class", {"__call__"});
        const int r = g.addNode(relu, {});
        st[r].done = true; st[r].hasValues = true; st[r].zeroFrac = 0.97; st[r].stdev = 0.3;
        QStringList titles;
        for (const Finding &f : Analyzer::analyze(g, st))
            titles << f.kind + ":" + f.title;
        QVERIFY2(titles.join("|").contains("numerics:") && titles.join("|").contains("NaN or Inf"), qPrintable(titles.join("|")));
        QVERIFY2(titles.join("|").contains("97% zeros"), qPrintable(titles.join("|")));
    }

    void analyzerReadsTrainingCurves()
    {
        Graph g;
        const int t = g.addNode(brick("loom.Train", "Training", "function", {}), {});
        auto kinds = [&](const NodeStats &s) {
            QMap<int, NodeStats> m; m[t] = s; m[t].done = true;
            QStringList out;
            for (const Finding &f : Analyzer::analyze(g, m))
                if (f.kind == "training") out << f.title;
            return out.join("|");
        };
        NodeStats ok; ok.loss = {1, .8, .6, .5, .4, .3, .2}; QCOMPARE(kinds(ok), QString());
        NodeStats flat; flat.loss = {1, 1, .99, .98, .99, .98}; QVERIFY(kinds(flat).contains("barely moved"));
        NodeStats over; over.loss = {1, .8, .6, .5, .4, .3, .2, .1};
        over.valLoss = {1, .8, .6, .55, .7, .9, 1.1, 1.3}; QVERIFY(kinds(over).contains("overfitting"));
        NodeStats div; div.loss = {1, .5, qInf()}; QVERIFY(kinds(div).contains("NaN or Inf"));
        NodeStats unknown; unknown.loss = {qQNaN(), qQNaN(), qQNaN(), qQNaN(), qQNaN(), qQNaN()};
        unknown.metric = {.5, .6, .7, .8, .8, .9}; QCOMPARE(kinds(unknown), QString());   // estimators with no loss are not "diverged"
    }

    void promptIncludesValueStatsAndTrainingSummary()
    {
        Graph g = loadExample("training_pipeline.loom.json");
        QMap<int, NodeStats> st;
        st[3].done = true; st[3].ms = 100; st[3].type = "SGDClassifier"; st[3].params = 97;
        st[3].loss = {1.0, 0.4}; st[3].valLoss = {1.1, 0.5}; st[3].metric = {0.5, 0.9}; st[3].metricName = "accuracy";
        st[1].done = true; st[1].hasValues = true; st[1].mean = 1.5; st[1].stdev = 2; st[1].min = -1; st[1].max = 9; st[1].nan = 3;
        BrickLibrary lib;
        const QString p = LlmClient::buildPrompt(g, Analyzer::analyze(g, st), st, lib);
        QVERIFY(p.contains("training 2 epochs, loss 1 -> 0.4"));
        QVERIFY(p.contains("val_loss 1.1 -> 0.5 (best 0.5)"));
        QVERIFY(p.contains("accuracy 0.9"));
        QVERIFY(p.contains("97 parameters"));
        QVERIFY(p.contains("mean=1.5 std=2 range=[-1, 9]"));
        QVERIFY(p.contains("NaN=3"));
    }

    void builtinBricksIncludeTheTrainingFamily()
    {
        BrickLibrary lib;
        for (const char *id : {"loom.ModelInput", "loom.Model", "loom.Train", "loom.Predict"})
            QVERIFY2(lib.find(id), id);
        QCOMPARE(lib.find("loom.Train")->category, QString("Training"));
        QVERIFY(lib.find("loom.Train")->params.size() >= 6);
    }

    void customPackageIsNotPersistedToTheCache()
    {
        QTemporaryDir tmp;
        BrickLibrary lib;
        lib.setCacheDir(tmp.path() + "/.loom");
        lib.addPackage("custom", {brick("loom_custom.f", "Custom", "function", {})}, "", false);
        QVERIFY(lib.find("loom_custom.f"));
        QVERIFY(!QFile::exists(tmp.path() + "/.loom/custom.json"));
    }

    // ───────────── 0.3: history, copy/paste, tidy layout ─────────────
    static QJsonObject snap(int v) { return QJsonObject{{"v", v}}; }

    void historyUndoRedoWalksSnapshots()
    {
        History h;
        h.reset(snap(0));
        QVERIFY(!h.canUndo() && !h.canRedo());
        QVERIFY(h.commit(snap(1), "one"));
        QVERIFY(h.commit(snap(2), "two"));
        QVERIFY(!h.commit(snap(2), "no-op"));                       // unchanged state is not a step
        QCOMPARE(h.steps(), 2);
        QCOMPARE(h.undoText(), QString("two"));
        QCOMPARE(h.undo()["v"].toInt(), 1);
        QCOMPARE(h.redoText(), QString("two"));
        QCOMPARE(h.undo()["v"].toInt(), 0);
        QVERIFY(!h.canUndo());
        QCOMPARE(h.undo()["v"].toInt(), 0);                         // undo at the start is harmless
        QCOMPARE(h.redo()["v"].toInt(), 1);
        QCOMPARE(h.redo()["v"].toInt(), 2);
        QVERIFY(!h.canRedo());
    }

    void historyNewEditDropsTheRedoBranch()
    {
        History h;
        h.reset(snap(0));
        h.commit(snap(1), "a");
        h.commit(snap(2), "b");
        h.undo();
        h.undo();
        QVERIFY(h.canRedo());
        h.commit(snap(9), "c");
        QVERIFY(!h.canRedo());
        QCOMPARE(h.undo()["v"].toInt(), 0);
    }

    void historyMergesTypingIntoOneStep()
    {
        History h;
        h.reset(snap(0));
        h.commit(snap(1), "type", "param:3:k");
        h.commit(snap(2), "type", "param:3:k");
        h.commit(snap(3), "type", "param:3:k");
        QCOMPARE(h.steps(), 1);                                      // one undo reverts the whole typing session
        h.commit(snap(4), "type", "param:3:other");                  // another field: a new step
        QCOMPARE(h.steps(), 2);
        QCOMPARE(h.undo()["v"].toInt(), 3);
        QCOMPARE(h.undo()["v"].toInt(), 0);
    }

    void historyTracksTheSavedState()
    {
        History h;
        h.reset(snap(0));
        QVERIFY(h.isClean());
        h.commit(snap(1), "edit", "k");
        QVERIFY(!h.isClean());
        h.markClean();
        QVERIFY(h.isClean());
        h.commit(snap(2), "edit", "k");                              // must NOT merge into the saved state
        QCOMPARE(h.steps(), 2);
        QVERIFY(!h.isClean());
        h.undo();
        QVERIFY(h.isClean());                                        // back to exactly what is on disk
        h.undo();
        QVERIFY(!h.isClean());
        h.redo();
        QVERIFY(h.isClean());
        h.redo();                                                    // at state 2
        h.markClean();                                               // ...and save it
        h.undo();
        h.commit(snap(7), "branch");                                 // the saved state dies with the redo branch
        QVERIFY(!h.isClean());
        h.undo();
        QVERIFY(!h.isClean());                                       // nothing on this timeline matches the disk
        h.redo();
        QVERIFY(!h.isClean());
    }

    void historyBranchingFromTheSavedStateStaysReachable()
    {
        History h;
        h.reset(snap(0));
        h.commit(snap(1), "a");
        h.markClean();
        h.commit(snap(2), "b");
        h.undo();
        h.commit(snap(7), "branch");
        QVERIFY(!h.isClean());
        h.undo();
        QVERIFY(h.isClean());                                        // the saved snapshot is still below the branch
    }

    void historyHasABoundedMemory()
    {
        History h(nullptr, 5);
        h.reset(snap(0));
        for (int i = 1; i <= 20; ++i)
            h.commit(snap(i), "x");
        QVERIFY(h.steps() <= 4);
        int n = 0;
        while (h.canUndo()) { h.undo(); ++n; }
        QCOMPARE(n, h.steps());
        QVERIFY(h.current()["v"].toInt() >= 16);                     // the oldest steps were dropped, not the newest
    }

    void copyPasteKeepsEdgesSlotsAndParamsWithFreshIds()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        const int before = g.nodes().size(), edgesBefore = g.edges().size();
        const QVector<int> picked = {2, 3, 4};                       // split, scaler, transform
        const QJsonObject clip = g.subgraph(picked);
        QCOMPARE(clip["nodes"].toArray().size(), 3);
        int inner = 0;
        for (const Edge &e : g.edges())
            inner += picked.contains(e.from) && picked.contains(e.to);
        QCOMPARE(clip["edges"].toArray().size(), inner);             // only edges between the copied nodes
        const QVector<int> created = g.paste(clip, QPointF(40, 40));
        QCOMPARE(g.nodes().size(), before + 3);
        QCOMPARE(g.edges().size(), edgesBefore + inner);
        for (int id : created)
            QVERIFY(!picked.contains(id));
        QCOMPARE(g.node(created[0])->params["test_size"], QString("0.25"));
        QCOMPARE(g.node(created[0])->pos, g.node(2)->pos + QPointF(40, 40));
        bool objSlot = false;
        for (const Edge &e : g.edges())
            objSlot |= e.slot == -2 && created.contains(e.from) && created.contains(e.to);
        QVERIFY(objSlot);                                            // the "object" edge survives the copy
        bool ok = false;
        g.topoOrder(&ok);
        QVERIFY(ok);
    }

    void tidyLayoutMakesEdgesPointRightAndAvoidsOverlap()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        for (Node &n : g.nodes())                                    // scramble
            n.pos = QPointF((n.id * 37) % 11 * 10, (n.id * 53) % 7 * 10);
        QVERIFY(g.autoLayout());
        for (const Edge &e : g.edges())
            QVERIFY(g.node(e.from)->pos.x() < g.node(e.to)->pos.x());
        QSet<QPair<int, int>> cells;
        for (const Node &n : g.nodes()) {
            const auto cell = qMakePair(qRound(n.pos.x()), qRound(n.pos.y()));
            QVERIFY2(!cells.contains(cell), "two bricks on the same spot");
            cells.insert(cell);
        }
        QMap<int, QPointF> first;
        for (const Node &n : g.nodes()) first[n.id] = n.pos;
        g.autoLayout();                                              // idempotent
        for (const Node &n : g.nodes())
            QVERIFY(QLineF(first[n.id], n.pos).length() < 0.01);
    }

    void tidyLayoutKeepsTheGraphWhereItWasAndRefusesCycles()
    {
        Graph g = loadExample("clean_pipeline.loom.json");
        QPointF c0;
        for (const Node &n : g.nodes()) c0 += n.pos;
        c0 /= g.nodes().size();
        g.autoLayout();
        QRectF box;
        bool first = true;
        for (const Node &n : g.nodes()) { box = first ? QRectF(n.pos, QSizeF(1, 1)) : box.united(QRectF(n.pos, QSizeF(1, 1))); first = false; }
        Graph orig = loadExample("clean_pipeline.loom.json");
        QRectF obox;
        first = true;
        for (const Node &n : orig.nodes()) { obox = first ? QRectF(n.pos, QSizeF(1, 1)) : obox.united(QRectF(n.pos, QSizeF(1, 1))); first = false; }
        QVERIFY(QLineF(box.center(), obox.center()).length() < 0.5);  // same centre: no jump across the canvas

        QJsonObject cyc = g.toJson();
        QJsonArray es = cyc["edges"].toArray();
        es.append(QJsonObject{{"from", 7}, {"to", 1}});
        cyc["edges"] = es;
        Graph bad = Graph::fromJson(cyc);
        const QPointF p1 = bad.node(1)->pos;
        QVERIFY(!bad.autoLayout());
        QCOMPARE(bad.node(1)->pos, p1);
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

// Drives a real MainWindow offscreen: the integration points of undo/redo, clipboard, tidy layout,
// dirty tracking and the failure view. Run with QT_QPA_PLATFORM=offscreen (ctest sets it).
#include "core/Resources.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace loom;

class MainWindowTest : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> w;

    int nodes() const { return w->m_graph.nodes().size(); }
    int edges() const { return w->m_graph.edges().size(); }

private slots:
    void init()
    {
        w = std::make_unique<MainWindow>();
        w->loadFile(QStringLiteral(LOOM_SOURCE_DIR "/examples/clean_pipeline.loom.json"));
        QCOMPARE(nodes(), 7);
        QVERIFY(w->m_history.isClean());
        QVERIFY(!w->isWindowModified());
    }
    void cleanup() { w.reset(); }

    void addingABrickIsUndoableAndMarksTheWindowModified()
    {
        w->m_scene->addBrick(*w->m_lib.find("loom.Predict"), QPointF(10, 10));
        QCOMPARE(nodes(), 8);
        QVERIFY(w->isWindowModified());
        QCOMPARE(w->m_history.undoText(), QString("Add brick"));
        QVERIFY(w->m_actUndo->text().contains("Add brick"));
        w->undo();
        QCOMPARE(nodes(), 7);
        QVERIFY(!w->isWindowModified());                             // back to exactly what was opened
        QVERIFY(!w->m_actUndo->isEnabled());
        w->redo();
        QCOMPARE(nodes(), 8);
        QVERIFY(w->isWindowModified());
    }

    void deletingBricksAndUndoingRestoresTheirConnections()
    {
        const int e0 = edges();
        w->selectNodes({3});                                         // the scaler has several connections
        w->m_scene->deleteSelection();
        QCOMPARE(nodes(), 6);
        QVERIFY(edges() < e0);
        w->undo();
        QCOMPARE(nodes(), 7);
        QCOMPARE(edges(), e0);
        QCOMPARE(w->m_graph.node(2)->params["test_size"], QString("0.25"));
        bool objectEdge = false;
        for (const Edge &e : w->m_graph.edges())
            objectEdge |= e.slot == -2;
        QVERIFY(objectEdge);                                         // slots survive the round trip
    }

    void typingInOneFieldIsASingleUndoStep()
    {
        const int steps = w->m_history.steps();
        for (const char *v : {"0.3", "0.35", "0.4"}) {
            w->m_graph.node(2)->params["test_size"] = v;
            w->commitEdit("Edit test_size", "p:2:test_size");
        }
        QCOMPARE(w->m_history.steps(), steps + 1);
        w->m_graph.node(2)->params["random_state"] = "5";
        w->commitEdit("Edit random_state", "p:2:random_state");
        QCOMPARE(w->m_history.steps(), steps + 2);
        w->undo();
        QCOMPARE(w->m_graph.node(2)->params["test_size"], QString("0.4"));
        w->undo();
        QCOMPARE(w->m_graph.node(2)->params["test_size"], QString("0.25"));
    }

    void savingMakesTheStateCleanAndUndoDirtiesItAgain()
    {
        QTemporaryDir tmp;
        w->m_scene->addBrick(*w->m_lib.find("loom.Predict"), QPointF(0, 0));
        QVERIFY(w->isWindowModified());
        w->m_path = tmp.path() + "/p.loom.json";
        QVERIFY(w->saveGraph(false));
        QVERIFY(!w->isWindowModified());
        QVERIFY(w->maybeSave());                                     // nothing to ask about
        w->undo();
        QVERIFY(w->isWindowModified());                              // differs from the saved file now
        w->redo();
        QVERIFY(!w->isWindowModified());
    }

    void copyPasteDuplicatesBricksEdgesAndParametersAsOneUndoStep()
    {
        const int e0 = edges();
        w->selectNodes({2, 3, 4});
        w->copySelection();
        w->pasteClipboard();
        QCOMPARE(nodes(), 10);
        QVERIFY(edges() > e0);
        QCOMPARE(w->m_scene->selectedNodeIds().size(), 3);           // the pasted copies are selected
        for (int id : w->m_scene->selectedNodeIds())
            QVERIFY(id > 7);
        w->pasteClipboard();                                         // a second paste does not stack on the first
        QCOMPARE(nodes(), 13);
        w->undo();
        QCOMPARE(nodes(), 10);
        w->undo();
        QCOMPARE(nodes(), 7);
        QCOMPARE(edges(), e0);
    }

    void duplicateAndSelectAll()
    {
        w->selectAll();
        QCOMPARE(w->m_scene->selectedNodeIds().size(), 7);
        w->duplicateSelection();
        QCOMPARE(nodes(), 14);
        w->undo();
        QCOMPARE(nodes(), 7);
    }

    void pastingGarbageDoesNothing()
    {
        QGuiApplication::clipboard()->setText("just some text");
        w->pasteClipboard();
        QCOMPARE(nodes(), 7);
    }

    void tidyLayoutIsUndoable()
    {
        QMap<int, QPointF> before;
        for (Node &n : w->m_graph.nodes()) {
            n.pos = QPointF((n.id * 37) % 11 * 10, (n.id * 53) % 7 * 10);
            before[n.id] = n.pos;
        }
        w->m_scene->rebuild();
        w->commitEdit("Scramble");
        w->tidyLayout();
        for (const Edge &e : w->m_graph.edges())
            QVERIFY(w->m_graph.node(e.from)->pos.x() < w->m_graph.node(e.to)->pos.x());
        QCOMPARE(w->m_history.undoText(), QString("Tidy layout"));
        w->undo();
        for (const Node &n : w->m_graph.nodes())
            QVERIFY(QLineF(before[n.id], n.pos).length() < 0.01);
    }

    void movingBricksCreatesAnUndoStepWithTheOldPosition()
    {
        const QPointF p0 = w->m_graph.node(4)->pos;
        w->m_scene->nodeItem(4)->setPos(p0 + QPointF(100, 50));
        w->commitEdit("Move");
        QVERIFY(w->isWindowModified());
        w->undo();
        QCOMPARE(w->m_graph.node(4)->pos, p0);
        QCOMPARE(w->m_scene->nodeItem(4)->pos(), p0);               // the canvas follows the model
    }

    void resultsOfRemovedBricksAreForgotten()
    {
        w->m_stats[3].done = true;
        w->m_shown[3].done = true;
        w->selectNodes({3});
        w->m_scene->deleteSelection();
        QVERIFY(!w->m_stats.contains(3));                            // a later brick that reuses id 3 must not inherit it
        QVERIFY(!w->m_shown.contains(3));
    }

    void aFailedBrickIsSelectedAndExplained()
    {
        w->m_stats[5].error = "ValueError: boom";
        w->m_stats[5].preview = "Traceback (most recent call last):\n  ...";
        MainWindow::Step st(MainWindow::Step::Fail);
        st.a = 5;
        st.msg = "ValueError: boom";
        st.trace = w->m_stats[5].preview;
        w->applyStep(st);
        QCOMPARE(w->m_selected, 5);
        QVERIFY(w->m_scene->nodeItem(5)->toolTip().contains("Error: ValueError: boom"));
        QVERIFY(w->m_runLog->toPlainText().contains("Traceback"));
        QVERIFY(w->m_shown[5].error.contains("boom"));
    }

    void cachedResultsKeepTheirRealCostInTheTimelineAndBadge()
    {
        NodeStats st;
        st.done = true; st.ms = 0.1; st.cached = true; st.origMs = 800; st.type = "ndarray"; st.shape = "(3, 4)";
        w->m_stats[3] = st;
        MainWindow::Step d(MainWindow::Step::Done);
        d.a = 3;
        d.stats = st;
        w->applyStep(d);
        QCOMPARE(w->m_shown[3].cost(), 800.0);
        QVERIFY(w->m_scene->nodeItem(3)->toolTip().contains("Reused from the cache"));
    }

    void alwaysRerunIsAnUndoableEdit()
    {
        w->m_graph.node(3)->noCache = true;
        w->m_scene->nodeItem(3)->setNoCache(true);
        w->commitEdit("Always re-run StandardScaler");
        QVERIFY(w->isWindowModified());
        w->undo();
        QVERIFY(!w->m_graph.node(3)->noCache);
        w->redo();
        QVERIFY(w->m_graph.node(3)->noCache);
    }

    void stopWithNothingRunningIsHarmless()
    {
        w->stopRun();
        QVERIFY(w->m_actRun->isEnabled());
        QVERIFY(!w->m_stopRequested);
    }

    void onlyThePackagesOfBricksOnTheCanvasAreWarmed()
    {
        const QStringList mods = w->modulesToWarm();
        QVERIFY(mods.contains("sklearn"));
        QVERIFY(mods.contains("sklearn.preprocessing"));
        QVERIFY(!mods.contains("loom"));                              // built-in glue needs no import
        QVERIFY(!mods.contains("torch"));                             // not on the canvas, so not loaded
    }

    void aRunLevelErrorWithoutABrickOnlyLogs()
    {
        MainWindow::Step st(MainWindow::Step::Fail);
        st.a = -1;
        st.msg = "custom code: SyntaxError";
        w->applyStep(st);                                            // must not crash on id -1
        QVERIFY(w->m_runLog->toPlainText().contains("SyntaxError"));
    }

    void newPipelineStartsAClearHistory()
    {
        w->m_scene->addBrick(*w->m_lib.find("loom.Predict"), QPointF(0, 0));
        w->m_history.markClean();                                    // pretend it was saved, so no dialog
        w->newGraph();
        QCOMPARE(nodes(), 0);
        QVERIFY(!w->m_history.canUndo());
        QVERIFY(!w->isWindowModified());
    }

    void heatRampGetsBrighterMonotonicallySoItWorksWithoutColour()
    {
        // Perceived brightness (Rec. 709 luma) must rise steadily: that is what stays readable with any colour vision.
        auto luma = [](const QColor &c) { return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF(); };
        double prev = -1;
        for (int i = 0; i <= 40; ++i) {
            const double l = luma(heatColor(i / 40.0));
            QVERIFY2(l >= prev - 1e-9, "heat ramp must get brighter as the value grows");
            prev = l;
        }
        QVERIFY(luma(heatColor(1.0)) - luma(heatColor(0.0)) > 0.6);
        QCOMPARE(heatColor(-3), heatColor(0));                       // clamped
        QCOMPARE(heatColor(9), heatColor(1));
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir tmp;                                               // never touch a real user's settings or environment
    qputenv("LOOM_ENV_DIR", (tmp.path() + "/no-env").toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path() + "/settings");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("loom-tests");
    QApplication::setApplicationName("loom-gui-tests");
    loomInitResources();
    MainWindowTest t;
    return QTest::qExec(&t, argc, argv);
}

#include "test_gui.moc"

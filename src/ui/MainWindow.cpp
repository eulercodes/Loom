#include "MainWindow.h"
#include "SettingsDialog.h"
#include "Theme.h"
#include <QAction>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QJsonDocument>
#include <QMenuBar>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>
#include <QUrl>

#ifndef LOOM_VERSION
#define LOOM_VERSION "0.1.0"
#endif

namespace loom {

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("Loom");
    setWindowIcon(QIcon(":/icons/loom.png"));
    resize(1500, 920);
    m_lib.setCacheDir(m_venv.envDir() + "/.loom");
    m_lib.loadCache();
    buildUi();
    buildActions();

    connect(&m_introspector, &Introspector::scanned, this,
            [this](const QString &pkg, const QVector<BrickSpec> &bricks, const QString &ver, const QStringList &errs) {
                m_lib.addPackage(pkg, bricks, ver);
                m_envPanel->setScanning(false);
                m_envPanel->appendLog(QString("Found %1 bricks in %2 %3 (%4 submodules skipped).\n")
                                          .arg(bricks.size()).arg(pkg, ver).arg(errs.size()));
                statusBar()->showMessage(QString("%1: %2 bricks added to the library").arg(pkg).arg(bricks.size()), 6000);
            });
    connect(&m_introspector, &Introspector::failed, this, [this](const QString &msg) {
        m_envPanel->setScanning(false);
        m_envPanel->appendLog(msg + "\n");
        statusBar()->showMessage("Scan failed. See the Environment log.", 8000);
    });

    connect(&m_session, &RunSession::planned, this, [this](const QVector<int> &) {});
    connect(&m_session, &RunSession::flow, this, [this](int s, int d) { Step st{Step::Flow}; st.a = s; st.b = d; enqueue(st); });
    connect(&m_session, &RunSession::nodeStarted, this, [this](int id) { Step st{Step::Start}; st.a = id; enqueue(st); });
    connect(&m_session, &RunSession::nodeDone, this, [this](int id, const NodeStats &s) {
        m_stats[id] = s;
        Step st{Step::Done};
        st.a = id;
        st.stats = s;
        enqueue(st);
    });
    connect(&m_session, &RunSession::nodeFailed, this, [this](int id, const QString &msg) {
        if (id > 0) m_stats[id].error = msg;
        Step st{Step::Fail};
        st.a = id;
        st.msg = msg;
        enqueue(st);
    });
    connect(&m_session, &RunSession::finished, this, [this](bool ok, double total) {
        Step st{Step::End};
        st.ok = ok;
        st.total = total;
        enqueue(st);
    });
    connect(&m_session, &RunSession::log, this, [this](const QString &l) { m_runLog->appendPlainText(l); });

    connect(&m_llm, &LlmClient::reply, this, [this](const QString &md) {
        m_insights->setLlmBusy(false);
        m_insights->setLlmReply(md);
    });
    connect(&m_llm, &LlmClient::failed, this, [this](const QString &msg) {
        m_insights->setLlmBusy(false);
        m_insights->setLlmError(msg);
    });

    m_player.setSingleShot(false);
    connect(&m_player, &QTimer::timeout, this, &MainWindow::drainSteps);

    QSettings s;
    restoreGeometry(s.value("ui/geometry").toByteArray());
    restoreState(s.value("ui/state").toByteArray());
    updateTitle();
    updateHint();
    statusBar()->showMessage(m_venv.exists() ? "Ready." : "Create an environment in the Environment tab to get started.");
}

void MainWindow::buildUi()
{
    m_scene = new CanvasScene(&m_graph, this);
    m_view = new CanvasView(m_scene);
    setCentralWidget(m_view);
    m_hint = new QLabel("Drag bricks from the library onto the canvas\nand connect output ports to inputs.\n\nNew here? Open File ▸ Examples.", m_view->viewport());
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_hint->setStyleSheet("color:#626b7c; font-size:15px;");
    m_view->viewport()->installEventFilter(this);

    m_libraryPanel = new LibraryPanel(&m_lib);
    m_envPanel = new EnvPanel(&m_venv);
    m_inspector = new InspectorPanel;
    m_insights = new InsightsPanel;
    m_runLog = new QPlainTextEdit;
    m_runLog->setReadOnly(true);
    m_runLog->setMaximumBlockCount(5000);
    m_runLog->setStyleSheet("font-family: monospace; font-size: 11px;");

    auto dock = [this](const QString &title, QWidget *w, Qt::DockWidgetArea area, const QString &name) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(name);
        d->setWidget(w);
        d->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
        addDockWidget(area, d);
        return d;
    };
    auto *dLib = dock("Bricks", m_libraryPanel, Qt::LeftDockWidgetArea, "dockBricks");
    auto *dEnv = dock("Environment", m_envPanel, Qt::LeftDockWidgetArea, "dockEnv");
    auto *dIns = dock("Inspector", m_inspector, Qt::RightDockWidgetArea, "dockInspector");
    auto *dInsights = dock("Insights", m_insights, Qt::RightDockWidgetArea, "dockInsights");
    auto *dLog = dock("Run log", m_runLog, Qt::BottomDockWidgetArea, "dockLog");
    m_dockInsights = dInsights;
    tabifyDockWidget(dLib, dEnv);
    tabifyDockWidget(dIns, dInsights);
    dLib->raise();
    dIns->raise();
    resizeDocks({dLib, dIns}, {340, 360}, Qt::Horizontal);
    dLog->setMaximumHeight(160);

    connect(m_libraryPanel, &LibraryPanel::addRequested, this, [this](const QString &id) {
        if (const BrickSpec *b = m_lib.find(id)) {
            const QPointF c = m_view->mapToScene(m_view->viewport()->rect().center());
            m_scene->addBrick(*b, c - QPointF(NodeItem::W / 2, NodeItem::H / 2));
        }
    });
    connect(m_view, &CanvasView::brickDropped, this, [this](const QString &id, const QPointF &p) {
        if (const BrickSpec *b = m_lib.find(id))
            m_scene->addBrick(*b, p);
    });
    connect(m_scene, &CanvasScene::graphEdited, this, &MainWindow::afterGraphChange);
    connect(m_scene, &CanvasScene::nodeSelected, this, [this](int id) {
        m_selected = id;
        m_inspector->show(&m_graph, id, m_stats.contains(id) ? &m_stats[id] : nullptr);
    });
    connect(m_inspector, &InspectorPanel::edited, this, [this] { updateTitle(); });
    connect(m_envPanel, &EnvPanel::scanRequested, this, &MainWindow::scan);
    connect(m_envPanel, &EnvPanel::environmentChanged, this, &MainWindow::onEnvChanged);
    connect(m_insights, &InsightsPanel::analyzeRequested, this, &MainWindow::analyze);
    connect(m_insights, &InsightsPanel::llmRequested, this, &MainWindow::askLlm);
    connect(m_insights, &InsightsPanel::settingsRequested, this, [this] { SettingsDialog(this).exec(); });
    connect(m_insights, &InsightsPanel::nodesFocused, this, [this](const QVector<int> &ids) {
        m_scene->clearSelection();
        for (int id : ids)
            if (auto *n = m_scene->nodeItem(id)) n->setSelected(true);
    });
}

void MainWindow::buildActions()
{
    auto *tb = addToolBar("Main");
    tb->setObjectName("mainToolbar");
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);

    auto *file = menuBar()->addMenu("&File");
    auto add = [&](QMenu *m, const QString &t, auto slot, QKeySequence ks = {}) {
        QAction *a = m->addAction(t, this, slot);
        if (!ks.isEmpty()) a->setShortcut(ks);
        return a;
    };
    QAction *aNew = add(file, "&New", [this] { newGraph(); }, QKeySequence::New);
    QAction *aOpen = add(file, "&Open…", [this] { openGraph(); }, QKeySequence::Open);
    m_exampleMenu = file->addMenu("Examples");
    for (const QString &f : QDir(":/examples").entryList({"*.json"})) {
        QString label = f;
        label.remove(".loom.json").replace('_', ' ');
        label[0] = label[0].toUpper();
        m_exampleMenu->addAction(label, this, [this, f] { loadFile(":/examples/" + f); });
    }
    QAction *aSave = add(file, "&Save", [this] { saveGraph(false); }, QKeySequence::Save);
    add(file, "Save &as…", [this] { saveGraph(true); }, QKeySequence::SaveAs);
    file->addSeparator();
    add(file, "Export &Python script…", [this] { exportPython(); });
    file->addSeparator();
    add(file, "&Quit", [this] { close(); }, QKeySequence::Quit);

    auto *runMenu = menuBar()->addMenu("&Run");
    m_actRun = add(runMenu, "&Run pipeline", [this] { run(); }, QKeySequence(Qt::CTRL | Qt::Key_R));
    m_actStop = add(runMenu, "&Stop", [this] { m_session.stop(); m_queue.clear(); m_player.stop(); m_actRun->setEnabled(true); m_actStop->setEnabled(false); },
                    QKeySequence(Qt::CTRL | Qt::Key_Period));
    m_actStop->setEnabled(false);
    add(runMenu, "&Check pipeline", [this] { analyze(); }, QKeySequence(Qt::CTRL | Qt::Key_K));

    auto *view = menuBar()->addMenu("&View");
    add(view, "&Fit to window", [this] { m_view->fitAll(); }, QKeySequence(Qt::CTRL | Qt::Key_0));

    auto *help = menuBar()->addMenu("&Help");
    add(help, "Documentation", [] { QDesktopServices::openUrl(QUrl("https://eulercodes.github.io/loom/")); });
    add(help, "Report an issue", [] { QDesktopServices::openUrl(QUrl("https://github.com/eulercodes/loom/issues")); });
    add(help, "&About Loom", [this] { showAbout(); });

    tb->addAction(aNew);
    tb->addAction(aOpen);
    tb->addAction(aSave);
    tb->addSeparator();
    tb->addAction(m_actRun);
    tb->addAction(m_actStop);
    tb->addWidget(new QLabel("  Pace "));
    m_pace = new QComboBox;
    m_pace->addItem("Live", 0);
    m_pace->addItem("Slow motion (0.5 s per step)", 500);
    m_pace->addItem("Cinematic (1.2 s per step)", 1200);
    m_pace->setCurrentIndex(1);
    m_pace->setToolTip("Replay speed of the animated data flow");
    tb->addWidget(m_pace);
    tb->addSeparator();
    tb->addAction("Fit", this, [this] { m_view->fitAll(); });
    tb->addAction("Check", this, [this] { analyze(); });
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_view->viewport() && e->type() == QEvent::Resize)
        m_hint->setGeometry(m_view->viewport()->rect());
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::updateHint() { m_hint->setVisible(m_graph.nodes().isEmpty()); m_hint->setGeometry(m_view->viewport()->rect()); }

void MainWindow::updateTitle()
{
    setWindowTitle(QString("%1 — Loom").arg(m_path.isEmpty() ? "Untitled" : QFileInfo(m_path).fileName()));
}

void MainWindow::afterGraphChange()
{
    updateHint();
    updateTitle();
}

void MainWindow::newGraph()
{
    if (!m_graph.nodes().isEmpty() &&
        QMessageBox::question(this, "New pipeline", "Discard the current pipeline?") != QMessageBox::Yes)
        return;
    m_graph.clear();
    m_stats.clear();
    m_path.clear();
    m_scene->rebuild();
    afterGraphChange();
}

void MainWindow::openGraph()
{
    const QString p = QFileDialog::getOpenFileName(this, "Open pipeline", QString(), "Loom graph (*.json)");
    if (!p.isEmpty())
        loadFile(p);
}

void MainWindow::loadFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Open", "Cannot read " + path);
        return;
    }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o["format"].toString() != "loom-graph") {
        QMessageBox::warning(this, "Open", "This is not a Loom graph file.");
        return;
    }
    m_graph = Graph::fromJson(o);
    m_stats.clear();
    m_path = path.startsWith(':') ? QString() : path;
    m_scene->rebuild();
    m_view->fitAll();
    m_insights->setFindings(currentFindings());
    afterGraphChange();
}

bool MainWindow::saveGraph(bool saveAs)
{
    QString p = m_path;
    if (p.isEmpty() || saveAs) {
        p = QFileDialog::getSaveFileName(this, "Save pipeline", "pipeline.loom.json", "Loom graph (*.json)");
        if (p.isEmpty())
            return false;
    }
    QSaveFile f(p);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, "Save", "Cannot write " + p);
        return false;
    }
    QJsonObject doc = m_graph.toJson();
    if (!m_stats.isEmpty()) {            // keep the last run so the web viewer can replay it
        QJsonObject run;
        for (auto it = m_stats.begin(); it != m_stats.end(); ++it)
            run[QString::number(it.key())] = QJsonObject{{"ms", it->ms}, {"type", it->type}, {"shape", it->shape},
                                                          {"bytes", double(it->bytes)}};
        doc["run"] = run;
    }
    f.write(QJsonDocument(doc).toJson());
    f.commit();
    m_path = p;
    updateTitle();
    statusBar()->showMessage("Saved " + p, 4000);
    return true;
}

void MainWindow::exportPython()
{
    const QString p = QFileDialog::getSaveFileName(this, "Export Python script", "pipeline.py", "Python (*.py)");
    if (p.isEmpty())
        return;
    QSaveFile f(p);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(m_graph.toPython().toUtf8());
        f.commit();
        statusBar()->showMessage("Exported " + p, 4000);
    }
}

void MainWindow::scan(const QString &module)
{
    if (!m_venv.exists()) {
        statusBar()->showMessage("Create an environment first.", 5000);
        return;
    }
    if (m_introspector.busy()) {
        m_envPanel->appendLog("A scan is already running.\n");
        return;
    }
    m_envPanel->setScanning(true, module);
    m_introspector.scan(m_venv.python(), module);
}

void MainWindow::onEnvChanged()
{
    m_lib.setCacheDir(m_venv.envDir() + "/.loom");
    m_lib.loadCache();
    m_envPanel->refreshState();
    if (m_venv.exists())
        m_venv.pipList();
}

void MainWindow::run()
{
    if (!m_venv.exists()) {
        QMessageBox::information(this, "Run", "Create a Python environment first (Environment tab).");
        return;
    }
    if (m_graph.nodes().isEmpty())
        return;
    bool acyclic = true;
    m_graph.topoOrder(&acyclic);
    if (!acyclic) {
        QMessageBox::warning(this, "Run", "The graph has a cycle.");
        return;
    }
    m_stats.clear();
    m_queue.clear();
    m_scene->resetVisuals();
    m_runLog->clear();
    m_actRun->setEnabled(false);
    m_actStop->setEnabled(true);
    statusBar()->showMessage("Running…");
    m_session.start(m_venv.python(), m_graph);
}

void MainWindow::enqueue(const Step &s)
{
    const int pace = m_pace->currentData().toInt();
    if (pace == 0) {
        applyStep(s);
        return;
    }
    m_queue.enqueue(s);
    if (!m_player.isActive()) {
        m_player.start(pace);
        drainSteps();
    }
}

void MainWindow::drainSteps()
{
    if (m_queue.isEmpty()) {
        m_player.stop();
        return;
    }
    m_player.setInterval(m_pace->currentData().toInt() > 0 ? m_pace->currentData().toInt() : 1);
    applyStep(m_queue.dequeue());
    while (!m_queue.isEmpty() && m_queue.head().type == Step::Flow)   // fan-in edges light up together
        applyStep(m_queue.dequeue());
}

void MainWindow::applyStep(const Step &s)
{
    switch (s.type) {
    case Step::Flow:
        for (EdgeItem *e : m_scene->edgesBetween(s.a, s.b))
            e->pulse();
        break;
    case Step::Start:
        if (NodeItem *n = m_scene->nodeItem(s.a)) {
            n->setState(NodeItem::Running);
            if (!m_view->viewport()->rect().contains(m_view->mapFromScene(n->sceneBoundingRect()).boundingRect()))
                m_view->ensureVisible(n, 60, 60);        // follow the action only when it leaves the screen
        }
        break;
    case Step::Done:
        if (NodeItem *n = m_scene->nodeItem(s.a)) {
            n->setState(NodeItem::Done);
            n->setStats(s.stats);
        }
        for (const Edge &e : m_graph.outputsOf(s.a))
            if (EdgeItem *ei = m_scene->edgeItemById(e.id))
                ei->setLabel(e.slot >= 0 ? QString() : (s.stats.shape.isEmpty() ? s.stats.type : s.stats.shape));
        if (s.a == m_selected)
            m_inspector->show(&m_graph, s.a, &m_stats[s.a]);
        break;
    case Step::Fail:
        if (NodeItem *n = m_scene->nodeItem(s.a))
            n->setState(NodeItem::Failed);
        m_runLog->appendPlainText("Error in brick #" + QString::number(s.a) + ": " + s.msg);
        statusBar()->showMessage("Run failed: " + s.msg, 10000);
        break;
    case Step::End: {
        emit runFinished();
        m_actRun->setEnabled(true);
        m_actStop->setEnabled(false);
        double maxMs = 0;
        for (const NodeStats &st : std::as_const(m_stats)) maxMs = qMax(maxMs, st.ms);
        for (auto it = m_stats.begin(); it != m_stats.end(); ++it)
            if (NodeItem *n = m_scene->nodeItem(it.key()))
                n->setHeat(maxMs > 0 ? it.value().ms / maxMs : 0);
        const auto findings = currentFindings();
        m_insights->setFindings(findings);
        for (const Finding &f : findings)
            if (f.severity == Finding::High) {         // surface serious problems right away
                m_dockInsights->raise();
                break;
            }
        for (const Finding &f : findings)
            if (f.kind == "bottleneck")
                for (int id : f.nodes)
                    if (NodeItem *n = m_scene->nodeItem(id)) n->setFlagged(true);
        if (s.ok)
            statusBar()->showMessage(QString("Finished in %1 ms. Heat bars show each brick's share of the slowest one.").arg(s.total, 0, 'f', 0), 10000);
        break;
    }
    }
}

QVector<Finding> MainWindow::currentFindings() { return Analyzer::analyze(m_graph, m_stats); }

void MainWindow::analyze()
{
    m_insights->setFindings(currentFindings());
    statusBar()->showMessage("Pipeline checked.", 3000);
}

void MainWindow::askLlm()
{
    if (m_graph.nodes().isEmpty()) {
        m_insights->setLlmError("Add some bricks first.");
        return;
    }
    const auto findings = currentFindings();
    m_insights->setFindings(findings);
    m_insights->setLlmBusy(true);
    m_llm.review(LlmClient::buildPrompt(m_graph, findings, m_stats, m_lib));
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle("About Loom");
    box.setIconPixmap(QPixmap(":/icons/logo.png").scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    box.setText(QString("<b>Loom %1</b><br>Weave ML pipelines from any Python package.<br><br>"
                        "© Ehsan Asgharzadeh, MIT licence<br>"
                        "<a href='https://github.com/eulercodes/loom'>github.com/eulercodes/loom</a>").arg(LOOM_VERSION));
    box.exec();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    m_session.stop();
    QSettings s;
    s.setValue("ui/geometry", saveGeometry());
    s.setValue("ui/state", saveState());
    QMainWindow::closeEvent(e);
}

} // namespace loom

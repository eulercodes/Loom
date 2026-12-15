#include "MainWindow.h"
#include "SettingsDialog.h"
#include "Theme.h"
#include <QAction>
#include <QClipboard>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QMenuBar>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>
#include <QUrl>

#ifndef LOOM_VERSION
#define LOOM_VERSION "0.2.0"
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
    connect(&m_history, &History::changed, this, [this] {
        updateEditActions();
        updateTitle();
    });
    m_history.reset(m_graph.toJson());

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

    connect(&m_session, &RunSession::flow, this, [this](int s, int d) { Step st{Step::Flow}; st.a = s; st.b = d; enqueue(st); });
    connect(&m_session, &RunSession::nodeStarted, this, [this](int id) { Step st{Step::Start}; st.a = id; enqueue(st); });
    connect(&m_session, &RunSession::nodeDone, this, [this](int id, const NodeStats &s) {
        NodeStats ns = s;
        if (m_stats.contains(id)) {                       // keep the training curve streamed before "done"
            const NodeStats &old = m_stats[id];
            ns.loss = old.loss;
            ns.valLoss = old.valLoss;
            ns.metric = old.metric;
            ns.metricName = old.metricName;
            ns.epochs = old.epochs;
        }
        m_stats[id] = ns;
        Step st{Step::Done};
        st.a = id;
        st.stats = ns;
        enqueue(st);
    });
    connect(&m_session, &RunSession::progress, this, [this](int id, const TrainPoint &p) {
        NodeStats &ns = m_stats[id];
        ns.loss << p.loss;
        ns.valLoss << p.valLoss;
        ns.metric << p.metric;
        ns.metricName = p.metricName;
        ns.epochs = p.epochs;
        Step st{Step::Progress};
        st.a = id;
        st.pt = p;
        enqueue(st);
    });
    connect(&m_session, &RunSession::nodeFailed, this, [this](int id, const QString &msg, const QString &trace) {
        if (id > 0) {
            NodeStats &ns = m_stats[id];
            ns.done = false;
            ns.error = msg;
            ns.preview = trace;                           // the traceback shows in the Data tab of the failed brick
        }
        Step st{Step::Fail};
        st.a = id;
        st.msg = msg;
        st.trace = trace;
        enqueue(st);
    });
    connect(&m_session, &RunSession::finished, this, [this](bool ok, double total) {
        Step st{Step::End};
        st.ok = ok;
        st.total = total;
        st.wall = m_wall.isValid() ? m_wall.nsecsElapsed() / 1e6 : 0;
        st.stopped = m_wasCancelled;
        m_wasCancelled = false;
        enqueue(st);
    });
    connect(&m_session, &RunSession::cacheInfo, this, [this](const CacheInfo &ci) { m_cacheInfo = ci; });
    connect(&m_session, &RunSession::cancelled, this, [this] { m_wasCancelled = true; });
    connect(&m_session, &RunSession::workerStopped, this, [this](const QString &why) {
        if (why.startsWith("exit code") || why.startsWith("could not"))
            statusBar()->showMessage("The Python worker stopped (" + why + "). It starts again on the next run; the result cache was lost.", 10000);
    });
    connect(&m_venv, &VenvManager::finished, this, [this](bool ok, const QString &what) {
        if (ok && (what == "install" || what == "create")) {      // new packages: fresh imports, empty cache
            m_session.restartWorker();
            m_warmTimer.start();
        }
    });
    m_warmTimer.setSingleShot(true);
    m_warmTimer.setInterval(1500);
    connect(&m_warmTimer, &QTimer::timeout, this, &MainWindow::warmWorker);
    connect(&m_introspector, &Introspector::codeParsed, this, &MainWindow::onCodeParsed);
    connect(&m_introspector, &Introspector::modelGraph, this, [this](const QJsonObject &g) {
        loadGraphObject(g, QString());
        const QJsonObject mm = m_graph.meta["model"].toObject();
        statusBar()->showMessage(QString("%1: %2 operators, %3 parameters. Press Run to trace it with real timings.")
                                     .arg(QFileInfo(mm["path"].toString()).fileName()).arg(mm["ops"].toInt()).arg(formatCount(qint64(mm["params"].toDouble()))), 12000);
        emit modelLoaded();
    });
    connect(&m_introspector, &Introspector::modelFailed, this, [this](const QString &msg) {
        if (msg.contains("pip install") || msg.contains("No module named")) {
            if (QMessageBox::question(this, "Open model", "Reading ONNX models needs onnx, onnxruntime and numpy in the Loom environment.\n\nInstall them now?") == QMessageBox::Yes) {
                m_envPanel->appendLog("Installing ONNX support…\n");
                m_venv.pipInstall({"onnx", "onnxruntime", "numpy"});
            }
        } else {
            QMessageBox::warning(this, "Open model", msg);
        }
    });
    m_clockTimer.setInterval(100);
    connect(&m_clockTimer, &QTimer::timeout, this, &MainWindow::updateClock);
    m_codeDebounce.setSingleShot(true);
    m_codeDebounce.setInterval(700);
    connect(&m_codeDebounce, &QTimer::timeout, this, &MainWindow::requestCodeParse);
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
    restoreState(s.value("ui/state").toByteArray(), 2);   // bump when docks change: an old layout would override the new one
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
    m_timeline = new TimelinePanel;
    m_code = new CodePanel;
    m_dockTimeline = dock("Timeline", m_timeline, Qt::BottomDockWidgetArea, "dockTimeline");
    m_dockCode = dock("Code", m_code, Qt::BottomDockWidgetArea, "dockCode");
    m_dockLog = dock("Run log", m_runLog, Qt::BottomDockWidgetArea, "dockLog");
    m_dockInsights = dInsights;
    m_dockInspector = dIns;
    tabifyDockWidget(m_dockTimeline, m_dockCode);
    tabifyDockWidget(m_dockCode, m_dockLog);
    m_dockTimeline->raise();
    tabifyDockWidget(dLib, dEnv);
    tabifyDockWidget(dIns, dInsights);
    dLib->raise();
    dIns->raise();
    resizeDocks({dLib, dIns}, {340, 360}, Qt::Horizontal);
    resizeDocks({m_dockTimeline}, {230}, Qt::Vertical);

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
    connect(m_scene, &CanvasScene::graphEdited, this, [this](const QString &what) {
        reapplyVisuals();                                  // edits may rebuild the scene
        commitEdit(what);
        afterGraphChange();
    });
    connect(m_scene, &CanvasScene::nodesMoved, this, [this] { commitEdit("Move"); });
    connect(m_scene, &CanvasScene::nodeSelected, this, [this](int id) {
        m_selected = id;
        m_inspector->show(&m_graph, id, &m_shown);
    });
    connect(m_timeline, &TimelinePanel::nodeActivated, this, [this](int id) { selectNode(id); });
    connect(m_code, &CodePanel::codeEdited, this, [this](const QString &code) {
        m_graph.customCode = code;
        m_codeDebounce.start();
        commitEdit("Edit code", "code");
    });
    connect(m_code, &CodePanel::updateRequested, this, &MainWindow::requestCodeParse);
    connect(m_inspector, &InspectorPanel::edited, this, [this](int id, const QString &param) {
        commitEdit("Edit " + param, QString("p:%1:%2").arg(id).arg(param));     // typing in one field is one undo step
    });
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
    add(file, "Open &model (ONNX)…", [this] { openModel(); }, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    QAction *aSave = add(file, "&Save", [this] { saveGraph(false); }, QKeySequence::Save);
    add(file, "Save &as…", [this] { saveGraph(true); }, QKeySequence::SaveAs);
    file->addSeparator();
    add(file, "Export &Python script…", [this] { exportPython(); });
    file->addSeparator();
    add(file, "&Quit", [this] { close(); }, QKeySequence::Quit);

    auto *editMenu = menuBar()->addMenu("&Edit");
    // These shortcuts only fire while the canvas has focus, so they never steal Ctrl+Z / C / V from text fields.
    auto editAction = [&](const QString &text, auto slot, const QList<QKeySequence> &keys = {}) {
        auto *a = new QAction(text, this);
        a->setShortcuts(keys);
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        m_view->addAction(a);
        editMenu->addAction(a);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };
    m_actUndo = editAction("Undo", [this] { undo(); }, {QKeySequence(Qt::CTRL | Qt::Key_Z)});
    m_actRedo = editAction("Redo", [this] { redo(); }, {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    editMenu->addSeparator();
    editAction("Copy", [this] { copySelection(); }, {QKeySequence(Qt::CTRL | Qt::Key_C)});
    editAction("Paste", [this] { pasteClipboard(); }, {QKeySequence(Qt::CTRL | Qt::Key_V)});
    editAction("Duplicate", [this] { duplicateSelection(); }, {QKeySequence(Qt::CTRL | Qt::Key_D)});
    editAction("Delete", [this] { m_scene->deleteSelection(); });
    editMenu->addSeparator();
    editAction("Select all", [this] { selectAll(); }, {QKeySequence(Qt::CTRL | Qt::Key_A)});
    auto *tidy = editMenu->addAction("Tidy layout", this, [this] { tidyLayout(); });
    tidy->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    updateEditActions();

    auto *runMenu = menuBar()->addMenu("&Run");
    m_actRun = add(runMenu, "&Run pipeline", [this] { run(); }, QKeySequence(Qt::CTRL | Qt::Key_R));
    m_actStop = add(runMenu, "&Stop", [this] { stopRun(); },
                    QKeySequence(Qt::CTRL | Qt::Key_Period));
    m_actStop->setEnabled(false);
    m_actReplay = add(runMenu, "Re&play last run", [this] { replay(); }, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    add(runMenu, "Re-run &everything", [this] { run(true); }, QKeySequence(Qt::CTRL | Qt::Key_F5))
        ->setToolTip("Ignore reused results and run every brick again");
    add(runMenu, "Clear result &cache", [this] { m_session.clearCache(); statusBar()->showMessage("Result cache cleared.", 4000); });
    add(runMenu, "Restart &Python", [this] {
        m_session.restartWorker();
        m_warmTimer.start();
        statusBar()->showMessage("Python restarted: fresh imports and an empty cache.", 4000);
    });
    m_actWarm = runMenu->addAction("Keep Python &warm");
    m_actWarm->setCheckable(true);
    m_actWarm->setChecked(QSettings().value("worker/prewarm", true).toBool());
    m_actWarm->setToolTip("Import the packages your bricks use while you work, so the first run starts fast");
    connect(m_actWarm, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("worker/prewarm", on);
        if (on)
            m_warmTimer.start();
    });
    runMenu->addSeparator();
    add(runMenu, "&Check pipeline", [this] { analyze(); }, QKeySequence(Qt::CTRL | Qt::Key_K));
    runMenu->addSeparator();
    add(runMenu, "Model input &shape…", [this] { setModelShape(); });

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
    tb->addAction(m_actUndo);
    tb->addAction(m_actRedo);
    tb->addSeparator();
    tb->addAction(m_actRun);
    tb->addAction(m_actStop);
    tb->addAction(m_actReplay);
    m_clock = new QLabel("  ⏱ –  ");
    m_clock->setToolTip("Compute time (inside Python) and wall-clock time of the last run");
    m_clock->setStyleSheet("font-family: monospace; color:#9AA4B6;");
    tb->addWidget(m_clock);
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
    setWindowTitle(QString("%1[*] — Loom").arg(m_path.isEmpty() ? "Untitled" : QFileInfo(m_path).fileName()));
    setWindowModified(!m_history.isClean());
}

void MainWindow::afterGraphChange()
{
    updateHint();
    updateTitle();
}

void MainWindow::newGraph()
{
    if (!maybeSave())
        return;
    m_graph.clear();
    m_stats.clear();
    m_shown.clear();
    m_path.clear();
    m_scene->rebuild();
    m_code->setCode(QString());
    m_lib.removePackage("custom");
    m_timeline->clear();
    m_clock->setText("  ⏱ –  ");
    m_history.reset(m_graph.toJson());
    afterGraphChange();
}

bool MainWindow::maybeSave()
{
    if (m_history.isClean())
        return true;
    QMessageBox box(QMessageBox::Question, "Unsaved changes",
                    QString("Save changes to %1?").arg(m_path.isEmpty() ? "this pipeline" : QFileInfo(m_path).fileName()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Save);
    box.setInformativeText("Your changes will be lost if you don't save them.");
    switch (box.exec()) {
    case QMessageBox::Save: return saveGraph(false);
    case QMessageBox::Discard: return true;
    default: return false;
    }
}

void MainWindow::openGraph()
{
    if (!maybeSave())
        return;
    const QString p = QFileDialog::getOpenFileName(this, "Open pipeline", QString(), "Loom graph (*.json)");
    if (!p.isEmpty())
        loadFile(p);
}

void MainWindow::loadFile(const QString &path)
{
    if (!maybeSave())
        return;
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
    loadGraphObject(o, path.startsWith(':') ? QString() : path);
}

void MainWindow::loadGraphObject(const QJsonObject &o, const QString &path)
{
    m_session.stop();
    m_queue.clear();
    m_player.stop();
    m_graph = Graph::fromJson(o);
    m_stats.clear();
    m_shown.clear();
    for (const QString &k : o["run"].toObject().keys())            // a saved run: ready to replay
        m_stats[k.toInt()] = NodeStats::fromJson(o["run"].toObject()[k].toObject());
    m_path = path;
    m_scene->rebuild();
    for (auto it = m_stats.begin(); it != m_stats.end(); ++it) {
        m_shown[it.key()] = it.value();
        if (NodeItem *n = m_scene->nodeItem(it.key())) {
            n->setState(NodeItem::Done);
            n->setStats(it.value());
        }
    }
    applyHeat();
    m_computeMs = 0;
    m_wallMs = 0;
    for (const NodeStats &st : std::as_const(m_stats))
        m_computeMs += st.ms;
    m_clock->setText(m_stats.isEmpty() ? "  ⏱ –  " : QString("  Σ %1 (recorded)  ").arg(formatMs(m_computeMs)));
    m_code->setCode(m_graph.customCode);
    requestCodeParse();
    fitView();
    m_insights->setFindings(currentFindings());
    refreshTimeline();
    m_inspector->show(&m_graph, 0, &m_shown);
    m_history.reset(m_graph.toJson());              // a freshly opened pipeline is the clean baseline
    m_cacheInfo = CacheInfo();
    m_warmTimer.start();
    m_pasteCount = 0;
    afterGraphChange();
}

void MainWindow::openModel()
{
    if (!maybeSave())
        return;
    if (!m_venv.exists()) {
        QMessageBox::information(this, "Open model", "Create a Python environment first (Environment tab). ONNX support is installed into it on demand.");
        return;
    }
    const QString p = QFileDialog::getOpenFileName(this, "Open model", QString(), "ONNX models (*.onnx)");
    if (!p.isEmpty())
        openModelFile(p);
}

void MainWindow::openModelFile(const QString &path)
{
    statusBar()->showMessage("Reading " + QFileInfo(path).fileName() + "…");
    m_introspector.inspectModel(m_venv.python(), path);
}

void MainWindow::setModelShape()
{
    if (!m_graph.isModelView()) {
        statusBar()->showMessage("Open a model first (File ▸ Open model).", 5000);
        return;
    }
    bool ok = false;
    const QString t = QInputDialog::getText(this, "Model input shape", "Comma-separated, e.g. 1,3,224,224. Empty uses the model's own shape (dynamic dimensions become 1).",
                                            QLineEdit::Normal, m_graph.meta["shape"].toString(), &ok);
    if (ok)
        m_graph.meta["shape"] = t.trimmed();
}

void MainWindow::requestCodeParse()
{
    if (m_graph.customCode.trimmed().isEmpty()) {
        m_lib.removePackage("custom");
        m_code->showResult(0, {});
        return;
    }
    const QString py = m_venv.exists() ? m_venv.python() : VenvManager::findBasePythons().value(0);
    if (py.isEmpty()) {
        m_code->showResult(0, {{1, "No Python found to read the code with."}});
        return;
    }
    m_introspector.scanCode(py, m_graph.customCode);
}

void MainWindow::onCodeParsed(const QVector<BrickSpec> &bricks, const QVector<CodeError> &errors)
{
    m_code->showResult(bricks.size(), errors);
    if (!errors.isEmpty())                       // keep the last good bricks while the code is mid-edit
        return;
    if (bricks.isEmpty())
        m_lib.removePackage("custom");
    else
        m_lib.addPackage("custom", bricks, QString(), false);
    for (Node &n : m_graph.nodes())              // refresh bricks already on the canvas (new parameters etc.)
        if (n.brick.package == "custom")
            if (const BrickSpec *b = m_lib.find(n.brick.id))
                n.brick = *b;
    if (m_selected)
        m_inspector->show(&m_graph, m_selected, &m_shown);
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
            run[QString::number(it.key())] = it->toJson();
        doc["run"] = run;
    }
    f.write(QJsonDocument(doc).toJson());
    f.commit();
    m_path = p;
    m_history.markClean();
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
    m_session.restartWorker();                           // another environment: another interpreter and packages
    m_lib.setCacheDir(m_venv.envDir() + "/.loom");
    m_lib.loadCache();
    m_envPanel->refreshState();
    if (m_venv.exists())
        m_venv.pipList();
}

void MainWindow::run(bool fresh)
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
    m_shown.clear();
    m_queue.clear();
    m_stopRequested = m_wasCancelled = false;
    m_cacheInfo = CacheInfo();
    m_scene->resetVisuals();
    m_runLog->clear();
    m_timeline->clear();
    m_computeMs = m_wallMs = 0;
    m_actRun->setEnabled(false);
    m_actStop->setEnabled(true);
    m_wall.start();
    m_clockTimer.start();
    statusBar()->showMessage("Running…");
    if (m_graph.isModelView()) {                      // trace the model with ONNX Runtime
        QString mp = m_graph.meta["model"].toObject()["path"].toString();
        if (QFileInfo(mp).isRelative() && !m_path.isEmpty())
            mp = QFileInfo(m_path).dir().filePath(mp);
        if (!QFileInfo::exists(mp) && QFile::exists(":/examples/" + QFileInfo(mp).fileName())) {   // bundled example
            const QString tmp = Introspector::scratchDir() + "/" + QFileInfo(mp).fileName();
            QFile::remove(tmp);
            QFile::copy(":/examples/" + QFileInfo(mp).fileName(), tmp);
            mp = tmp;
        }
        if (!QFileInfo::exists(mp)) {
            QMessageBox::information(this, "Run", "The model file was not found:\n" + mp + "\n\nOpen it with File ▸ Open model.");
            m_actRun->setEnabled(true);
            m_actStop->setEnabled(false);
            m_clockTimer.stop();
            return;
        }
        m_session.startTrace(m_venv.python(), mp, m_graph.meta["shape"].toString());
    } else {
        m_session.start(m_venv.python(), m_graph, fresh);
    }
}

void MainWindow::replay()
{
    if (m_stats.isEmpty()) {
        statusBar()->showMessage("Nothing to replay yet. Run the pipeline first, or open a saved one that contains a run.", 6000);
        return;
    }
    m_queue.clear();
    m_player.stop();
    m_shown.clear();
    m_cacheInfo = CacheInfo();
    m_scene->resetVisuals();
    m_timeline->clear();
    bool ok = true;
    double sum = 0;
    for (int id : m_graph.topoOrder(&ok)) {
        if (!m_stats.contains(id))
            continue;
        for (const Edge &e : m_graph.inputsOf(id))
            if (m_stats.contains(e.from)) {
                Step f{Step::Flow};
                f.a = e.from;
                f.b = id;
                enqueue(f);
            }
        Step st{Step::Start};
        st.a = id;
        enqueue(st);
        Step d{Step::Done};
        d.a = id;
        d.stats = m_stats[id];
        sum += d.stats.ms;
        enqueue(d);
    }
    Step end{Step::End};
    end.total = sum;
    enqueue(end);
}

void MainWindow::stopRun()
{
    if (!m_session.running()) {                           // nothing running: just stop a replay
        m_queue.clear();
        m_player.stop();
        m_actRun->setEnabled(true);
        m_actStop->setEnabled(false);
        return;
    }
    if (m_stopRequested) {                                // second press: do not wait for the current brick
        m_session.kill();
        return;
    }
    m_stopRequested = true;
    m_session.cancel();                                   // cooperative: between bricks and between training epochs
    statusBar()->showMessage("Stopping after the current brick… press Stop again to force it.", 8000);
    QTimer::singleShot(6000, this, [this] {
        if (m_stopRequested && m_session.running())
            m_session.kill();
    });
}

QStringList MainWindow::modulesToWarm() const
{
    QSet<QString> mods;
    for (const Node &n : m_graph.nodes()) {
        const QString pkg = n.brick.package;
        if (pkg.isEmpty() || pkg == "loom" || pkg == "custom" || pkg == "onnx")
            continue;
        mods.insert(pkg);
        if (!n.brick.module.isEmpty())
            mods.insert(n.brick.module);
    }
    QStringList out(mods.begin(), mods.end());
    out.sort();
    return out;
}

void MainWindow::warmWorker()
{
    if (!m_actWarm || !m_actWarm->isChecked() || !m_venv.exists() || m_session.running())
        return;
    m_session.warm(m_venv.python(), modulesToWarm());
}

void MainWindow::updateClock()
{
    if (m_session.running() && m_wall.isValid())
        m_clock->setText(QString("  ⏱ %1  ").arg(formatMs(m_wall.nsecsElapsed() / 1e6)));
}

void MainWindow::refreshTimeline() { m_timeline->refresh(m_graph, m_shown, m_computeMs, m_wallMs, m_cacheInfo); }

void MainWindow::applyHeat()
{
    double maxMs = 0;
    for (const NodeStats &st : std::as_const(m_stats))
        maxMs = qMax(maxMs, st.ms);
    for (auto it = m_stats.begin(); it != m_stats.end(); ++it)
        if (NodeItem *n = m_scene->nodeItem(it.key()))
            n->setHeat(maxMs > 0 ? it.value().ms / maxMs : 0);
}

void MainWindow::commitEdit(const QString &what, const QString &mergeKey)
{
    pruneStats();
    m_history.commit(m_graph.toJson(), what, mergeKey);
    m_warmTimer.start();                                  // idle for a moment: get the packages these bricks need imported
}

void MainWindow::pruneStats()
{
    for (auto *m : {&m_stats, &m_shown})
        for (auto it = m->begin(); it != m->end();)
            it = m_graph.node(it.key()) ? std::next(it) : m->erase(it);
}

void MainWindow::reapplyVisuals()
{
    for (auto it = m_shown.begin(); it != m_shown.end(); ++it)
        if (NodeItem *n = m_scene->nodeItem(it.key())) {
            if (!it->error.isEmpty()) {
                n->setError(it->error);
                continue;
            }
            n->setState(NodeItem::Done);
            n->setStats(it.value());
            for (const Edge &e : m_graph.outputsOf(it.key()))
                if (EdgeItem *ei = m_scene->edgeItemById(e.id))
                    ei->setLabel(e.slot >= 0 ? QString() : (it->shape.isEmpty() ? it->type : it->shape));
        }
    applyHeat();
}

void MainWindow::restoreSnapshot(const QJsonObject &snap)
{
    m_graph = Graph::fromJson(snap);
    pruneStats();
    m_scene->rebuild();                                    // clears the selection, which also resets the Inspector
    reapplyVisuals();
    if (m_code->code() != m_graph.customCode) {
        m_code->setCode(m_graph.customCode);
        requestCodeParse();
    }
    refreshTimeline();
    afterGraphChange();
}

void MainWindow::undo()
{
    if (!m_history.canUndo())
        return;
    const QString what = m_history.undoText();
    restoreSnapshot(m_history.undo());
    statusBar()->showMessage("Undid: " + what, 3000);
}

void MainWindow::redo()
{
    if (!m_history.canRedo())
        return;
    const QString what = m_history.redoText();
    restoreSnapshot(m_history.redo());
    statusBar()->showMessage("Redid: " + what, 3000);
}

void MainWindow::updateEditActions()
{
    if (!m_actUndo)
        return;
    m_actUndo->setEnabled(m_history.canUndo());
    m_actRedo->setEnabled(m_history.canRedo());
    m_actUndo->setText(m_history.canUndo() ? "Undo " + m_history.undoText() : QString("Undo"));
    m_actRedo->setText(m_history.canRedo() ? "Redo " + m_history.redoText() : QString("Redo"));
}

void MainWindow::selectNodes(const QVector<int> &ids)
{
    m_scene->clearSelection();
    for (int id : ids)
        if (NodeItem *n = m_scene->nodeItem(id))
            n->setSelected(true);
}

void MainWindow::selectAll() { m_scene->selectAllNodes(); }

void MainWindow::copySelection()
{
    const QVector<int> ids = m_scene->selectedNodeIds();
    if (ids.isEmpty())
        return;
    const QByteArray json = QJsonDocument(m_graph.subgraph(ids)).toJson(QJsonDocument::Compact);
    auto *mime = new QMimeData;                            // plain text too, so it can be pasted into an editor or a chat
    mime->setData("application/x-loom-clipboard", json);
    mime->setText(QString::fromUtf8(json));
    QGuiApplication::clipboard()->setMimeData(mime);
    m_pasteCount = 0;
    statusBar()->showMessage(QString("Copied %1 brick%2").arg(ids.size()).arg(ids.size() == 1 ? "" : "s"), 3000);
}

void MainWindow::pasteClipboard()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime)
        return;
    const QByteArray raw = mime->hasFormat("application/x-loom-clipboard") ? mime->data("application/x-loom-clipboard") : mime->text().toUtf8();
    const QJsonObject sub = QJsonDocument::fromJson(raw).object();
    if (sub["format"].toString() != "loom-clipboard" || sub["nodes"].toArray().isEmpty())
        return;
    const QVector<int> ids = m_graph.paste(sub, QPointF(40, 40) * ++m_pasteCount);
    m_scene->rebuild();
    reapplyVisuals();
    selectNodes(ids);
    commitEdit(ids.size() == 1 ? "Paste brick" : "Paste bricks");
    afterGraphChange();
}

void MainWindow::duplicateSelection()
{
    const QVector<int> ids = m_scene->selectedNodeIds();
    if (ids.isEmpty())
        return;
    const QVector<int> created = m_graph.paste(m_graph.subgraph(ids), QPointF(40, 40));
    m_scene->rebuild();
    reapplyVisuals();
    selectNodes(created);
    commitEdit("Duplicate");
    afterGraphChange();
}

void MainWindow::tidyLayout()
{
    if (m_graph.nodes().isEmpty())
        return;
    if (!m_graph.autoLayout()) {
        statusBar()->showMessage("Cannot tidy a graph that contains a cycle.", 5000);
        return;
    }
    for (const Node &n : m_graph.nodes())
        if (NodeItem *item = m_scene->nodeItem(n.id))
            item->setPos(n.pos);                           // also re-routes the connected edges
    commitEdit("Tidy layout");
    fitView();
}

void MainWindow::showPanel(const QString &name)
{
    if (name == "data") {                                  // the Data tab of the Inspector
        m_dockInspector->raise();
        m_inspector->showTab(1);
        return;
    }
    QDockWidget *d = name == "code" ? m_dockCode : name == "log" ? m_dockLog : name == "insights" ? m_dockInsights
                   : name == "inspector" ? m_dockInspector : m_dockTimeline;
    d->raise();
}

void MainWindow::tweakParam(int id, const QString &name, const QString &value)
{
    if (Node *n = m_graph.node(id)) {
        n->params[name] = value;
        commitEdit("Edit " + name, QString("p:%1:%2").arg(id).arg(name));
    }
}

void MainWindow::selectNode(int id)
{
    m_scene->clearSelection();
    if (NodeItem *n = m_scene->nodeItem(id)) {
        n->setSelected(true);
        m_view->centerOn(n);
    }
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
    while (!m_queue.isEmpty() && (m_queue.head().type == Step::Flow || m_queue.head().type == Step::Progress))
        applyStep(m_queue.dequeue());                                  // fan-in edges and epochs don't wait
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
        m_shown[s.a] = s.stats;
        if (NodeItem *n = m_scene->nodeItem(s.a)) {
            n->setState(NodeItem::Done);
            n->setStats(s.stats);
        }
        for (const Edge &e : m_graph.outputsOf(s.a))
            if (EdgeItem *ei = m_scene->edgeItemById(e.id))
                ei->setLabel(e.slot >= 0 ? QString() : (s.stats.shape.isEmpty() ? s.stats.type : s.stats.shape));
        if (s.a == m_selected)
            m_inspector->show(&m_graph, s.a, &m_shown);
        refreshTimeline();
        break;
    case Step::Progress: {
        NodeStats &sh = m_shown[s.a];
        sh.loss << s.pt.loss;
        sh.valLoss << s.pt.valLoss;
        sh.metric << s.pt.metric;
        sh.metricName = s.pt.metricName;
        sh.epochs = s.pt.epochs;
        if (NodeItem *n = m_scene->nodeItem(s.a))
            n->setProgress(QString("epoch %1/%2 · loss %3").arg(s.pt.epoch).arg(s.pt.epochs).arg(s.pt.loss, 0, 'g', 3));
        if (s.a == m_selected)
            m_inspector->show(&m_graph, s.a, &m_shown);
        break;
    }
    case Step::Fail:
        m_runLog->appendPlainText((s.a > 0 ? "Error in " + m_graph.node(s.a)->title : QString("Error")) + ": " + s.msg);
        if (!s.trace.isEmpty())
            m_runLog->appendPlainText(s.trace);
        statusBar()->showMessage("Run failed: " + s.msg, 12000);
        if (s.a > 0 && m_scene->nodeItem(s.a)) {
            m_shown[s.a] = m_stats[s.a];
            m_scene->nodeItem(s.a)->setError(s.msg);
            selectNode(s.a);                                 // take the user to the brick that failed...
            m_dockInspector->raise();
            m_inspector->show(&m_graph, s.a, &m_shown);
            m_inspector->showTab(1);                         // ...and show the message and traceback
        } else {
            m_dockLog->raise();
        }
        break;
    case Step::End: {
        emit runFinished();
        m_actRun->setEnabled(true);
        m_actStop->setEnabled(false);
        m_clockTimer.stop();
        m_computeMs = s.total;
        m_wallMs = s.wall;
        if (s.stopped)
            m_clock->setText("  ⏱ stopped  ");
        else if (s.wall > 0)
            m_clock->setText(QString("  ⏱ run %1 · wall %2%3  ").arg(formatMs(s.total), formatMs(s.wall),
                                                                     m_cacheInfo.hits > 0 ? QString(" · ⚡ saved %1").arg(formatMs(m_cacheInfo.savedMs)) : QString()));
        else
            m_clock->setText(QString("  ⏱ %1 (replay)  ").arg(formatMs(s.total)));
        m_stopRequested = false;
        applyHeat();
        refreshTimeline();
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
        if (s.stopped)
            statusBar()->showMessage("Stopped. Bricks that had finished are kept and will be reused.", 10000);
        else if (s.ok)
            statusBar()->showMessage(
                QString("Finished: this run %1, wall clock %2.%3 Heat bars show each brick's share of the pipeline's cost.")
                    .arg(formatMs(s.total), s.wall > 0 ? formatMs(s.wall) : QString("–"),
                         m_cacheInfo.hits > 0 ? QString(" ⚡ %1 of %2 bricks reused, saving %3.").arg(m_cacheInfo.hits).arg(m_cacheInfo.hits + m_cacheInfo.misses)
                                                    .arg(formatMs(m_cacheInfo.savedMs))
                                              : QString()),
                10000);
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
    if (!maybeSave()) {
        e->ignore();
        return;
    }
    m_session.shutdown();
    QSettings s;
    s.setValue("ui/geometry", saveGeometry());
    s.setValue("ui/state", saveState(2));
    QMainWindow::closeEvent(e);
}

} // namespace loom

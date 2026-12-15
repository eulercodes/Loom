#pragma once
#include "Canvas.h"
#include "CodePanel.h"
#include "DataWidgets.h"
#include "Panels.h"
#include "core/Analyzer.h"
#include "core/BrickLibrary.h"
#include "core/History.h"
#include "core/Introspector.h"
#include "core/LlmClient.h"
#include "core/RunSession.h"
#include "core/VenvManager.h"
#include <QDockWidget>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QQueue>

class MainWindowTest;

namespace loom {

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend class ::MainWindowTest;
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void loadFile(const QString &path);
    void openModelFile(const QString &path);           // ONNX: graph first, then Run traces it
    void run(bool fresh = false);                      // fresh: ignore the result cache
    void showPanel(const QString &name);               // timeline | code | data | insights | log
    void selectNode(int id);
    void tweakParam(int id, const QString &name, const QString &value);   // docs/screenshot tooling
    void setPace(int ms) { m_pace->setCurrentIndex(ms == 0 ? 0 : (ms < 800 ? 1 : 2)); }
    void fitView() { m_graph.nodes().size() > 12 ? m_view->showStart() : m_view->fitAll(); }
    void replay();
signals:
    void runFinished();
    void modelLoaded();

protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Step {
        enum Type { Flow, Start, Done, Fail, Progress, End };
        explicit Step(Type t = Flow) : type(t) {}
        Type type;
        int a = 0, b = 0;
        NodeStats stats;
        QString msg, trace;
        bool ok = true;
        double total = 0, wall = 0;
        bool stopped = false;
        TrainPoint pt;
    };

    void buildUi();
    void buildActions();
    void newGraph();
    void openGraph();
    void loadGraphObject(const QJsonObject &o, const QString &path);
    void openModel();
    void setModelShape();
    void requestCodeParse();
    void onCodeParsed(const QVector<BrickSpec> &bricks, const QVector<CodeError> &errors);
    void refreshTimeline();
    void updateClock();
    void applyHeat();
    void stopRun();
    void warmWorker();
    QStringList modulesToWarm() const;

    // editing
    void commitEdit(const QString &what, const QString &mergeKey = QString());
    void restoreSnapshot(const QJsonObject &snap);
    void undo();
    void redo();
    void copySelection();
    void pasteClipboard();
    void duplicateSelection();
    void selectAll();
    void tidyLayout();
    void selectNodes(const QVector<int> &ids);
    void reapplyVisuals();
    void pruneStats();
    void updateEditActions();
    bool maybeSave();                                  // true when it is fine to throw the current pipeline away
    bool saveGraph(bool saveAs);
    void exportPython();
    void analyze();
    void askLlm();
    void scan(const QString &module);
    void onEnvChanged();
    void enqueue(const Step &s);
    void applyStep(const Step &s);
    void drainSteps();
    void afterGraphChange();
    void updateTitle();
    void updateHint();
    void showAbout();
    QVector<Finding> currentFindings();

    Graph m_graph;
    VenvManager m_venv;
    BrickLibrary m_lib;
    Introspector m_introspector;
    RunSession m_session;
    LlmClient m_llm;
    History m_history;
    int m_pasteCount = 0;
    QAction *m_actUndo = nullptr, *m_actRedo = nullptr;
    QMap<int, NodeStats> m_stats;    // everything the run produced (analysis, saving)
    QMap<int, NodeStats> m_shown;    // what the screen has revealed so far (slow-motion replay)
    double m_computeMs = 0, m_wallMs = 0;
    CacheInfo m_cacheInfo;                           // what the last run reused
    bool m_stopRequested = false, m_wasCancelled = false;
    QTimer m_warmTimer;
    QAction *m_actWarm = nullptr;

    CanvasScene *m_scene = nullptr;
    CanvasView *m_view = nullptr;
    LibraryPanel *m_libraryPanel = nullptr;
    EnvPanel *m_envPanel = nullptr;
    InspectorPanel *m_inspector = nullptr;
    InsightsPanel *m_insights = nullptr;
    QPlainTextEdit *m_runLog = nullptr;
    TimelinePanel *m_timeline = nullptr;
    CodePanel *m_code = nullptr;
    QDockWidget *m_dockInspector = nullptr, *m_dockTimeline = nullptr, *m_dockCode = nullptr, *m_dockLog = nullptr;
    QLabel *m_clock = nullptr;
    QElapsedTimer m_wall;
    QTimer m_clockTimer, m_codeDebounce;
    QLabel *m_hint = nullptr;
    QDockWidget *m_dockInsights = nullptr;
    QComboBox *m_pace = nullptr;
    QAction *m_actRun = nullptr, *m_actStop = nullptr, *m_actReplay = nullptr;
    QMenu *m_exampleMenu = nullptr;

    QString m_path;
    int m_selected = 0;
    QQueue<Step> m_queue;
    QTimer m_player;
};

} // namespace loom

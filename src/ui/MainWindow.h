#pragma once
#include "Canvas.h"
#include "Panels.h"
#include "core/Analyzer.h"
#include "core/BrickLibrary.h"
#include "core/Introspector.h"
#include "core/LlmClient.h"
#include "core/RunSession.h"
#include "core/VenvManager.h"
#include <QDockWidget>
#include <QMainWindow>
#include <QQueue>

namespace loom {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void loadFile(const QString &path);
    void run();
    void setPace(int ms) { m_pace->setCurrentIndex(ms == 0 ? 0 : (ms < 800 ? 1 : 2)); }
    void fitView() { m_view->fitAll(); }
signals:
    void runFinished();

protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Step {
        enum Type { Flow, Start, Done, Fail, End };
        explicit Step(Type t = Flow) : type(t) {}
        Type type;
        int a = 0, b = 0;
        NodeStats stats;
        QString msg;
        bool ok = true;
        double total = 0;
    };

    void buildUi();
    void buildActions();
    void newGraph();
    void openGraph();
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
    QMap<int, NodeStats> m_stats;

    CanvasScene *m_scene = nullptr;
    CanvasView *m_view = nullptr;
    LibraryPanel *m_libraryPanel = nullptr;
    EnvPanel *m_envPanel = nullptr;
    InspectorPanel *m_inspector = nullptr;
    InsightsPanel *m_insights = nullptr;
    QPlainTextEdit *m_runLog = nullptr;
    QLabel *m_hint = nullptr;
    QDockWidget *m_dockInsights = nullptr;
    QComboBox *m_pace = nullptr;
    QAction *m_actRun = nullptr, *m_actStop = nullptr;
    QMenu *m_exampleMenu = nullptr;

    QString m_path;
    int m_selected = 0;
    QQueue<Step> m_queue;
    QTimer m_player;
};

} // namespace loom

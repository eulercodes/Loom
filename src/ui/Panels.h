#pragma once
#include "core/Analyzer.h"
#include "core/BrickLibrary.h"
#include "core/Graph.h"
#include "core/RunSession.h"
#include "core/VenvManager.h"
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTextBrowser>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QTreeWidget>
#include <QWidget>

namespace loom {

// ── Bricks: searchable tree  package → category → brick, draggable onto the canvas
class BrickTree : public QTreeWidget {
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
protected:
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override;
    QStringList mimeTypes() const override { return {"application/x-loom-brick"}; }
};

class LibraryPanel : public QWidget {
    Q_OBJECT
public:
    LibraryPanel(BrickLibrary *lib, QWidget *parent = nullptr);
signals:
    void addRequested(const QString &brickId);
private:
    void rebuild();
    BrickLibrary *m_lib;
    QLineEdit *m_search;
    BrickTree *m_tree;
    QLabel *m_count;
    QTimer m_debounce;
};

// ── Environment: venv, pip, scanning
class EnvPanel : public QWidget {
    Q_OBJECT
public:
    EnvPanel(VenvManager *venv, QWidget *parent = nullptr);
    void refreshState();
    void setScanning(bool on, const QString &what = {});
    void appendLog(const QString &t);
signals:
    void scanRequested(const QString &module);
    void environmentChanged();
private:
    void install();
    VenvManager *m_venv;
    QLabel *m_dir, *m_state;
    QComboBox *m_python;
    QPushButton *m_create, *m_installBtn, *m_scanBtn, *m_browse;
    QLineEdit *m_pkgs, *m_module;
    QListWidget *m_list;
    QPlainTextEdit *m_log;
    QProgressBar *m_busy;
    QStringList m_pendingScan;
};

// ── Inspector: parameters, the data a brick produced, and (for models) its weights
class HistogramWidget;
class CurveWidget;
class InspectorPanel : public QWidget {
    Q_OBJECT
public:
    InspectorPanel(QWidget *parent = nullptr);
    void show(Graph *g, int nodeId, const QMap<int, NodeStats> *stats);
    void showTab(int index) { if (m_tabs->isTabEnabled(index)) m_tabs->setCurrentIndex(index); }
signals:
    void edited(int nodeId, const QString &param);
private:
    QLabel *m_title, *m_doc, *m_summary, *m_changes;
    QTabWidget *m_tabs;
    QWidget *m_form;
    QVBoxLayout *m_formLayout;
    HistogramWidget *m_hist;
    CurveWidget *m_curve;
    QPlainTextEdit *m_preview;
    QTableWidget *m_weights;
};

// ── Insights: deterministic findings + LLM review
class InsightsPanel : public QWidget {
    Q_OBJECT
public:
    InsightsPanel(QWidget *parent = nullptr);
    void setFindings(const QVector<Finding> &f);
    void setLlmBusy(bool on);
    void setLlmReply(const QString &markdown);
    void setLlmError(const QString &msg);
signals:
    void analyzeRequested();
    void llmRequested();
    void settingsRequested();
    void nodesFocused(const QVector<int> &ids);
private:
    QTextBrowser *m_findings, *m_llm;
    QPushButton *m_ask;
    QVector<Finding> m_data;
};

} // namespace loom

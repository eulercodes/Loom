#include "Panels.h"
#include "Theme.h"
#include <QDrag>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMimeData>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>

namespace loom {

// ───────────────────────────── Library ─────────────────────────────

QMimeData *BrickTree::mimeData(const QList<QTreeWidgetItem *> &items) const
{
    if (items.isEmpty() || items.first()->data(0, Qt::UserRole).toString().isEmpty())
        return nullptr;
    auto *m = new QMimeData;
    m->setData("application/x-loom-brick", items.first()->data(0, Qt::UserRole).toString().toUtf8());
    return m;
}

LibraryPanel::LibraryPanel(BrickLibrary *lib, QWidget *parent) : QWidget(parent), m_lib(lib)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 8, 8, 8);
    m_search = new QLineEdit;
    m_search->setPlaceholderText("Search bricks: scaler, split, conv, metric…");
    m_search->setClearButtonEnabled(true);
    m_tree = new BrickTree;
    m_tree->setHeaderHidden(true);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragOnly);
    m_tree->setUniformRowHeights(true);
    m_count = new QLabel;
    m_count->setStyleSheet("color:#9AA4B6");
    l->addWidget(m_search);
    l->addWidget(m_tree, 1);
    l->addWidget(m_count);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(160);
    connect(&m_debounce, &QTimer::timeout, this, &LibraryPanel::rebuild);
    connect(m_search, &QLineEdit::textChanged, this, [this] { m_debounce.start(); });
    connect(lib, &BrickLibrary::changed, this, &LibraryPanel::rebuild);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        const QString id = it->data(0, Qt::UserRole).toString();
        if (!id.isEmpty())
            emit addRequested(id);
    });
    rebuild();
}

void LibraryPanel::rebuild()
{
    const QString q = m_search->text().trimmed();
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
    int shown = 0;
    const int cap = 1500;
    for (const QString &pkg : m_lib->packages()) {
        QMap<QString, QVector<const BrickSpec *>> byCat;
        for (const BrickSpec &b : m_lib->bricksOf(pkg))
            if (q.isEmpty() || BrickLibrary::matches(b, q))
                byCat[b.category].push_back(&b);
        if (byCat.isEmpty())
            continue;
        int n = 0;
        for (const auto &v : byCat) n += v.size();
        auto *pi = new QTreeWidgetItem(m_tree, {QString("%1  (%2)").arg(pkg).arg(n)});
        pi->setForeground(0, palette::teal);
        for (auto it = byCat.begin(); it != byCat.end(); ++it) {
            auto *ci = new QTreeWidgetItem(pi, {QString("%1  (%2)").arg(it.key()).arg(it.value().size())});
            ci->setForeground(0, categoryColor(it.key()));
            for (const BrickSpec *b : it.value()) {
                if (shown >= cap)
                    break;
                auto *bi = new QTreeWidgetItem(ci, {(b->isClass() ? "◼ " : "ƒ ") + b->name});
                bi->setData(0, Qt::UserRole, b->id);
                bi->setToolTip(0, QString("%1\n\n%2").arg(b->id, b->doc));
                bi->setFlags(bi->flags() | Qt::ItemIsDragEnabled);
                ++shown;
            }
            ci->setExpanded(!q.isEmpty());
        }
        pi->setExpanded(true);
    }
    m_tree->setUpdatesEnabled(true);
    m_count->setText(shown >= cap ? QString("Showing first %1 of %2 bricks. Refine the search.").arg(cap).arg(m_lib->count())
                                  : QString("%1 bricks shown, %2 in library").arg(shown).arg(m_lib->count()));
}

// ───────────────────────────── Environment ─────────────────────────────

EnvPanel::EnvPanel(VenvManager *venv, QWidget *parent) : QWidget(parent), m_venv(venv)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 8, 8, 8);

    m_state = new QLabel;
    m_dir = new QLabel;
    m_dir->setWordWrap(true);
    m_dir->setStyleSheet("color:#9AA4B6");
    m_browse = new QPushButton("Choose folder…");
    m_python = new QComboBox;
    m_python->addItems(VenvManager::findBasePythons());
    m_python->setEditable(true);
    m_python->setToolTip("Interpreter used to create the environment");
    m_create = new QPushButton("Create environment");
    m_create->setObjectName("primary");

    m_pkgs = new QLineEdit;
    m_pkgs->setPlaceholderText("pip packages, e.g. scikit-learn pandas");
    m_installBtn = new QPushButton("Install and scan");
    m_module = new QLineEdit;
    m_module->setPlaceholderText("import name to scan, e.g. sklearn");
    m_scanBtn = new QPushButton("Scan");
    m_list = new QListWidget;
    m_list->setToolTip("Double-click a package to scan it for bricks");
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_log->setStyleSheet("font-family: monospace; font-size: 11px;");
    m_busy = new QProgressBar;
    m_busy->setRange(0, 0);
    m_busy->setTextVisible(false);
    m_busy->hide();

    l->addWidget(m_state);
    l->addWidget(m_dir);
    auto *r1 = new QHBoxLayout;
    r1->addWidget(m_browse);
    r1->addWidget(m_python, 1);
    l->addLayout(r1);
    l->addWidget(m_create);
    l->addSpacing(6);
    l->addWidget(m_pkgs);
    l->addWidget(m_installBtn);
    auto *r2 = new QHBoxLayout;
    r2->addWidget(m_module, 1);
    r2->addWidget(m_scanBtn);
    l->addLayout(r2);
    l->addWidget(new QLabel("Installed packages"));
    l->addWidget(m_list, 2);
    l->addWidget(m_busy);
    l->addWidget(m_log, 2);

    connect(m_browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "Environment folder", m_venv->envDir());
        if (!d.isEmpty()) {
            m_venv->setEnvDir(d);
            refreshState();
            emit environmentChanged();
        }
    });
    connect(m_create, &QPushButton::clicked, this, [this] {
        const QString py = m_python->currentText().trimmed();
        if (py.isEmpty())
            appendLog("No Python found. Install Python 3.9+ and restart Loom.\n");
        else
            m_venv->create(py);
    });
    connect(m_installBtn, &QPushButton::clicked, this, &EnvPanel::install);
    connect(m_pkgs, &QLineEdit::returnPressed, this, &EnvPanel::install);
    auto scan = [this] {
        if (!m_module->text().trimmed().isEmpty())
            emit scanRequested(m_module->text().trimmed());
    };
    connect(m_scanBtn, &QPushButton::clicked, this, scan);
    connect(m_module, &QLineEdit::returnPressed, this, scan);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        emit scanRequested(VenvManager::importNameFor(it->data(Qt::UserRole).toString()));
    });
    connect(m_venv, &VenvManager::output, this, &EnvPanel::appendLog);
    connect(m_venv, &VenvManager::packagesListed, this, [this](const QVector<QPair<QString, QString>> &pk) {
        m_list->clear();
        for (const auto &p : pk) {
            if (p.first == "pip" || p.first == "setuptools" || p.first == "wheel")
                continue;
            auto *it = new QListWidgetItem(QString("%1  %2").arg(p.first, p.second));
            it->setData(Qt::UserRole, p.first);
            m_list->addItem(it);
        }
    });
    connect(m_venv, &VenvManager::finished, this, [this](bool ok, const QString &what) {
        m_busy->hide();
        refreshState();
        if (what == "create" || what == "install")
            m_venv->pipList();
        if (what == "create" && ok)
            emit environmentChanged();
        if (what == "install" && ok) {
            const QStringList todo = m_pendingScan;
            m_pendingScan.clear();
            for (const QString &m : todo)
                emit scanRequested(m);
        }
    });
    refreshState();
    if (m_venv->exists())
        m_venv->pipList();
}

void EnvPanel::install()
{
    const QStringList pk = m_pkgs->text().split(' ', Qt::SkipEmptyParts);
    if (pk.isEmpty())
        return;
    m_pendingScan.clear();
    for (const QString &p : pk)
        if (!p.startsWith('-'))
            m_pendingScan << VenvManager::importNameFor(p);
    m_busy->show();
    m_venv->pipInstall(pk);
}

void EnvPanel::refreshState()
{
    const bool ex = m_venv->exists();
    m_state->setText(ex ? "<b style='color:#3DD6C8'>● Environment ready</b>" : "<b style='color:#F2B54A'>● No environment yet</b>");
    m_dir->setText(m_venv->envDir());
    m_create->setEnabled(!ex && !m_venv->busy());
    m_installBtn->setEnabled(ex && !m_venv->busy());
    m_scanBtn->setEnabled(ex);
    m_pkgs->setEnabled(ex);
    m_module->setEnabled(ex);
}

void EnvPanel::setScanning(bool on, const QString &what)
{
    m_busy->setVisible(on);
    m_scanBtn->setEnabled(!on && m_venv->exists());
    if (on)
        appendLog(QString("Scanning %1 for bricks…\n").arg(what));
}

void EnvPanel::appendLog(const QString &t)
{
    m_log->moveCursor(QTextCursor::End);
    m_log->insertPlainText(t);
    m_log->moveCursor(QTextCursor::End);
}

// ───────────────────────────── Inspector ─────────────────────────────

InspectorPanel::InspectorPanel(QWidget *parent) : QWidget(parent)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(10, 10, 10, 10);
    m_title = new QLabel("Nothing selected");
    m_title->setStyleSheet("font-size:14px; font-weight:600");
    m_doc = new QLabel;
    m_doc->setWordWrap(true);
    m_doc->setStyleSheet("color:#9AA4B6");
    m_stats = new QLabel;
    m_stats->setWordWrap(true);
    m_form = new QWidget;
    m_formLayout = new QVBoxLayout(m_form);
    m_formLayout->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_form);
    l->addWidget(m_title);
    l->addWidget(m_doc);
    l->addWidget(m_stats);
    l->addWidget(scroll, 1);
}

void InspectorPanel::show(Graph *g, int id, const NodeStats *stats)
{
    while (QLayoutItem *it = m_formLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    Node *n = id ? g->node(id) : nullptr;
    if (!n) {
        m_title->setText("Nothing selected");
        m_doc->clear();
        m_stats->clear();
        return;
    }
    m_title->setText(n->title);
    m_doc->setText(QString("%1\n%2").arg(n->brick.id, n->brick.doc));
    m_stats->setText(stats && stats->done
                         ? QString("Last run: %1 ms → %2 %3").arg(stats->ms, 0, 'f', 1).arg(stats->type, stats->shape)
                         : QString());
    auto *form = new QFormLayout;
    auto *host = new QWidget;
    host->setLayout(form);
    for (const ParamSpec &p : n->brick.params) {
        auto *edit = new QLineEdit(n->params.value(p.name));
        edit->setPlaceholderText(p.required ? "required" : p.defaultValue);
        edit->setToolTip(p.annotation.isEmpty() ? p.name : p.name + " : " + p.annotation);
        const int nid = n->id;
        connect(edit, &QLineEdit::textEdited, this, [this, g, nid, name = p.name](const QString &v) {
            if (Node *nn = g->node(nid)) {
                if (v.isEmpty())
                    nn->params.remove(name);
                else
                    nn->params[name] = v;
                emit edited();
            }
        });
        form->addRow(p.required ? p.name + " *" : p.name, edit);
    }
    if (n->brick.params.isEmpty())
        form->addRow(new QLabel("This brick has no parameters."));
    m_formLayout->addWidget(host);
    m_formLayout->addStretch();
}

// ───────────────────────────── Insights ─────────────────────────────

InsightsPanel::InsightsPanel(QWidget *parent) : QWidget(parent)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 8, 8, 8);
    auto *row = new QHBoxLayout;
    auto *check = new QPushButton("Check pipeline");
    m_ask = new QPushButton("Ask the LLM");
    m_ask->setObjectName("primary");
    auto *cfg = new QPushButton("LLM settings…");
    row->addWidget(check);
    row->addWidget(m_ask);
    row->addWidget(cfg);
    m_findings = new QTextBrowser;
    m_findings->setOpenLinks(false);
    m_llm = new QTextBrowser;
    m_llm->setOpenExternalLinks(true);
    m_llm->setPlaceholderText("The LLM review appears here. It sees brick names, parameters, shapes and timings, never your data.");
    auto *split = new QSplitter(Qt::Vertical);
    split->addWidget(m_findings);
    split->addWidget(m_llm);
    split->setSizes({200, 300});
    l->addLayout(row);
    l->addWidget(split, 1);
    connect(check, &QPushButton::clicked, this, &InsightsPanel::analyzeRequested);
    connect(m_ask, &QPushButton::clicked, this, &InsightsPanel::llmRequested);
    connect(cfg, &QPushButton::clicked, this, &InsightsPanel::settingsRequested);
    connect(m_findings, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) {
        const int i = u.fragment().toInt();
        if (i >= 0 && i < m_data.size())
            emit nodesFocused(m_data[i].nodes);
    });
    setFindings({});
}

void InsightsPanel::setFindings(const QVector<Finding> &f)
{
    m_data = f;
    if (f.isEmpty()) {
        m_findings->setHtml("<p style='color:#9AA4B6'>No issues detected by the offline checks. Press <b>Check pipeline</b> after editing, or run the pipeline to include timings.</p>");
        return;
    }
    QString h;
    for (int i = 0; i < f.size(); ++i) {
        const Finding &x = f[i];
        const QString col = x.severity == Finding::High ? "#F0626B" : x.severity == Finding::Warning ? "#F2B54A" : "#9AA4B6";
        h += QString("<p><span style='color:%1'>●</span> <a href='#%2' style='color:#ECF0F5'><b>%3</b></a>"
                     "<br><span style='color:#9AA4B6'>%4 · %5</span><br>%6</p>")
                 .arg(col).arg(i).arg(x.title.toHtmlEscaped(), x.kind, Finding::severityName(x.severity), x.detail.toHtmlEscaped());
    }
    m_findings->setHtml(h);
}

void InsightsPanel::setLlmBusy(bool on)
{
    m_ask->setEnabled(!on);
    m_ask->setText(on ? "Thinking…" : "Ask the LLM");
}
void InsightsPanel::setLlmReply(const QString &md) { m_llm->setMarkdown(md); }
void InsightsPanel::setLlmError(const QString &msg)
{
    m_llm->setHtml(QString("<p style='color:#F0626B'><b>LLM request failed</b><br>%1</p>"
                           "<p style='color:#9AA4B6'>Check <i>LLM settings</i>. With Ollama, run <code>ollama serve</code> and pull a model.</p>")
                       .arg(msg.toHtmlEscaped()));
}

} // namespace loom

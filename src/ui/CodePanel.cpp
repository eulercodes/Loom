#include "CodePanel.h"
#include "Theme.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextBlock>
#include <QVBoxLayout>

namespace loom {

// ───────────────────────────── highlighter ─────────────────────────────

PythonHighlighter::PythonHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc)
{
    auto fmt = [](const QColor &c, bool bold = false, bool italic = false) {
        QTextCharFormat f;
        f.setForeground(c);
        f.setFontWeight(bold ? QFont::Bold : QFont::Normal);
        f.setFontItalic(italic);
        return f;
    };
    const QStringList kw = {"and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif", "else",
                            "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
                            "not", "or", "pass", "raise", "return", "try", "while", "with", "yield"};
    m_rules.push_back({QRegularExpression(R"(\b\d+(\.\d+)?([eE][+-]?\d+)?\b)"), fmt(palette::warn), 0});
    m_rules.push_back({QRegularExpression(R"(\b(self|cls|True|False|None)\b)"), fmt(QColor(0xF0, 0x7A, 0x9B), false, true), 0});
    m_rules.push_back({QRegularExpression("\\b(" + kw.join('|') + ")\\b"), fmt(palette::blue, true), 0});
    m_rules.push_back({QRegularExpression(R"(\b(?:def|class)\s+([A-Za-z_]\w*))"), fmt(palette::teal, true), 1});
    m_rules.push_back({QRegularExpression(R"(^\s*@[\w.]+)"), fmt(QColor(0xB0, 0x8B, 0xF0)), 0});
    m_rules.push_back({QRegularExpression(R"("[^"\\]*(\\.[^"\\]*)*"|'[^'\\]*(\\.[^'\\]*)*')"), fmt(QColor(0x9E, 0xE0, 0x8A)), 0});
    m_rules.push_back({QRegularExpression(R"(#[^\n]*)"), fmt(palette::muted, false, true), 0});
    m_triple = fmt(QColor(0x9E, 0xE0, 0x8A));
}

void PythonHighlighter::highlightBlock(const QString &text)
{
    for (const Rule &r : m_rules) {
        auto it = r.re.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            setFormat(m.capturedStart(r.group), m.capturedLength(r.group), r.fmt);
        }
    }
    // triple-quoted strings (docstrings) spanning lines; state 1 = inside """
    setCurrentBlockState(0);
    int start = previousBlockState() == 1 ? 0 : text.indexOf("\"\"\"");
    while (start >= 0) {
        const int from = previousBlockState() == 1 && start == 0 ? 0 : start + 3;
        const int end = text.indexOf("\"\"\"", from);
        int len;
        if (end < 0) {
            setCurrentBlockState(1);
            len = text.length() - start;
        } else {
            len = end - start + 3;
        }
        setFormat(start, len, m_triple);
        start = end < 0 ? -1 : text.indexOf("\"\"\"", start + len);
    }
}

void CodeEdit::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Tab && !(e->modifiers() & Qt::ShiftModifier)) {
        insertPlainText("    ");
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        const QString line = textCursor().block().text().left(textCursor().positionInBlock());
        QString indent;
        for (QChar c : line) {
            if (c == ' ') indent += c; else break;
        }
        if (line.trimmed().endsWith(':'))
            indent += "    ";
        QPlainTextEdit::keyPressEvent(e);
        insertPlainText(indent);
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
}

// ───────────────────────────── panel ─────────────────────────────

static const char *kTemplates[][2] = {
    {"Loss function", R"(# loom: category=Losses
def my_loss(pred, target, delta: float = 1.0):
    """Huber loss. Connect it to loom.Train with an 'object' edge."""
    import torch
    err = pred.reshape(target.shape) - target
    return torch.where(err.abs() < delta, 0.5 * err ** 2, delta * (err.abs() - 0.5 * delta)).mean()
)"},
    {"Activation function", R"(# loom: category=Activations
def my_swish(x, beta: float = 1.0):
    """x * sigmoid(beta * x)."""
    import torch
    return x * torch.sigmoid(beta * x)
)"},
    {"Layer (torch.nn.Module)", R"(import torch.nn as nn

class ResidualBlock(nn.Module):
    """x + Linear(ReLU(Linear(x)))."""
    def __init__(self, width: int = 64):
        super().__init__()
        self.fc1 = nn.Linear(width, width)
        self.fc2 = nn.Linear(width, width)

    def forward(self, x):
        return x + self.fc2(nn.functional.relu(self.fc1(x)))
)"},
    {"Transformer (fit / transform)", R"(import numpy as np

class ClipOutliers:
    """Clips every column to mean ± k·std learned on the training data."""
    def __init__(self, k: float = 3.0):
        self.k = k

    def fit(self, X, y=None):
        X = np.asarray(X, dtype=float)
        self.mean_, self.std_ = X.mean(0), X.std(0)
        return self

    def transform(self, X):
        return np.clip(np.asarray(X, dtype=float), self.mean_ - self.k * self.std_, self.mean_ + self.k * self.std_)

    def fit_transform(self, X, y=None):
        return self.fit(X).transform(X)
)"},
    {"Metric", R"(# loom: category=Metrics
def balanced_error(y_true, y_pred):
    """Mean of the per-class error rates."""
    import numpy as np
    y_true, y_pred = np.asarray(y_true), np.asarray(y_pred)
    return float(np.mean([np.mean(y_pred[y_true == c] != c) for c in np.unique(y_true)]))
)"},
};

CodePanel::CodePanel(QWidget *parent) : QWidget(parent)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(8, 6, 8, 6);
    auto *row = new QHBoxLayout;
    m_templates = new QComboBox;
    m_templates->addItem("Insert template…");
    for (const auto &t : kTemplates)
        m_templates->addItem(t[0]);
    auto *update = new QPushButton("Update bricks");
    update->setObjectName("primary");
    m_status = new QLabel;
    m_status->setStyleSheet("color:#9AA4B6");
    row->addWidget(m_templates);
    row->addWidget(update);
    row->addWidget(m_status, 1);
    m_edit = new CodeEdit;
    m_edit->setStyleSheet("font-family: monospace; font-size: 12px;");
    m_edit->setTabStopDistance(40);
    m_edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_edit->setPlaceholderText("Write functions or classes. Every public one becomes a brick in the 'custom' package.\n"
                               "Start from a template, or add  # loom: category=Losses  above a definition to choose its category.");
    new PythonHighlighter(m_edit->document());
    l->addLayout(row);
    l->addWidget(m_edit, 1);

    connect(m_edit, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_silent)
            emit codeEdited(m_edit->toPlainText());
    });
    connect(update, &QPushButton::clicked, this, &CodePanel::updateRequested);
    connect(m_templates, &QComboBox::activated, this, [this](int i) {
        if (i <= 0)
            return;
        QString t = QString::fromUtf8(kTemplates[i - 1][1]);
        const QString cur = m_edit->toPlainText();
        m_edit->setPlainText(cur.trimmed().isEmpty() ? t : cur.trimmed() + "\n\n\n" + t);
        m_templates->setCurrentIndex(0);
    });
}

void CodePanel::setCode(const QString &code)
{
    m_silent = true;
    m_edit->setPlainText(code);
    m_silent = false;
}

void CodePanel::showResult(int bricks, const QVector<CodeError> &errors)
{
    if (!errors.isEmpty()) {
        m_status->setText(QString("<span style='color:#F0626B'>line %1: %2</span>").arg(errors.first().line).arg(errors.first().message.toHtmlEscaped()));
        QTextCursor c(m_edit->document()->findBlockByLineNumber(qMax(0, errors.first().line - 1)));
        QTextEdit::ExtraSelection sel;
        sel.format.setBackground(QColor(0xF0, 0x62, 0x6B, 60));
        sel.format.setProperty(QTextFormat::FullWidthSelection, true);
        sel.cursor = c;
        m_edit->setExtraSelections({sel});
    } else {
        m_edit->setExtraSelections({});
        m_status->setText(bricks == 0 ? "No functions or classes yet."
                                      : QString("<span style='color:#3DD6C8'>%1 brick%2 in the library, package <b>custom</b></span>").arg(bricks).arg(bricks == 1 ? "" : "s"));
    }
}

} // namespace loom

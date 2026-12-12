#pragma once
#include "core/Introspector.h"
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;

namespace loom {

class PythonHighlighter : public QSyntaxHighlighter {
public:
    explicit PythonHighlighter(QTextDocument *doc);
protected:
    void highlightBlock(const QString &text) override;
private:
    struct Rule {
        QRegularExpression re;
        QTextCharFormat fmt;
        int group = 0;
    };
    QVector<Rule> m_rules;
    QTextCharFormat m_triple;
};

// Plain editor with the two keys that matter for Python: Tab inserts spaces, Enter keeps the indentation.
class CodeEdit : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;
protected:
    void keyPressEvent(QKeyEvent *e) override;
};

// "Code to bricks": write a function, loss, activation or layer; Loom turns it into a brick.
class CodePanel : public QWidget {
    Q_OBJECT
public:
    explicit CodePanel(QWidget *parent = nullptr);
    QString code() const { return m_edit->toPlainText(); }
    void setCode(const QString &code);                       // does not emit codeEdited
    void showResult(int bricks, const QVector<CodeError> &errors);
signals:
    void codeEdited(const QString &code);
    void updateRequested();
private:
    CodeEdit *m_edit;
    QLabel *m_status;
    QComboBox *m_templates;
    bool m_silent = false;
};

} // namespace loom

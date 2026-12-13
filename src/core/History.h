#pragma once
#include <QJsonObject>
#include <QObject>
#include <QVector>

namespace loom {

// Snapshot-based undo/redo. Graphs are small, so storing whole snapshots is simpler and safer than
// per-operation commands. Consecutive commits with the same merge key (typing in one field) collapse
// into one step. A "clean" marker tracks which state matches what is saved on disk.
class History : public QObject {
    Q_OBJECT
public:
    explicit History(QObject *parent = nullptr, int limit = 200) : QObject(parent), m_limit(limit) { reset({}); }

    void reset(const QJsonObject &initial);                       // forget everything; this state is clean
    bool commit(const QJsonObject &after, const QString &text, const QString &mergeKey = {});
    bool canUndo() const { return m_cur > 0; }
    bool canRedo() const { return m_cur + 1 < m_states.size(); }
    QString undoText() const { return canUndo() ? m_states[m_cur].text : QString(); }
    QString redoText() const { return canRedo() ? m_states[m_cur + 1].text : QString(); }
    QJsonObject undo();                                           // returns the snapshot to restore
    QJsonObject redo();
    bool isClean() const { return m_cur == m_clean; }
    void markClean() { m_clean = m_cur; emit changed(); }
    const QJsonObject &current() const { return m_states[m_cur].snap; }
    int steps() const { return m_states.size() - 1; }

signals:
    void changed();

private:
    struct State {
        QJsonObject snap;
        QString text, key;
    };
    QVector<State> m_states;
    int m_cur = 0, m_clean = 0, m_limit;
};

} // namespace loom

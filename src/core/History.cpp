#include "History.h"

namespace loom {

void History::reset(const QJsonObject &initial)
{
    m_states = {{initial, QString(), QString()}};
    m_cur = m_clean = 0;
    emit changed();
}

bool History::commit(const QJsonObject &after, const QString &text, const QString &mergeKey)
{
    if (after == m_states[m_cur].snap)
        return false;
    while (m_states.size() > m_cur + 1)                           // a new edit discards the redo branch
        m_states.removeLast();
    if (m_clean > m_cur)
        m_clean = -1;
    const bool merge = !mergeKey.isEmpty() && m_cur > 0 && m_states[m_cur].key == mergeKey && m_clean != m_cur;
    if (merge) {
        m_states[m_cur].snap = after;
    } else {
        m_states.append({after, text, mergeKey});
        ++m_cur;
    }
    if (m_states.size() > m_limit) {                              // drop the oldest step
        m_states.removeFirst();
        --m_cur;
        if (m_clean >= 0)
            --m_clean;
    }
    emit changed();
    return true;
}

QJsonObject History::undo()
{
    if (!canUndo())
        return m_states[m_cur].snap;
    --m_cur;
    emit changed();
    return m_states[m_cur].snap;
}

QJsonObject History::redo()
{
    if (!canRedo())
        return m_states[m_cur].snap;
    ++m_cur;
    emit changed();
    return m_states[m_cur].snap;
}

} // namespace loom

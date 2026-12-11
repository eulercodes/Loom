#pragma once
#include <QDialog>
class QComboBox;
class QLineEdit;

namespace loom {
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);
private:
    void save();
    QComboBox *m_preset;
    QLineEdit *m_url, *m_model, *m_key;
};
}

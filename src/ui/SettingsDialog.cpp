#include "SettingsDialog.h"
#include "core/LlmClient.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

namespace loom {

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle("LLM settings");
    setMinimumWidth(460);
    const auto s = LlmClient::Settings::load();
    m_preset = new QComboBox;
    m_preset->addItem("Custom");
    m_preset->addItem("Ollama (local)", "http://localhost:11434/v1|llama3.1");
    m_preset->addItem("LM Studio (local)", "http://localhost:1234/v1|local-model");
    m_preset->addItem("OpenAI", "https://api.openai.com/v1|gpt-4o-mini");
    m_url = new QLineEdit(s.baseUrl);
    m_model = new QLineEdit(s.model);
    m_key = new QLineEdit(s.apiKey);
    m_key->setEchoMode(QLineEdit::Password);
    m_key->setPlaceholderText("optional; or set LOOM_LLM_API_KEY");
    auto *form = new QFormLayout;
    form->addRow("Preset", m_preset);
    form->addRow("Base URL", m_url);
    form->addRow("Model", m_model);
    form->addRow("API key", m_key);
    auto *note = new QLabel("Any OpenAI-compatible <code>/chat/completions</code> endpoint works. "
                            "Only brick names, parameters, shapes and timings are sent, never your data. "
                            "The key is stored in your user settings in plain text; prefer the environment variable on shared machines.");
    note->setWordWrap(true);
    note->setStyleSheet("color:#9AA4B6");
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *l = new QVBoxLayout(this);
    l->addLayout(form);
    l->addWidget(note);
    l->addWidget(bb);
    connect(m_preset, &QComboBox::activated, this, [this](int i) {
        const QStringList v = m_preset->itemData(i).toString().split('|');
        if (v.size() == 2) { m_url->setText(v[0]); m_model->setText(v[1]); }
    });
    connect(bb, &QDialogButtonBox::accepted, this, [this] { save(); accept(); });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void SettingsDialog::save()
{
    LlmClient::Settings s;
    s.baseUrl = m_url->text().trimmed();
    while (s.baseUrl.endsWith('/')) s.baseUrl.chop(1);
    s.model = m_model->text().trimmed();
    s.apiKey = m_key->text().trimmed();
    s.save();
}

}

#include "Theme.h"
#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace loom {

QColor categoryColor(const QString &category)
{
    static const QHash<QString, QColor> fixed = {
        {"Models", {0x4A, 0x90, 0xE8}},      {"Ensembles", {0x5B, 0x7F, 0xEA}},
        {"Preprocessing", {0x3D, 0xD6, 0xC8}}, {"Transformers", {0x3E, 0xBA, 0xD6}},
        {"Decomposition", {0x6C, 0xC6, 0xA0}}, {"Datasets", {0xF2, 0xB5, 0x4A}},
        {"Model Selection", {0xB0, 0x8B, 0xF0}}, {"Metrics", {0xF0, 0x7A, 0x9B}},
        {"Layers", {0x4A, 0xC0, 0xF0}},       {"Losses", {0xF0, 0x62, 0x6B}},
        {"Optimizers", {0xE8, 0x8F, 0x4A}},   {"Clustering", {0x8C, 0xD0, 0x5A}},
        {"Glue", {0x9A, 0xA4, 0xB6}},         {"Activations", {0xF2, 0xD1, 0x4A}},
        {"Normalization", {0x5E, 0xD0, 0xA8}}, {"Pooling", {0x7A, 0xA2, 0xF7}},
        {"Tensor ops", {0x7B, 0x84, 0x99}},   {"Custom", {0xF5, 0x9B, 0xD0}},
        {"Training", {0xFF, 0x8A, 0x5B}},
    };
    auto it = fixed.constFind(category);
    if (it != fixed.constEnd())
        return *it;
    return QColor::fromHsv(int(qHash(category) % 360), 120, 235);
}

QColor heatColor(double t)
{
    static const QColor stops[] = {{0x00, 0x22, 0x4E}, {0x35, 0x45, 0x6C}, {0x66, 0x69, 0x70}, {0x94, 0x8E, 0x77}, {0xC8, 0xB8, 0x66}, {0xFF, 0xEA, 0x46}};
    t = (0.2 + 0.8 * qBound(0.0, t, 1.0)) * 5.0;       // start at the second stop: the darkest blue vanishes on a dark canvas
    const int i = qMin(4, int(t));
    const double f = t - i;
    return QColor::fromRgbF(stops[i].redF() + (stops[i + 1].redF() - stops[i].redF()) * f,
                            stops[i].greenF() + (stops[i + 1].greenF() - stops[i].greenF()) * f,
                            stops[i].blueF() + (stops[i + 1].blueF() - stops[i].blueF()) * f);
}

void applyTheme(QApplication &app)
{
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window, palette::panel);
    p.setColor(QPalette::WindowText, palette::text);
    p.setColor(QPalette::Base, palette::bg);
    p.setColor(QPalette::AlternateBase, palette::panel);
    p.setColor(QPalette::Text, palette::text);
    p.setColor(QPalette::Button, palette::raised);
    p.setColor(QPalette::ButtonText, palette::text);
    p.setColor(QPalette::ToolTipBase, palette::raised);
    p.setColor(QPalette::ToolTipText, palette::text);
    p.setColor(QPalette::Highlight, palette::blue);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::PlaceholderText, palette::muted);
    p.setColor(QPalette::Link, palette::teal);
    p.setColor(QPalette::Disabled, QPalette::Text, palette::muted);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, palette::muted);
    app.setPalette(p);
    app.setStyleSheet(R"(
        QToolBar { background: #161820; border: 0; border-bottom: 1px solid #2A2E3B; spacing: 6px; padding: 4px; }
        QToolButton { padding: 5px 9px; border-radius: 6px; }
        QToolButton:hover { background: #1E212C; }
        QToolButton:checked, QToolButton:pressed { background: #2A2E3B; }
        QDockWidget { titlebar-close-icon: none; }
        QDockWidget::title { background: #161820; padding: 6px; border-bottom: 1px solid #2A2E3B; }
        QTabBar::tab { padding: 6px 12px; border: 0; border-bottom: 2px solid transparent; color: #9AA4B6; }
        QTabBar::tab:selected { color: #ECF0F5; border-bottom: 2px solid #3DD6C8; }
        QLineEdit, QComboBox, QPlainTextEdit, QTextBrowser, QTreeWidget, QListWidget {
            background: #0F1015; border: 1px solid #2A2E3B; border-radius: 6px; padding: 4px; }
        QLineEdit:focus, QComboBox:focus { border-color: #4A90E8; }
        QPushButton { background: #1E212C; border: 1px solid #2A2E3B; border-radius: 6px; padding: 6px 12px; }
        QPushButton:hover { border-color: #4A90E8; }
        QPushButton:disabled { color: #626b7c; }
        QPushButton#primary { background: #3DD6C8; color: #0F1015; border: 0; font-weight: 600; }
        QPushButton#primary:disabled { background: #2A2E3B; color: #626b7c; }
        QProgressBar { border: 0; background: #1E212C; height: 4px; }
        QProgressBar::chunk { background: #3DD6C8; }
        QStatusBar { background: #161820; border-top: 1px solid #2A2E3B; }
        QSplitter::handle { background: #2A2E3B; }
        QMenu { background: #1E212C; border: 1px solid #2A2E3B; }
        QMenu::item:selected { background: #4A90E8; }
    )");
}

} // namespace loom

#pragma once
#include <QColor>
#include <QString>
class QApplication;

namespace loom {
// Palette taken from the Loom logo.
namespace palette {
inline const QColor bg{0x0F, 0x10, 0x15};
inline const QColor panel{0x16, 0x18, 0x20};
inline const QColor raised{0x1E, 0x21, 0x2C};
inline const QColor line{0x2A, 0x2E, 0x3B};
inline const QColor text{0xEC, 0xF0, 0xF5};
inline const QColor muted{0x9A, 0xA4, 0xB6};
inline const QColor blue{0x4A, 0x90, 0xE8};
inline const QColor teal{0x3D, 0xD6, 0xC8};
inline const QColor cyan{0x3E, 0xBA, 0xD6};
inline const QColor warn{0xF2, 0xB5, 0x4A};
inline const QColor danger{0xF0, 0x62, 0x6B};
} // namespace palette

QColor categoryColor(const QString &category);
// Sequential ramp for "how much of the run": dark blue (little) to bright yellow (most). Based on the cividis
// palette, which stays distinguishable with every common kind of colour blindness (red-green ramps do not).
QColor heatColor(double t);
void applyTheme(QApplication &app);
} // namespace loom

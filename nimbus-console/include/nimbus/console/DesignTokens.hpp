#pragma once

// Nimbus design tokens. One source of truth for colour, type and rhythm.
// Views never hard-code a hex value; they consume the palette or a themed role.

#include <QString>

namespace nimbus::console::design {

struct Palette final {
    QString primary;
    QString primaryHover;
    QString primaryPressed;
    QString primarySoft;
    QString primarySoftBorder;
    QString background;
    QString surface;
    QString surfaceMuted;
    QString border;
    QString borderStrong;
    QString textPrimary;
    QString textSecondary;
    QString textTertiary;
    QString success;
    QString successSoft;
    QString warning;
    QString warningSoft;
    QString danger;
    QString dangerSoft;
    QString loginStart;
    QString loginEnd;
};

[[nodiscard]] const Palette& palette();

namespace spacing {
inline constexpr int xxs = 4;
inline constexpr int xs = 8;
inline constexpr int sm = 12;
inline constexpr int md = 16;
inline constexpr int lg = 24;
inline constexpr int xl = 32;
}  // namespace spacing

namespace radius {
inline constexpr int sm = 6;
inline constexpr int md = 8;
inline constexpr int lg = 10;
inline constexpr int xl = 12;
}  // namespace radius

[[nodiscard]] QString uiFontFamily();
[[nodiscard]] QString monoFontFamily();
[[nodiscard]] QString iconPath(const QString& name);
[[nodiscard]] QString brandPath(const QString& name);

}  // namespace nimbus::console::design

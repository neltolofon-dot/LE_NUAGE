#pragma once

#include <QString>

class QApplication;
class QLabel;
class QWidget;

namespace nimbus::console {

/// Theme façade: the generated Qt stylesheet, the application palette and the
/// user's motion preference. No page or component owns colour literals.
namespace theme {

[[nodiscard]] QString styleSheet();
void apply(QApplication& app);

[[nodiscard]] bool reduceMotion();
void setReduceMotion(bool reduce);

[[nodiscard]] int pageTransitionMs();

/// Re-evaluate dynamic properties (active, variant, pill, tone) after a state
/// change. Qt does not do this automatically for style-sheet selectors.
void repolish(QWidget* widget);

/// Session pill in the topbar: neutral or active, with the state exposed as a
/// dynamic property so the stylesheet remains the single source of colour.
void setConnectionBadge(QLabel* label, bool connected);

}  // namespace theme
}  // namespace nimbus::console

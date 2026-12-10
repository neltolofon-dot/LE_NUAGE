#pragma once

// Nimbus — "clarté professionnelle" UI foundation.
// Styles live here, not in the business views. The helpers are reusable by the
// console views and by tests; they only touch QLabel presentation.
// This is a foundation, not a finished F12 visual direction.

#include <QString>

class QLabel;

namespace nimbus::console {

/// Light dashboard stylesheet: near-white canvas, white cards, thin borders,
/// professional blue accent, sober typography and restrained transitions.
[[nodiscard]] QString professionalStyleSheet();

/// Colored status badge driven by a semantic, not by a hard-coded color.
/// Recognized states: running, healthy, degraded, pending, failed, stopped, neutral.
void applyStatusBadge(QLabel* label, const QString& state);

/// Connection badge: neutral when disconnected, blue/accent when connected.
void setConnectionBadge(QLabel* label, bool connected);

}  // namespace nimbus::console

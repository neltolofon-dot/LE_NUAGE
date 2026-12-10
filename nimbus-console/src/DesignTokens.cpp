#include "nimbus/console/DesignTokens.hpp"

namespace nimbus::console::design {

const Palette& palette() {
    static const Palette value{
        QStringLiteral("#2459E0"), QStringLiteral("#1D4ED8"), QStringLiteral("#1741A6"),
        QStringLiteral("#EAF0FF"), QStringLiteral("#D5E2FF"),
        QStringLiteral("#F5F7FB"), QStringLiteral("#FFFFFF"), QStringLiteral("#F8FAFD"),
        QStringLiteral("#E1E7EF"), QStringLiteral("#CBD5E1"),
        QStringLiteral("#10213D"), QStringLiteral("#64748B"), QStringLiteral("#94A3B8"),
        QStringLiteral("#0F9F78"), QStringLiteral("#E9F8F2"),
        QStringLiteral("#D97706"), QStringLiteral("#FEF4E6"),
        QStringLiteral("#DC2626"), QStringLiteral("#FDECEC"),
        QStringLiteral("#0B1B3A"), QStringLiteral("#143C90")};
    return value;
}

QString uiFontFamily() {
    return QStringLiteral("\"Inter\", \"Noto Sans\", \"Segoe UI\", Arial, sans-serif");
}

QString monoFontFamily() {
    return QStringLiteral("\"JetBrains Mono\", \"DejaVu Sans Mono\", \"Liberation Mono\", monospace");
}

QString iconPath(const QString& name) {
    return QStringLiteral(":/assets/icons/%1.svg").arg(name);
}

QString brandPath(const QString& name) {
    return QStringLiteral(":/assets/brand/%1").arg(name);
}

}  // namespace nimbus::console::design

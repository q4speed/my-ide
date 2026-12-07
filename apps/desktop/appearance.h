#pragma once
#include <QtWidgets>
#include "theme.h"

namespace appearance {
constexpr int defaultPoints = 15;
inline int points() {
    return qBound(10, QSettings().value("appearance/fontPoints", defaultPoints).toInt(), 32);
}
inline QFont codeFont() {
    auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto family=QSettings().value("appearance/codeFamily").toString();
    if(!family.isEmpty()&&QFontDatabase::families().contains(family))font.setFamily(family);
    font.setPointSize(points());
    return font;
}
inline QFont systemUiFont() {
    static const QFont font=QApplication::font();
    return font;
}
inline void applyUiFont() {
    auto font=systemUiFont();
    auto family=QSettings().value("appearance/uiFamily").toString();
    if(!family.isEmpty()&&QFontDatabase::families().contains(family))font.setFamily(family);
    font.setPointSize(points());
    QApplication::setFont(font);
    qApp->setStyleSheet(theme::stylesheet());
    QToolTip::setFont(font);
}
} // namespace appearance

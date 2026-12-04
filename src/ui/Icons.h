#pragma once
// Font Awesome 5 (Free, SIL OFL / CC BY 4.0) glif tabanlı simgeler.
// Kullanım: icon("folder-open"), icon("file-word", QColor("#2b579a")), icon("brands:markdown")

#include <QColor>
#include <QIcon>
#include <QString>

namespace pa::ui {

QIcon icon(const QString &name, const QColor &color = QColor());
void setIconTheme(bool dark);
QColor accentColor();

} // namespace pa::ui

#pragma once
// Ortak diyaloglar: basit form üreteci ve kısa sorular.

#include <QDialog>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <functional>
#include <vector>

class QFormLayout;

namespace pa::ui {

struct Field {
    enum Type { Text, MultiLine, Password, Integer, Real, Choice, Check, File, SaveFile, Folder, Color, Section } type = Text;
    QString key;
    QString label;
    QVariant value;          // varsayılan değer
    QStringList choices;     // Choice için; File için [filtre]
    QString hint;
    double min = -1e9, max = 1e9;
};

// Alanlardan form oluşturur; Tamam'a basılırsa değerleri döndürür (iptalde boş).
// extraButton verilirse ek düğme gösterilir; basılırsa sonuçta "__ekstra" = true döner.
QVariantMap askForm(QWidget *parent, const QString &title, const std::vector<Field> &fields,
                    const QString &description = {}, int minWidth = 420, const QString &extraButton = {});

QString askPassword(QWidget *parent, const QString &fileName, bool *ok);
bool confirm(QWidget *parent, const QString &text);
void info(QWidget *parent, const QString &text, const QString &title = {});
void warn(QWidget *parent, const QString &text, const QString &title = {});

QString settingsDir(const QString &sub = {});

} // namespace pa::ui

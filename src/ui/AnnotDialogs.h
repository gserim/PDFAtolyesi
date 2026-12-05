#pragma once
// Yorum araçlarının diyalogları ve yardımcı bileşenleri.

#include <QColor>
#include <QImage>
#include <QList>
#include <QString>
#include <QToolButton>
#include <QWidget>

#include "core/Annotations.h"

namespace pa::ui {

// Renk seçme düğmesi: hazır renkler, "Diğer renk…" ve isteğe bağlı "Yok".
class ColorButton : public QToolButton {
    Q_OBJECT
public:
    explicit ColorButton(bool allowNone = false, QWidget *parent = nullptr);
    QColor color() const { return m_color; }
    void setColor(const QColor &c);

signals:
    void colorChanged(const QColor &c);

private:
    void updateIcon();
    QColor m_color;
    bool m_allowNone;
};

// Açıklama özellikleri diyaloğu. Tamam'a basılırsa info güncellenir.
bool editAnnotProperties(QWidget *parent, AnnotInfo &info);

// Kısa / çok satırlı metin sorusu
QString askText(QWidget *parent, const QString &title, const QString &label, const QString &initial,
                bool multiline, bool *ok);

// Bağlantı hedefi: "https://…", "mailto:…" ya da "#page=N"
bool askLinkTarget(QWidget *parent, int pageCount, int currentPage, QString &target);

bool askScale(QWidget *parent, MeasureScale &scale);

// İmza: çiz / yaz / resimden. Boş resim = iptal.
QImage askSignature(QWidget *parent);

struct StampDef {
    QString text;
    QColor color;
};
QList<StampDef> standardStamps();
// Saydam arkaplanlı, yüksek çözünürlüklü damga resmi
QImage makeStampImage(const QString &text, const QColor &color, const QString &subline = {});
// Beyaz arkaplanı saydamlaştırır ve boş kenarları kırpar
QImage cleanSignatureImage(const QImage &src, bool whiteToTransparent);

} // namespace pa::ui

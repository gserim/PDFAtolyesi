#pragma once
// Sayfa işaretleri (filigran, arkaplan, üst/alt bilgi, Bates, sayfa numarası, resim)
// ve sayfa geometrisi (kırp, boyutlandır, kenar boşluğu, yinelenen sayfa bulma).
//
// İşaretler sayfa içeriğine Form XObject olarak eklenir ve /PAMark anahtarıyla
// etiketlenir; böylece sonradan türüne göre kaldırılabilir. Metin MuPDF'in HTML
// motoruyla (fz_story) yerleştirilir: Türkçe dahil tüm karakterler gömülü yazı
// tipiyle doğru görünür.

#include <QColor>
#include <QImage>
#include <QList>
#include <functional>
#include <QMarginsF>
#include <QRectF>
#include <QSizeF>
#include <QString>

namespace pa {
class Document;

namespace marks {

enum class Kind { Watermark, Background, HeaderFooter, Bates, PageNumber, Image };
const char *kindName(Kind k);

struct TextWatermark {
    QString text;
    QString fontFamily = QStringLiteral("sans-serif");
    double fontSize = 72;
    bool bold = true;
    QColor color = QColor(200, 30, 30);
    double opacity = 0.25;
    double rotation = 45;        // derece, saat yönünün tersine
    bool behind = false;         // içeriğin arkasına
    double verticalPos = 0.5;    // 0 = üst, 0.5 = orta, 1 = alt
};

struct ImageWatermark {
    QImage image;
    double scale = 0.5;          // sayfa genişliğine oran
    double opacity = 0.25;
    double rotation = 0;
    bool behind = false;
};

// Üst/alt bilgi şablonlarında: <<sayfa>> <<toplam>> <<tarih>> <<saat>> <<dosya>>
struct HeaderFooter {
    QString topLeft, topCenter, topRight, bottomLeft, bottomCenter, bottomRight;
    double fontSize = 10;
    QColor color = Qt::black;
    QMarginsF margins = QMarginsF(36, 24, 36, 24);   // punto
    int startNumber = 1;
    QString fileName;
};

struct Bates {
    QString prefix, suffix;
    int start = 1;
    int digits = 6;
    enum Pos { BottomRight, BottomCenter, BottomLeft, TopRight, TopCenter, TopLeft } pos = BottomRight;
    double fontSize = 10;
    QColor color = Qt::black;
};

void addTextWatermark(Document &doc, const QList<int> &pages, const TextWatermark &w);
void addImageWatermark(Document &doc, const QList<int> &pages, const ImageWatermark &w);
void addBackground(Document &doc, const QList<int> &pages, const QColor &color);
void addHeaderFooter(Document &doc, const QList<int> &pages, const HeaderFooter &h);
void addBates(Document &doc, const QList<int> &pages, const Bates &b);
// format: "<<sayfa>>", "Sayfa <<sayfa>> / <<toplam>>"...
void addPageNumbers(Document &doc, const QList<int> &pages, const QString &format, Bates::Pos pos,
                    double fontSize, int startNumber);
// Resmi sayfa içeriği olarak ekler (yorum değil)
void insertImage(Document &doc, int page, QRectF box, const QImage &image);
// Metni sayfa içeriği olarak ekler (Metin Düzenle / Bul ve Değiştir için)
void insertText(Document &doc, int page, QRectF box, const QString &text, double fontSize, const QColor &color,
                const QString &fontFamily = QStringLiteral("sans-serif"), bool bold = false, bool italic = false);
// Belirtilen türdeki işaretleri kaldırır; kaldırılan öğe sayısı
int removeMarks(Document &doc, Kind kind);
// OCR metin katmanı: satırları görünmez (seçilebilir, aranabilir) metin olarak ekler
struct TextLine {
    QRectF rect;
    QString text;
};
void addInvisibleText(Document &doc, int page, const QList<TextLine> &lines);
// Sayfaları resme dönüştürür (metin ve vektörler kaybolur; yorumlar korunur)
void rasterizePages(Document &doc, const QList<int> &pages, int dpi);
// Çizilen resim yerine filter(sayfa, çizilen) sonucunu kullanır (ör. tarama iyileştirme). Resim, çizilenle
// aynı oranda olmalıdır.
void rasterizePages(Document &doc, const QList<int> &pages, int dpi,
                    const std::function<QImage(int page, const QImage &rendered)> &filter);
int countMarks(const Document &doc, Kind kind);

// ---- sayfa geometrisi ----
// Görünen sayfaya göre kenarlardan kırpma (punto)
void cropMargins(Document &doc, const QList<int> &pages, const QMarginsF &m);
// Boş beyaz kenarları otomatik kırp (pay: bırakılacak boşluk)
void autoCrop(Document &doc, const QList<int> &pages, double padding);
void resetCrop(Document &doc, const QList<int> &pages);
// İçeriği ölçekleyerek yeni kağıt boyutuna sığdır (görünen yöne göre)
void resizePages(Document &doc, const QList<int> &pages, QSizeF target);
// Sayfaya kenar boşluğu ekle (içerik küçülmez, kağıt büyür)
void addMargins(Document &doc, const QList<int> &pages, const QMarginsF &m);
// Aynı görünen sayfa grupları (her grup en az iki sayfa)
QList<QList<int>> findDuplicatePages(const Document &doc);

} // namespace marks
} // namespace pa

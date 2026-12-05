#pragma once
// Sayfa nesneleri: sayfa içerik akışındaki çizim nesnelerini (yol/şekil, metin, resim, form, gölgelendirme)
// listeler ve düzenler: seç, taşı, ölçekle, döndür, sil, sırala, çoğalt, renk/saydamlık, resim değiştir.
//
// Yöntem: içerik akışı ham bayt aralıklarına ayrılır; her nesne bir aralıktır. Düzenleme, aralığın etrafına
// "q <matris> cm … Q" sarmalayarak yapılır (özgün işleçler yeniden yazılmaz). Sınırlar MuPDF yorumlayıcısı
// ile ölçülür. Yalnızca sayfanın kendi içerik akışındaki üst düzey nesneler (Form XObject'ler tek nesnedir).

#include <QColor>
#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>
#include <QTransform>

namespace pa {
class Document;

namespace objects {

enum class Kind { Path, Text, Image, InlineImage, Form, Shading };
QString kindName(Kind k);

struct Object {
    int index = 0;                   // sayfadaki sıra (alttan üste)
    Kind kind = Kind::Path;
    QRectF bbox;                     // sayfa koordinatı (sol üst başlangıç, 1 birim = 1 punto)
    bool invisible = false;          // görünmez metin (ör. OCR katmanı)
    bool clipped = false;            // kırpma yolu altında
    QString resource;                // Image/Form için kaynak adı
    bool hasFill = false, hasStroke = false;
    QColor fill, stroke;             // bilinen basit renkler (geçersiz = bilinmiyor)
};

QList<Object> list(const Document &doc, int page);
// Konumdaki en üstteki görünür nesne; yoksa -1
// Sayfa içerik akışının tamamı (birleştirilmiş) ve yazma (çağıran doc.edit içinde olmalı)
QByteArray pageContent(const Document &doc, int page);
void setPageContent(Document &doc, int page, const QByteArray &content);
QRectF bounds(const Document &doc, int page, int index);
int hitTest(const Document &doc, int page, QPointF pos, double tolerance = 2);
// Sayfa koordinatındaki dikdörtgen içinde tamamen kalan görünür nesneler
QList<int> inRect(const Document &doc, int page, const QRectF &rect);

// Sayfa koordinatında (sol üst başlangıç) bir dönüşüm uygular; örn. taşı, ölçekle, döndür
void transform(Document &doc, int page, const QList<int> &indices, const QTransform &t);
void remove(Document &doc, int page, const QList<int> &indices);
enum class Order { Front, Back, Forward, Backward };
void reorder(Document &doc, int page, const QList<int> &indices, Order order);
// Aynısından bir kopya (dx, dy punto kaydırılmış) ekler; yeni nesnelerin sıraları döner
QList<int> duplicate(Document &doc, int page, const QList<int> &indices, double dx = 12, double dy = 12);
void setColors(Document &doc, int page, const QList<int> &indices, const QColor &fill, const QColor &stroke);
void setOpacity(Document &doc, int page, const QList<int> &indices, double opacity);
void replaceImage(Document &doc, int page, int index, const QImage &image);
QImage extractImage(const Document &doc, int page, int index);

} // namespace objects
} // namespace pa

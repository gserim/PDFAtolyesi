#pragma once
// Karartma (redaksiyon), belge temizleme ve metin düzenleme.
//
// Metin düzenleme yaklaşımı: düzenlenen bölgedeki özgün metin yalnızca METİN olarak
// kaldırılır (resim ve çizimlere dokunulmaz), yeni metin aynı konuma benzer boyut,
// renk ve kalınlıkta yazılır. Özgün yazı tipi belgede yalnızca kullanılan harfleri
// içerdiğinden (alt küme) yeni metin standart yazı tiplerinden biriyle yazılır.

#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>
#include <vector>

#include "core/Document.h"

namespace pa::edit {

// ---- karartma ----
int markRedactions(Document &doc, int page, const QList<QRectF> &rects, const QString &overlayText = {});
// Metin araması (düz metin ya da düzenli ifade) ile işaretleme; işaretlenen bölge sayısı
int markSearch(Document &doc, const QString &pattern, bool regex, const QList<int> &pages = {});
// Hazır kalıplar: TC kimlik no, IBAN, e-posta, telefon, tarih, kredi kartı
QList<QPair<QString, QString>> redactionPatterns();
int pendingRedactions(const Document &doc);
struct RedactOptions {
    bool blackBoxes = true;     // siyah kutu çiz (false: beyaz/boş)
    bool images = true;         // altındaki resim piksellerini sil
    bool lineArt = true;        // tamamen kapsanan çizimleri sil
};
int applyRedactions(Document &doc, const RedactOptions &o = {});
int cancelRedactions(Document &doc);

// ---- temizleme ----
struct SanitizeOptions {
    bool metadata = true;       // Info sözlüğü ve XMP
    bool javascript = true;     // belge ve sayfa betikleri, açılış eylemleri
    bool embeddedFiles = true;  // ekler (dosya eki yorumları dahil)
    bool comments = false;      // tüm yorumlar
    bool links = false;         // tüm bağlantılar
    bool thumbnails = true;     // gömülü küçük resimler
    bool privateData = true;    // PieceInfo (uygulamaya özel veri)
    bool hiddenLayers = false;  // isteğe bağlı içerik (katman) tanımları
    bool forms = false;         // form alanlarını düzleştir
};
QStringList sanitize(Document &doc, const SanitizeOptions &o);   // yapılanların listesi

// ---- metin düzenleme ----
struct TextBlock {
    int page = -1;
    QRectF rect;
    QString text;
    double fontSize = 11;
    QColor color = Qt::black;
    QString fontName;
    bool bold = false, italic = false, serif = false, mono = false;
    double baseline = 0;        // ilk satırın taban çizgisi (y)
    double lineSpacing = 0;     // satır aralığı (pt); 0 = bilinmiyor
    QByteArray fontRes;         // sayfa kaynaklarındaki yazı tipi adı (boşsa bulunamadı)
    bool keepFont = true;       // mümkünse özgün yazı tipiyle yaz
    bool singleLine = true;
    bool valid() const { return page >= 0 && !text.isEmpty(); }
};
// paragraph=false: tek satır, true: blok (paragraf)
TextBlock textBlockAt(const Document &doc, int page, QPointF pos, bool paragraph);
// Bölgedeki metni (yalnızca metni) kaldırır
void removeText(Document &doc, int page, const QRectF &rect);
struct ReplaceReport {
    bool fontKept = false;      // özgün yazı tipi kullanıldı
    QString note;               // kullanıcıya bilgi (neden korunamadığı vb.)
};
ReplaceReport replaceTextBlock(Document &doc, const TextBlock &old, const TextBlock &updated);
// Özgün yazı tipiyle yazılabilir mi? (metindeki tüm harfler yazı tipinde var mı) — eksik harfleri döndürür
bool canKeepFont(const Document &doc, const TextBlock &old, const QString &text, QString *missing = nullptr);
// Alandaki içeriği sil (Nesneleri Düzenle)
void deleteContent(Document &doc, int page, const QRectF &rect, bool text, bool images, bool graphics);
// Bul ve değiştir: değiştirilen yer sayısı
// keptCount: özgün yazı tipiyle yazılan yer sayısı (isteğe bağlı)
int findReplace(Document &doc, const QString &find, const QString &replacement, const QList<int> &pages = {}, int *keptCount = nullptr);

// ---- başlıklar ve içindekiler ----
std::vector<OutlineItem> headingsOutline(const Document &doc, int maxLevels = 3);
// İçindekiler sayfa(lar)ını başa ekler, eklenen sayfa sayısı
int insertTableOfContents(Document &doc, const std::vector<OutlineItem> &items, const QString &title);

} // namespace pa::edit

#pragma once
// Baskı yerleşimi: bir kâğıda birden çok sayfa (N-up), kitapçık ve poster.
// Sonuç yeni bir PDF dosyasıdır; kaynak belge değişmez. Sayfalar vektör olarak
// (Form XObject) yerleştirilir, yorumlar ve form alanları önce sayfaya işlenir.

#include <QList>
#include <QSizeF>
#include <QString>
#include <functional>

namespace pa {
class Document;

namespace layout {

using Progress = std::function<bool(int done, int total)>;

struct NUpOptions {
    int cols = 2, rows = 1;
    QSizeF sheet = QSizeF(841.89, 595.28);   // kâğıt (punto); varsayılan A4 yatay
    double margin = 18;                      // kâğıt kenar boşluğu
    double gap = 8;                          // sayfalar arası boşluk
    bool border = false;                     // her sayfanın çevresine çerçeve
    bool byColumns = false;                  // true: önce sütunlar doldurulur
    bool rightToLeft = false;                // sağdan sola yerleşim
};

struct BookletOptions {
    QSizeF sheet = QSizeF(841.89, 595.28);   // açık kâğıt (yatay)
    double margin = 12;
    double gap = 0;                          // orta katlama boşluğu
    bool border = false;
    bool rightToLeft = false;                // sağdan sola ciltleme (ör. Arapça)
};

struct PosterOptions {
    int cols = 2, rows = 2;
    QSizeF sheet = QSizeF(595.28, 841.89);
    double overlap = 14;                     // parçalar arası bindirme (punto)
    bool marks = true;                       // kırpma işaretleri
};

// order: kaynak sayfa numaraları (sıfır tabanlı); -1 = boş yer. Boşsa tüm sayfalar.
void nup(const Document &src, const QList<int> &order, const NUpOptions &o, const QString &outPath, const Progress &p = {});
// pages boşsa tüm belge; kitapçık sıralaması için sayfa sayısı 4'ün katına boş sayfayla tamamlanır.
void booklet(const Document &src, const QList<int> &pages, const BookletOptions &o, const QString &outPath, const Progress &p = {});
// Kitapçık yaprak sırası (test ve önizleme için): her yaprağın iki yüzü, her yüzde sol ve sağ sayfa (-1 = boş)
QList<int> bookletOrder(int pageCount, bool rightToLeft = false);
// Tek sayfayı birden çok kâğıda bölerek büyütür
void poster(const Document &src, int page, const PosterOptions &o, const QString &outPath);

} // namespace layout
} // namespace pa

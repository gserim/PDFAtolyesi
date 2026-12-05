#pragma once
// Görsel karşılaştırma: iki belgenin sayfalarını piksel düzeyinde karşılaştırır.
// Sonuç, fark sayfalarından oluşan yeni bir PDF'tir.

#include <QImage>
#include <QList>
#include <QString>
#include <functional>

namespace pa {
class Document;

namespace vcompare {

enum class Mode {
    Overlay,       // üst üste: yalnız eskide olan kırmızı, yalnız yenide olan yeşil, ortak gri
    SideBySide,    // eski | yeni | fark
    DiffOnly       // yalnızca fark (beyaz zemin)
};

struct PageResult {
    int page = 0;              // sıfır tabanlı sayfa sırası
    double changedPercent = 0; // değişen piksellerin, mürekkepli piksellere oranı (%)
    bool onlyOld = false, onlyNew = false;   // sayfa yalnız bir belgede var
};

// Tek sayfa çifti için görüntü üretir (testler ve önizleme için)
QImage comparePages(const QImage &oldImg, const QImage &newImg, Mode mode, double *changedPercent = nullptr);

// Tüm sayfaları karşılaştırır; sonuç PDF'ini outPath'e yazar.
QList<PageResult> compareToPdf(const Document &oldDoc, const Document &newDoc, Mode mode, int dpi, const QString &outPath,
                               const std::function<bool(int, int)> &progress = {});

} // namespace vcompare
} // namespace pa

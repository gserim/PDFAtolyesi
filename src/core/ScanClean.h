#pragma once
// Tarama iyileştirme: eğrilik düzeltme, tarayıcı kenarı temizleme, arka plan aydınlatma düzeltme,
// leke temizleme, gri ya da siyah-beyaz çevirme. OCR öncesi ve arşiv taramaları için.

#include <QImage>
#include <QList>
#include <QString>
#include <functional>

namespace pa {
class Document;

namespace scan {

struct EnhanceOptions {
    bool deskew = true;
    double maxSkew = 10;            // derece; bu aralıkta eğrilik aranır
    bool removeBorders = true;      // tarayıcı camının koyu kenarlarını beyaza boya
    bool flattenBackground = true;  // gölge ve aydınlatma farklarını gider
    bool despeckle = true;          // küçük lekeleri sil
    int speckleSize = 0;            // piksel alanı; 0 = çözünürlüğe göre otomatik
    enum class Mode { Keep, Gray, BlackWhite } mode = Mode::BlackWhite;
    int threshold = 0;              // 0 = otomatik (Otsu); 1..254 elle
};

// Eğrilik açısı (derece; pozitif = saat yönünde eğik). Güvenilir değilse 0.
double detectSkew(const QImage &image, double maxAngle = 10, double *confidence = nullptr);
// Otsu eşiği (0..255)
int otsuThreshold(const QImage &gray);
QImage enhanceImage(const QImage &image, const EnhanceOptions &o, int dpi = 300, double *skewDegrees = nullptr);

using Progress = std::function<bool(int done, int total)>;
// Sayfaları dpi çözünürlüğünde resme çevirip iyileştirir (sayfa resim olur; yorumlar korunur)
void enhancePages(Document &doc, const QList<int> &pages, int dpi, const EnhanceOptions &o, const Progress &p = {});

} // namespace scan
} // namespace pa

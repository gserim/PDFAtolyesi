#include "core/ScanClean.h"

#include <QPainter>
#include <QTransform>
#include <QHash>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Document.h"
#include "core/PageMarks.h"

namespace pa::scan {

namespace {

QImage griye(const QImage &im)
{
    return im.format() == QImage::Format_Grayscale8 ? im : im.convertToFormat(QImage::Format_Grayscale8);
}

// Kenar çubuklarını beyaza boyar
void kenarTemizle(QImage &g)
{
    const int w = g.width(), h = g.height();
    if (w < 40 || h < 40)
        return;
    auto satirOrt = [&](int y) {
        const uchar *s = g.constScanLine(y);
        long t = 0;
        for (int x = 0; x < w; x += 2) t += s[x];
        return double(t) / ((w + 1) / 2);
    };
    auto sutunOrt = [&](int x) {
        long t = 0;
        for (int y = 0; y < h; y += 2) t += g.constScanLine(y)[x];
        return double(t) / ((h + 1) / 2);
    };
    const int enY = h / 12, enX = w / 12;
    const double koyu = 70;
    int ust = 0, alt = 0, sol = 0, sag = 0;
    while (ust < enY && satirOrt(ust) < koyu) ++ust;
    while (alt < enY && satirOrt(h - 1 - alt) < koyu) ++alt;
    while (sol < enX && sutunOrt(sol) < koyu) ++sol;
    while (sag < enX && sutunOrt(w - 1 - sag) < koyu) ++sag;
    // ince bir karartı (ör. koyu başlık satırı) değil, gerçek kenar: en az 3 piksel
    auto boya = [&](int x0, int y0, int x1, int y1) {
        for (int y = y0; y < y1; ++y)
            std::memset(g.scanLine(y) + x0, 255, size_t(x1 - x0));
    };
    if (ust >= 3) boya(0, 0, w, ust + 2);
    if (alt >= 3) boya(0, h - alt - 2, w, h);
    if (sol >= 3) boya(0, 0, sol + 2, h);
    if (sag >= 3) boya(w - sag - 2, 0, w, h);
}

// Aydınlatma düzeltme: arka planı (metinsiz) tahmin et, böl
void arkaPlanDuzelt(QImage &g)
{
    const int w = g.width(), h = g.height();
    const int k = 16;
    const int sw = qMax(2, w / k), sh = qMax(2, h / k);
    QImage kucuk = g.scaled(sw, sh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // koyu metnin etkisini gidermek için maksimum filtre (genişletme), iki geçiş
    QImage a = kucuk, b = kucuk;
    for (int tur = 0; tur < 2; ++tur) {
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                int m = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int yy = qBound(0, y + dy, sh - 1), xx = qBound(0, x + dx, sw - 1);
                        m = qMax(m, int(a.constScanLine(yy)[xx]));
                    }
                b.scanLine(y)[x] = uchar(m);
            }
        std::swap(a, b);
    }
    const QImage bg = a.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    for (int y = 0; y < h; ++y) {
        uchar *s = g.scanLine(y);
        const uchar *p = bg.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const int d = qMax(1, int(p[x]));
            s[x] = uchar(qMin(255, int(s[x]) * 255 / d));
        }
    }
}

// Küçük bağlı bileşenleri (4/8 komşuluk) beyaza çevirir
void lekeTemizle(QImage &g, int esik, int maxAlan)
{
    const int w = g.width(), h = g.height();
    std::vector<uchar> goruldu(size_t(w) * h, 0);
    std::vector<int> yigin, bilesen;
    for (int y0 = 0; y0 < h; ++y0)
        for (int x0 = 0; x0 < w; ++x0) {
            const size_t i0 = size_t(y0) * w + x0;
            if (goruldu[i0] || g.constScanLine(y0)[x0] >= esik)
                continue;
            yigin.clear();
            bilesen.clear();
            yigin.push_back(int(i0));
            goruldu[i0] = 1;
            bool buyuk = false;
            while (!yigin.empty()) {
                const int i = yigin.back();
                yigin.pop_back();
                if (!buyuk)
                    bilesen.push_back(i);
                if (!buyuk && int(bilesen.size()) > maxAlan)
                    buyuk = true, bilesen.clear();
                const int x = i % w, y = i / w;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h)
                            continue;
                        const size_t j = size_t(yy) * w + xx;
                        if (!goruldu[j] && g.constScanLine(yy)[xx] < esik) {
                            goruldu[j] = 1;
                            yigin.push_back(int(j));
                        }
                    }
            }
            if (!buyuk)
                for (int i : bilesen)
                    g.scanLine(i / w)[i % w] = 255;
        }
}

} // namespace

int otsuThreshold(const QImage &gray)
{
    const QImage g = griye(gray);
    long long hist[256] = {0};
    for (int y = 0; y < g.height(); ++y) {
        const uchar *s = g.constScanLine(y);
        for (int x = 0; x < g.width(); ++x) ++hist[s[x]];
    }
    const long long toplam = (long long)g.width() * g.height();
    double toplamDeger = 0;
    for (int i = 0; i < 256; ++i) toplamDeger += double(i) * double(hist[i]);
    double sb = 0, enBuyuk = -1;
    long long wb = 0;
    int esik = 128;
    for (int t = 0; t < 256; ++t) {
        wb += hist[t];
        if (wb == 0) continue;
        const long long wf = toplam - wb;
        if (wf == 0) break;
        sb += double(t) * double(hist[t]);
        const double mb = sb / double(wb), mf = (toplamDeger - sb) / double(wf);
        const double varyans = double(wb) * double(wf) * (mb - mf) * (mb - mf);
        if (varyans > enBuyuk) {
            enBuyuk = varyans;
            esik = t;
        }
    }
    return esik;
}

double detectSkew(const QImage &image, double maxAngle, double *confidence)
{
    if (confidence)
        *confidence = 0;
    QImage g = griye(image);
    if (g.width() < 50 || g.height() < 50)
        return 0;
    // hız için en çok ~1000 piksel genişliğe indir
    if (g.width() > 1000)
        g = g.scaledToWidth(1000, Qt::SmoothTransformation);
    const int esik = otsuThreshold(g);
    struct Nokta { float x, y; };
    std::vector<Nokta> nk;
    nk.reserve(200000);
    const int adim = 1;
    for (int y = 0; y < g.height(); y += adim) {
        const uchar *s = g.constScanLine(y);
        for (int x = 0; x < g.width(); x += adim)
            if (s[x] < esik * 9 / 10 + 1 && s[x] < 200)
                nk.push_back({float(x), float(y)});
    }
    if (nk.size() < 200)
        return 0;
    if (nk.size() > 150000) {
        std::vector<Nokta> az;
        const size_t k = nk.size() / 150000 + 1;
        for (size_t i = 0; i < nk.size(); i += k) az.push_back(nk[i]);
        nk.swap(az);
    }
    const int kova = g.width() + g.height() + 8;
    std::vector<double> hist(static_cast<size_t>(kova), 0.0);
    auto skor = [&](double derece) {
        std::fill(hist.begin(), hist.end(), 0.0);
        const double r = derece * 3.14159265358979323846 / 180.0, c = std::cos(r), s = std::sin(r);
        // saat yönünde eğik metin: dönüş sonrası satır = y*c - x*s
        const double ofs = g.width() * std::abs(s) + 2;
        for (const Nokta &p : nk) {
            const int i = int(p.y * c - p.x * s + ofs);
            if (i >= 0 && i < kova) hist[size_t(i)] += 1;
        }
        double t = 0;
        for (double v : hist) t += v * v;
        return t;
    };
    double enIyi = 0, enIyiSkor = -1, ortalama = 0;
    int n = 0;
    for (double a = -maxAngle; a <= maxAngle + 1e-9; a += 0.5) {
        const double sk = skor(a);
        ortalama += sk;
        ++n;
        if (sk > enIyiSkor) { enIyiSkor = sk; enIyi = a; }
    }
    double ince = enIyi;
    for (double a = enIyi - 0.5; a <= enIyi + 0.5 + 1e-9; a += 0.05) {
        const double sk = skor(a);
        if (sk > enIyiSkor) { enIyiSkor = sk; ince = a; }
    }
    ortalama /= n;
    const double guven = ortalama > 0 ? enIyiSkor / ortalama : 0;
    if (confidence)
        *confidence = guven;
    // ayırt edici bir tepe yoksa (ör. boş sayfa, resim) düzeltme yapma
    if (guven < 1.15)
        return 0;
    return ince;
}

QImage enhanceImage(const QImage &image, const EnhanceOptions &o, int dpi, double *skewDegrees)
{
    if (skewDegrees)
        *skewDegrees = 0;
    if (image.isNull())
        return image;
    QImage gri = griye(image);
    if (o.removeBorders)
        kenarTemizle(gri);
    QImage renkli = image;
    double aci = 0;
    if (o.deskew) {
        aci = detectSkew(gri, o.maxSkew);
        if (std::abs(aci) >= 0.15) {
            QTransform t;
            t.translate(gri.width() / 2.0, gri.height() / 2.0);
            t.rotate(-aci);   // eğikliğin tersine döndür
            t.translate(-gri.width() / 2.0, -gri.height() / 2.0);
            auto dondur = [&](const QImage &src, const QColor &dolgu) {
                QImage hedef(src.size(), src.format() == QImage::Format_Grayscale8 ? QImage::Format_Grayscale8 : QImage::Format_ARGB32);
                hedef.fill(dolgu);
                QPainter p(&hedef);
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.setTransform(t);
                p.drawImage(0, 0, src);
                return hedef;
            };
            gri = dondur(gri, Qt::white);
            if (o.mode == EnhanceOptions::Mode::Keep)
                renkli = dondur(image.convertToFormat(QImage::Format_ARGB32), Qt::white);
        } else {
            aci = 0;
        }
    }
    if (skewDegrees)
        *skewDegrees = aci;
    if (o.flattenBackground)
        arkaPlanDuzelt(gri);
    const int esik = o.threshold > 0 ? o.threshold : qBound(60, otsuThreshold(gri), 230);
    if (o.despeckle) {
        const int alan = o.speckleSize > 0 ? o.speckleSize : qMax(3, int(std::lround(std::pow(dpi / 150.0, 2) * 6)));
        lekeTemizle(gri, esik, alan);
    }
    switch (o.mode) {
    case EnhanceOptions::Mode::Keep:
        return renkli;
    case EnhanceOptions::Mode::Gray:
        return gri;
    case EnhanceOptions::Mode::BlackWhite: {
        QImage bw(gri.size(), QImage::Format_Mono);
        bw.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
        bw.fill(1);
        for (int y = 0; y < gri.height(); ++y) {
            const uchar *s = gri.constScanLine(y);
            uchar *d = bw.scanLine(y);
            for (int x = 0; x < gri.width(); ++x)
                if (s[x] < esik)
                    d[x >> 3] &= uchar(~(0x80 >> (x & 7)));
        }
        return bw;
    }
    }
    return gri;
}

void enhancePages(Document &doc, const QList<int> &pages, int dpi, const EnhanceOptions &o, const Progress &p)
{
    doc.requirePdf();
    const int toplam = int(pages.size());
    int k = 0;
    // resimler belge değişmeden hazırlanır; iptalde belge olduğu gibi kalır
    marks::rasterizePages(doc, pages, dpi, [&](int, const QImage &cizilen) {
        if (p && !p(k, toplam))
            throw MuError("İptal edildi.");
        ++k;
        return enhanceImage(cizilen, o, dpi);
    });
    if (p)
        p(toplam, toplam);
}

} // namespace pa::scan

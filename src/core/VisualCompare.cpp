#include "core/VisualCompare.h"

#include <QPainter>
#include <algorithm>

#include "core/Document.h"
#include "core/PageMarks.h"

namespace pa::vcompare {

namespace {

QImage beyazaTasi(const QImage &img, QSize boyut)
{
    QImage cikti(boyut, QImage::Format_RGB32);
    cikti.fill(Qt::white);
    QPainter p(&cikti);
    p.drawImage(0, 0, img);
    return cikti;
}

inline int gri(QRgb c) { return (qRed(c) * 30 + qGreen(c) * 59 + qBlue(c) * 11) / 100; }

} // namespace

QImage comparePages(const QImage &oldImg, const QImage &newImg, Mode mode, double *changedPercent)
{
    const QSize boyut(qMax(oldImg.width(), newImg.width()), qMax(oldImg.height(), newImg.height()));
    const QImage a = beyazaTasi(oldImg, boyut), b = beyazaTasi(newImg, boyut);
    QImage fark(boyut, QImage::Format_RGB32);
    qint64 murekkep = 0, degisen = 0;
    for (int y = 0; y < boyut.height(); ++y) {
        const QRgb *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        QRgb *pf = reinterpret_cast<QRgb *>(fark.scanLine(y));
        for (int x = 0; x < boyut.width(); ++x) {
            const int ga = gri(pa[x]), gb = gri(pb[x]);
            const bool eski = ga < 170, yeni = gb < 170;
            if (eski || yeni)
                ++murekkep;
            if (eski && yeni) {
                pf[x] = mode == Mode::DiffOnly ? qRgb(255, 255, 255) : qRgb(185, 185, 185);
            } else if (eski) {
                pf[x] = qRgb(220, 30, 30);       // silinmiş
                ++degisen;
            } else if (yeni) {
                pf[x] = qRgb(20, 170, 60);       // eklenmiş
                ++degisen;
            } else {
                pf[x] = qRgb(255, 255, 255);
            }
        }
    }
    if (changedPercent)
        *changedPercent = murekkep ? 100.0 * double(degisen) / double(murekkep) : 0.0;
    if (mode != Mode::SideBySide)
        return fark;
    const int bosluk = 12;
    QImage yan(boyut.width() * 3 + bosluk * 2, boyut.height(), QImage::Format_RGB32);
    yan.fill(QColor(120, 120, 120));
    QPainter p(&yan);
    p.drawImage(0, 0, a);
    p.drawImage(boyut.width() + bosluk, 0, b);
    p.drawImage(2 * (boyut.width() + bosluk), 0, fark);
    return yan;
}

QList<PageResult> compareToPdf(const Document &oldDoc, const Document &newDoc, Mode mode, int dpi, const QString &outPath,
                               const std::function<bool(int, int)> &progress)
{
    const int n = qMax(oldDoc.pageCount(), newDoc.pageCount());
    const double olcek = dpi / 72.0;
    Document out;
    out.setJournalEnabled(false);
    out.createNew(1);
    QList<PageResult> sonuc;
    for (int i = 0; i < n; ++i) {
        if (progress && !progress(i, n))
            throw MuError("İptal edildi.");
        PageResult r;
        r.page = i;
        r.onlyOld = i >= newDoc.pageCount();
        r.onlyNew = i >= oldDoc.pageCount();
        QImage a = r.onlyNew ? QImage() : oldDoc.render(i, olcek, true);
        QImage b = r.onlyOld ? QImage() : newDoc.render(i, olcek, true);
        if (a.isNull())
            a = QImage(b.size(), QImage::Format_RGB32), a.fill(Qt::white);
        if (b.isNull())
            b = QImage(a.size(), QImage::Format_RGB32), b.fill(Qt::white);
        const QImage img = comparePages(a, b, mode, &r.changedPercent);
        sonuc.append(r);
        const QSizeF punto(img.width() / olcek, img.height() / olcek);
        {
            fz_context *c = out.context();
            muCall(c, [&] {
                pdf_obj *res = pdf_new_dict(c, out.pdf(), 1);
                fz_buffer *icerik = fz_new_buffer(c, 0);
                pdf_obj *sayfa = nullptr;
                fz_try(c)
                {
                    sayfa = pdf_add_page(c, out.pdf(), fz_make_rect(0, 0, float(punto.width()), float(punto.height())), 0, res, icerik);
                    pdf_insert_page(c, out.pdf(), -1, sayfa);
                }
                fz_always(c)
                {
                    pdf_drop_obj(c, sayfa);
                    fz_drop_buffer(c, icerik);
                    pdf_drop_obj(c, res);
                }
                fz_catch(c) fz_rethrow(c);
            });
        }
        marks::insertImage(out, out.pageCount() - 1, QRectF(QPointF(0, 0), punto), img);
    }
    // başlangıçtaki boş sayfayı kaldır
    muCall(out.context(), [&] { pdf_delete_page(out.context(), out.pdf(), 0); });
    out.save(outPath);
    if (progress)
        progress(n, n);
    return sonuc;
}

} // namespace pa::vcompare

#include "core/PageMarks.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <cmath>
#include <cstring>

#include "core/Document.h"

namespace pa::marks {

const char *kindName(Kind k)
{
    switch (k) {
    case Kind::Watermark: return "watermark";
    case Kind::Background: return "background";
    case Kind::HeaderFooter: return "headerfooter";
    case Kind::Bates: return "bates";
    case Kind::PageNumber: return "pagenumber";
    case Kind::Image: return "image";
    }
    return "mark";
}

namespace {

inline fz_context *C() { return ctx(); }

struct Sayfa {
    pdf_page *p = nullptr;
    Sayfa(const Document &d, int n)
    {
        d.requirePdf();
        if (n < 0 || n >= d.pageCount())
            throw MuError("Geçersiz sayfa numarası.");
        muCall([&] { p = pdf_load_page(C(), d.pdf(), n); });
    }
    ~Sayfa() { if (p) fz_drop_page(C(), &p->super); }
    Sayfa(const Sayfa &) = delete;
    Sayfa &operator=(const Sayfa &) = delete;
};

QString renkCss(const QColor &c) { return c.isValid() ? c.name(QColor::HexRgb) : QStringLiteral("#000000"); }

QString cssAile(const QString &aile)
{
    // MuPDF HTML motorunun yerleşik aileleri
    const QString a = aile.toLower();
    if (a.contains(QLatin1String("serif")) && !a.contains(QLatin1String("sans")))
        return QStringLiteral("serif");
    if (a.contains(QLatin1String("mono")) || a.contains(QLatin1String("courier")))
        return QStringLiteral("monospace");
    return QStringLiteral("sans-serif");
}

// HTML parçasından Form XObject üretir. Yükseklik içeriğe göre belirlenir (outH).
pdf_obj *htmlNesnesi(pdf_document *doc, const QString &govde, const QString &css, double w, double maxH, double *outH)
{
    const QByteArray html = (QStringLiteral("<html><body>") + govde + QStringLiteral("</body></html>")).toUtf8();
    const QByteArray stil = (QStringLiteral("body{margin:0;padding:0} p{margin:0;padding:0} ") + css).toUtf8();
    fz_context *c = C();
    fz_buffer *buf = nullptr, *icerik = nullptr;
    fz_story *st = nullptr;
    fz_device *dev = nullptr;
    pdf_obj *res = nullptr, *x = nullptr;
    double h = 0;
    try {
        muCall([&] {
            buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(html.constData()), size_t(html.size()));
            st = fz_new_story(c, buf, stil.constData(), 12, nullptr);
            fz_rect dolu;
            fz_place_story(c, st, fz_make_rect(0, 0, float(w), float(maxH)), &dolu);
            h = dolu.y1 > 0 ? dolu.y1 : 1;
            dev = pdf_page_write(c, doc, fz_make_rect(0, 0, float(w), float(h)), &res, &icerik);
            fz_draw_story(c, st, dev, fz_identity);
            fz_close_device(c, dev);
            x = pdf_new_xobject(c, doc, fz_make_rect(0, 0, float(w), float(h)), fz_identity, res, icerik);
        });
    } catch (...) {
        fz_drop_device(c, dev);
        fz_drop_story(c, st);
        fz_drop_buffer(c, buf);
        fz_drop_buffer(c, icerik);
        pdf_drop_obj(c, res);
        throw;
    }
    fz_drop_device(c, dev);
    fz_drop_story(c, st);
    fz_drop_buffer(c, buf);
    fz_drop_buffer(c, icerik);
    pdf_drop_obj(c, res);
    if (outH)
        *outH = h;
    return x;
}

// Ham PDF içerik akışından Form XObject (ör. arkaplan dikdörtgeni, resim)
pdf_obj *hamNesne(pdf_document *doc, const QByteArray &ops, double w, double h, pdf_obj *res)
{
    fz_context *c = C();
    fz_buffer *b = nullptr;
    pdf_obj *x = nullptr;
    try {
        muCall([&] {
            b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(ops.constData()), size_t(ops.size()));
            x = pdf_new_xobject(c, doc, fz_make_rect(0, 0, float(w), float(h)), fz_identity, res, b);
        });
    } catch (...) {
        fz_drop_buffer(c, b);
        throw;
    }
    fz_drop_buffer(c, b);
    return x;
}

pdf_obj *resimNesnesi(pdf_document *doc, const QImage &img, double w, double h)
{
    QByteArray png;
    {
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
    }
    fz_context *c = C();
    fz_buffer *buf = nullptr;
    fz_image *im = nullptr;
    pdf_obj *ref = nullptr, *res = nullptr, *xd = nullptr;
    try {
        muCall([&] {
            buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(png.constData()), size_t(png.size()));
            im = fz_new_image_from_buffer(c, buf);
            ref = pdf_add_image(c, doc, im);
            res = pdf_new_dict(c, doc, 1);
            xd = pdf_dict_put_dict(c, res, PDF_NAME(XObject), 1);
            pdf_dict_puts(c, xd, "I", ref);
        });
    } catch (...) {
        fz_drop_image(c, im);
        fz_drop_buffer(c, buf);
        pdf_drop_obj(c, ref);
        pdf_drop_obj(c, res);
        throw;
    }
    const QByteArray ops = QStringLiteral("q %1 0 0 %2 0 0 cm /I Do Q").arg(w, 0, 'f', 3).arg(h, 0, 'f', 3).toLatin1();
    pdf_obj *x = nullptr;
    try {
        x = hamNesne(doc, ops, w, h, res);
    } catch (...) {
        fz_drop_image(c, im);
        fz_drop_buffer(c, buf);
        pdf_drop_obj(c, ref);
        pdf_drop_obj(c, res);
        throw;
    }
    fz_drop_image(c, im);
    fz_drop_buffer(c, buf);
    pdf_drop_obj(c, ref);
    pdf_drop_obj(c, res);
    return x;
}

// Sayfanın doğrudan (kalıtılmamış) kaynak sözlüğü
pdf_obj *sayfaKaynaklari(pdf_page *p)
{
    fz_context *c = C();
    pdf_obj *res = nullptr;
    muCall([&] {
        res = pdf_dict_get(c, p->obj, PDF_NAME(Resources));
        if (!res) {
            pdf_obj *kalitim = pdf_dict_get_inheritable(c, p->obj, PDF_NAME(Resources));
            if (kalitim)
                pdf_dict_put_drop(c, p->obj, PDF_NAME(Resources), pdf_deep_copy_obj(c, kalitim));
            else
                pdf_dict_put_dict(c, p->obj, PDF_NAME(Resources), 4);
            res = pdf_dict_get(c, p->obj, PDF_NAME(Resources));
        }
    });
    return res;
}

QByteArray benzersizAd(pdf_obj *dict, const char *onek)
{
    for (int i = 1;; ++i) {
        const QByteArray ad = QByteArray(onek) + QByteArray::number(i);
        pdf_obj *v = nullptr;
        muCall([&] { v = pdf_dict_gets(C(), dict, ad.constData()); });
        if (!v)
            return ad;
    }
}

pdf_obj *isaretliAkis(pdf_document *doc, const QByteArray &ops, const char *tur)
{
    fz_context *c = C();
    fz_buffer *b = nullptr;
    pdf_obj *d = nullptr, *ref = nullptr;
    try {
        muCall([&] {
            b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(ops.constData()), size_t(ops.size()));
            d = pdf_new_dict(c, doc, 2);
            pdf_dict_puts_drop(c, d, "PAMark", pdf_new_name(c, tur));
            ref = pdf_add_stream(c, doc, b, d, 0);
        });
    } catch (...) {
        fz_drop_buffer(c, b);
        pdf_drop_obj(c, d);
        throw;
    }
    fz_drop_buffer(c, b);
    pdf_drop_obj(c, d);
    return ref;
}

// İçerik dizisine akış ekler (önde: mevcut içerik q/Q ile sarılır; arkada: başa eklenir)
void akisEkle(pdf_page *p, pdf_obj *akis, bool arkada, pdf_obj *wrapQ = nullptr, pdf_obj *wrapEndQ = nullptr)
{
    fz_context *c = C();
    pdf_document *doc = p->doc;
    muCall([&] {
        pdf_obj *eski = pdf_dict_get(c, p->obj, PDF_NAME(Contents));
        pdf_obj *yeni = pdf_new_array(c, doc, 4);
        fz_try(c)
        {
            if (arkada)
                pdf_array_push(c, yeni, akis);
            if (wrapQ)
                pdf_array_push(c, yeni, wrapQ);
            if (pdf_is_array(c, eski)) {
                for (int i = 0, n = pdf_array_len(c, eski); i < n; ++i)
                    pdf_array_push(c, yeni, pdf_array_get(c, eski, i));
            } else if (eski) {
                pdf_array_push(c, yeni, eski);
            }
            if (wrapEndQ)
                pdf_array_push(c, yeni, wrapEndQ);
            if (!arkada)
                pdf_array_push(c, yeni, akis);
            pdf_dict_put(c, p->obj, PDF_NAME(Contents), yeni);
        }
        fz_always(c)
            pdf_drop_obj(c, yeni);
        fz_catch(c)
            fz_rethrow(c);
    });
}

// XObject'i görünen sayfa uzayında merkez noktasına, verilen dönüş ve opaklıkla yerleştirir.
void yerlestir(pdf_page *p, pdf_obj *x, double xw, double xh, QPointF merkez, double donus, double opaklik, bool arkada,
               const char *tur)
{
    fz_context *c = C();
    pdf_document *doc = p->doc;
    fz_matrix ctm = fz_identity;
    muCall([&] { pdf_page_transform(c, p, nullptr, &ctm); });
    const fz_matrix ters = fz_invert_matrix(ctm);
    fz_matrix m = fz_make_matrix(1, 0, 0, -1, 0, float(xh));                 // XObject PDF -> yerel (y aşağı)
    m = fz_concat(m, fz_translate(float(-xw / 2), float(-xh / 2)));
    m = fz_concat(m, fz_rotate(float(-donus)));
    m = fz_concat(m, fz_translate(float(merkez.x()), float(merkez.y())));
    m = fz_concat(m, ters);

    pdf_obj *res = sayfaKaynaklari(p);
    QByteArray xad, gad;
    pdf_obj *xd = nullptr, *gd = nullptr;
    muCall([&] {
        xd = pdf_dict_get(c, res, PDF_NAME(XObject));
        if (!pdf_is_dict(c, xd))
            xd = pdf_dict_put_dict(c, res, PDF_NAME(XObject), 2);
        gd = pdf_dict_get(c, res, PDF_NAME(ExtGState));
        if (!pdf_is_dict(c, gd))
            gd = pdf_dict_put_dict(c, res, PDF_NAME(ExtGState), 2);
    });
    xad = benzersizAd(xd, "PAX");
    gad = benzersizAd(gd, "PAG");
    const float op = float(qBound(0.0, opaklik, 1.0));
    muCall([&] {
        pdf_dict_puts(c, xd, xad.constData(), x);
        pdf_obj *gs = pdf_new_dict(c, doc, 3);
        pdf_dict_put(c, gs, PDF_NAME(Type), PDF_NAME(ExtGState));
        pdf_dict_put_real(c, gs, PDF_NAME(ca), op);
        pdf_dict_put_real(c, gs, PDF_NAME(CA), op);
        pdf_dict_puts_drop(c, gd, gad.constData(), gs);
    });
    const QByteArray ops = QStringLiteral("q /%1 gs %2 %3 %4 %5 %6 %7 cm /%8 Do Q\n")
                               .arg(QString::fromLatin1(gad))
                               .arg(m.a, 0, 'f', 5).arg(m.b, 0, 'f', 5).arg(m.c, 0, 'f', 5).arg(m.d, 0, 'f', 5)
                               .arg(m.e, 0, 'f', 4).arg(m.f, 0, 'f', 4)
                               .arg(QString::fromLatin1(xad))
                               .toLatin1();
    pdf_obj *akis = isaretliAkis(doc, ops, tur);
    pdf_obj *q1 = nullptr, *q2 = nullptr;
    try {
        if (!arkada) {
            q1 = isaretliAkis(doc, "q\n", "wrap");
            q2 = isaretliAkis(doc, "\nQ\n", "wrap");
        }
        akisEkle(p, akis, arkada, q1, q2);
    } catch (...) {
        pdf_drop_obj(c, akis);
        pdf_drop_obj(c, q1);
        pdf_drop_obj(c, q2);
        throw;
    }
    pdf_drop_obj(c, akis);
    pdf_drop_obj(c, q1);
    pdf_drop_obj(c, q2);
}

QSizeF gorunenBoyut(pdf_page *p)
{
    fz_rect r;
    muCall([&] { r = fz_bound_page(C(), &p->super); });
    return QSizeF(r.x1 - r.x0, r.y1 - r.y0);
}

QString sablon(QString s, int sayfa, int toplam, const QString &dosya)
{
    const QDateTime simdi = QDateTime::currentDateTime();
    const QLocale tr(QLocale::Turkish);
    s.replace(QLatin1String("<<sayfa>>"), QString::number(sayfa));
    s.replace(QLatin1String("<<toplam>>"), QString::number(toplam));
    s.replace(QLatin1String("<<tarih>>"), tr.toString(simdi, QStringLiteral("dd.MM.yyyy")));
    s.replace(QLatin1String("<<saat>>"), tr.toString(simdi, QStringLiteral("HH:mm")));
    s.replace(QLatin1String("<<dosya>>"), dosya);
    return s;
}

// Tek satırlık metni görünen kutuya hizalayarak yerleştirir.
void metinYerlestir(pdf_page *p, const QString &metin, QRectF kutu, const QString &hiza, double boyut, const QColor &renk,
                    const char *tur, bool kalin = false)
{
    const QString css = QStringLiteral("p{font-family:sans-serif;font-size:%1pt;color:%2;text-align:%3;%4}")
                            .arg(boyut).arg(renkCss(renk), hiza, kalin ? QStringLiteral("font-weight:bold;") : QString());
    double h = 0;
    pdf_obj *x = htmlNesnesi(p->doc, QStringLiteral("<p>") + metin.toHtmlEscaped() + QStringLiteral("</p>"), css,
                             kutu.width(), 1000, &h);
    const QPointF merkez(kutu.center().x(), kutu.top() + h / 2);
    try {
        yerlestir(p, x, kutu.width(), h, merkez, 0, 1, false, tur);
    } catch (...) {
        pdf_drop_obj(C(), x);
        throw;
    }
    pdf_drop_obj(C(), x);
}

template <class F>
void sayfalarda(Document &doc, const QList<int> &pages, const char *ad, F &&fn)
{
    doc.edit(ad, [&] {
        for (int n : pages) {
            Sayfa s(doc, n);
            fn(s.p, n);
        }
    });
}

QRectF konumKutusu(Bates::Pos pos, QSizeF ps, double boyut, double kenar = 30)
{
    const double h = boyut * 1.6;
    const double y = (pos == Bates::TopLeft || pos == Bates::TopCenter || pos == Bates::TopRight) ? kenar * 0.8
                                                                                                   : ps.height() - kenar * 0.8 - h;
    return QRectF(kenar, y, ps.width() - 2 * kenar, h);
}

QString konumHiza(Bates::Pos pos)
{
    switch (pos) {
    case Bates::BottomLeft: case Bates::TopLeft: return QStringLiteral("left");
    case Bates::BottomCenter: case Bates::TopCenter: return QStringLiteral("center");
    default: return QStringLiteral("right");
    }
}

} // namespace

// ================================================================ işaretler

void addTextWatermark(Document &doc, const QList<int> &pages, const TextWatermark &w)
{
    if (w.text.trimmed().isEmpty())
        throw MuError("Filigran metni boş.");
    QString govde;
    for (const QString &satir : w.text.split(QLatin1Char('\n')))
        govde += QStringLiteral("<p>") + satir.toHtmlEscaped() + QStringLiteral("</p>");
    const QString css = QStringLiteral("p{font-family:%1;font-size:%2pt;color:%3;text-align:center;line-height:1.1;%4}")
                            .arg(cssAile(w.fontFamily)).arg(w.fontSize).arg(renkCss(w.color),
                                                                             w.bold ? QStringLiteral("font-weight:bold;") : QString());
    sayfalarda(doc, pages, "Filigran ekle", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const double genislik = std::hypot(ps.width(), ps.height()) * 0.95;
        double h = 0;
        pdf_obj *x = htmlNesnesi(p->doc, govde, css, genislik, ps.height() * 3, &h);
        try {
            yerlestir(p, x, genislik, h, QPointF(ps.width() / 2, ps.height() * qBound(0.0, w.verticalPos, 1.0)), w.rotation,
                      w.opacity, w.behind, kindName(Kind::Watermark));
        } catch (...) {
            pdf_drop_obj(C(), x);
            throw;
        }
        pdf_drop_obj(C(), x);
    });
}

void addImageWatermark(Document &doc, const QList<int> &pages, const ImageWatermark &w)
{
    if (w.image.isNull())
        throw MuError("Filigran resmi boş.");
    sayfalarda(doc, pages, "Resim filigranı ekle", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const double rw = ps.width() * qBound(0.02, w.scale, 3.0);
        const double rh = rw * w.image.height() / qMax(1, w.image.width());
        pdf_obj *x = resimNesnesi(p->doc, w.image, rw, rh);
        try {
            yerlestir(p, x, rw, rh, QPointF(ps.width() / 2, ps.height() / 2), w.rotation, w.opacity, w.behind,
                      kindName(Kind::Watermark));
        } catch (...) {
            pdf_drop_obj(C(), x);
            throw;
        }
        pdf_drop_obj(C(), x);
    });
}

void addBackground(Document &doc, const QList<int> &pages, const QColor &color)
{
    sayfalarda(doc, pages, "Arkaplan ekle", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const QByteArray ops = QStringLiteral("%1 %2 %3 rg 0 0 %4 %5 re f")
                                   .arg(color.redF(), 0, 'f', 4).arg(color.greenF(), 0, 'f', 4).arg(color.blueF(), 0, 'f', 4)
                                   .arg(ps.width(), 0, 'f', 3).arg(ps.height(), 0, 'f', 3).toLatin1();
        pdf_obj *x = hamNesne(p->doc, ops, ps.width(), ps.height(), nullptr);
        try {
            yerlestir(p, x, ps.width(), ps.height(), QPointF(ps.width() / 2, ps.height() / 2), 0,
                      color.alphaF(), true, kindName(Kind::Background));
        } catch (...) {
            pdf_drop_obj(C(), x);
            throw;
        }
        pdf_drop_obj(C(), x);
    });
}

void addHeaderFooter(Document &doc, const QList<int> &pages, const HeaderFooter &h)
{
    const int toplam = doc.pageCount();
    int sira = 0;
    sayfalarda(doc, pages, "Üstbilgi ve altbilgi", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const int no = h.startNumber + sira++;
        const QRectF ust(h.margins.left(), h.margins.top(), ps.width() - h.margins.left() - h.margins.right(), h.fontSize * 1.6);
        const QRectF alt(h.margins.left(), ps.height() - h.margins.bottom() - h.fontSize * 1.6,
                         ps.width() - h.margins.left() - h.margins.right(), h.fontSize * 1.6);
        const struct { const QString &s; QRectF k; const char *hiza; } yuvalar[] = {
            {h.topLeft, ust, "left"},    {h.topCenter, ust, "center"},    {h.topRight, ust, "right"},
            {h.bottomLeft, alt, "left"}, {h.bottomCenter, alt, "center"}, {h.bottomRight, alt, "right"},
        };
        for (const auto &y : yuvalar)
            if (!y.s.trimmed().isEmpty())
                metinYerlestir(p, sablon(y.s, no, toplam, h.fileName), y.k, QString::fromLatin1(y.hiza), h.fontSize, h.color,
                               kindName(Kind::HeaderFooter));
    });
}

void addBates(Document &doc, const QList<int> &pages, const Bates &b)
{
    int sira = 0;
    sayfalarda(doc, pages, "Bates numaralandırma", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const QString metin = b.prefix + QStringLiteral("%1").arg(b.start + sira++, b.digits, 10, QLatin1Char('0')) + b.suffix;
        metinYerlestir(p, metin, konumKutusu(b.pos, ps, b.fontSize), konumHiza(b.pos), b.fontSize, b.color,
                       kindName(Kind::Bates), true);
    });
}

void addPageNumbers(Document &doc, const QList<int> &pages, const QString &format, Bates::Pos pos, double fontSize,
                    int startNumber)
{
    const int toplam = startNumber - 1 + int(pages.size());
    int sira = 0;
    sayfalarda(doc, pages, "Sayfa numarası", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        const QString metin = sablon(format, startNumber + sira++, toplam, QString());
        metinYerlestir(p, metin, konumKutusu(pos, ps, fontSize), konumHiza(pos), fontSize, Qt::black,
                       kindName(Kind::PageNumber));
    });
}

void insertImage(Document &doc, int page, QRectF box, const QImage &image)
{
    if (image.isNull())
        throw MuError("Resim boş.");
    sayfalarda(doc, {page}, "Resim ekle", [&](pdf_page *p, int) {
        pdf_obj *x = resimNesnesi(p->doc, image, box.width(), box.height());
        try {
            yerlestir(p, x, box.width(), box.height(), box.center(), 0, 1, false, kindName(Kind::Image));
        } catch (...) {
            pdf_drop_obj(C(), x);
            throw;
        }
        pdf_drop_obj(C(), x);
    });
}

void insertText(Document &doc, int page, QRectF box, const QString &text, double fontSize, const QColor &color,
                const QString &fontFamily, bool bold, bool italic)
{
    QString govde;
    for (const QString &satir : text.split(QLatin1Char('\n')))
        govde += QStringLiteral("<p>") + (satir.isEmpty() ? QStringLiteral("&#160;") : satir.toHtmlEscaped()) + QStringLiteral("</p>");
    const QString css = QStringLiteral("p{font-family:%1;font-size:%2pt;color:%3;line-height:1.15;%4%5}")
                            .arg(cssAile(fontFamily)).arg(fontSize).arg(renkCss(color),
                                                                        bold ? QStringLiteral("font-weight:bold;") : QString(),
                                                                        italic ? QStringLiteral("font-style:italic;") : QString());
    sayfalarda(doc, {page}, "Metin ekle", [&](pdf_page *p, int) {
        const double w = qMax(box.width(), 20.0);
        double h = 0;
        pdf_obj *x = htmlNesnesi(p->doc, govde, css, w, 5000, &h);
        try {
            yerlestir(p, x, w, h, QPointF(box.left() + w / 2, box.top() + h / 2), 0, 1, false, "text");
        } catch (...) {
            pdf_drop_obj(C(), x);
            throw;
        }
        pdf_drop_obj(C(), x);
    });
}

void addInvisibleText(Document &doc, int page, const QList<TextLine> &lines)
{
    if (lines.isEmpty())
        return;
    sayfalarda(doc, {page}, "Görünmez metin ekle", [&](pdf_page *p, int) {
        fz_context *c = C();
        const QSizeF ps = gorunenBoyut(p);
        pdf_obj *res = nullptr, *x = nullptr;
        fz_buffer *icerik = nullptr;
        fz_device *dev = nullptr;
        try {
            muCall([&] { dev = pdf_page_write(c, p->doc, fz_make_rect(0, 0, float(ps.width()), float(ps.height())), &res, &icerik); });
            for (const TextLine &l : lines) {
                if (l.rect.width() < 1 || l.rect.height() < 1)
                    continue;
                const QByteArray html = (QStringLiteral("<p>") + l.text.toHtmlEscaped() + QStringLiteral("</p>")).toUtf8();
                const QByteArray css = QStringLiteral("body,p{margin:0;padding:0} p{font-family:sans-serif;font-size:%1pt;white-space:nowrap;line-height:1}")
                                           .arg(qMax(1.0, l.rect.height() * 0.85)).toUtf8();
                fz_buffer *b = nullptr;
                fz_story *st = nullptr;
                try {
                    muCall([&] {
                        b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(html.constData()), size_t(html.size()));
                        st = fz_new_story(c, b, css.constData(), 12, nullptr);
                        fz_rect dolu;
                        fz_place_story(c, st, fz_make_rect(0, 0, 100000, float(l.rect.height() * 4 + 10)), &dolu);
                        // HTML motoru satır genişliğini değil kutuyu döndürür; metnin gerçek genişliğini ölç
                        fz_rect kutu = fz_empty_rect;
                        fz_device *bd = fz_new_bbox_device(c, &kutu);
                        fz_try(c) {
                            fz_draw_story(c, st, bd, fz_identity);
                            fz_close_device(c, bd);
                        }
                        fz_always(c)
                            fz_drop_device(c, bd);
                        fz_catch(c)
                            fz_rethrow(c);
                        fz_drop_story(c, st);
                        st = fz_new_story(c, b, css.constData(), 12, nullptr);
                        fz_place_story(c, st, fz_make_rect(0, 0, 100000, float(l.rect.height() * 4 + 10)), &dolu);
                        const float fw = kutu.x1 > kutu.x0 ? kutu.x1 - kutu.x0 : 1;
                        const float fh = kutu.y1 > kutu.y0 ? kutu.y1 - kutu.y0 : 1;
                        fz_matrix m = fz_translate(-kutu.x0, -kutu.y0);
                        m = fz_concat(m, fz_scale(float(l.rect.width()) / fw, float(l.rect.height()) / fh));
                        m = fz_concat(m, fz_translate(float(l.rect.left()), float(l.rect.top())));
                        fz_draw_story(c, st, dev, m);
                    });
                } catch (...) {
                    fz_drop_story(c, st);
                    fz_drop_buffer(c, b);
                    throw;
                }
                fz_drop_story(c, st);
                fz_drop_buffer(c, b);
            }
            muCall([&] {
                fz_close_device(c, dev);
                // Metin oluşturma kipi 3 (görünmez): seçilebilir ve aranabilir kalır
                fz_buffer *gorunmez = fz_new_buffer(c, fz_buffer_storage(c, icerik, nullptr) + 16);
                fz_append_string(c, gorunmez, "3 Tr\n");
                unsigned char *veri = nullptr;
                const size_t n = fz_buffer_storage(c, icerik, &veri);
                // aygıtın yazdığı açık kip ayarlarını da görünmez yap
                for (size_t i = 0; i < n; ++i) {
                    if (i + 3 < n && veri[i] >= '0' && veri[i] <= '7' && veri[i + 1] == ' ' && veri[i + 2] == 'T' && veri[i + 3] == 'r' &&
                        (i == 0 || veri[i - 1] == ' ' || veri[i - 1] == '\n')) {
                        fz_append_byte(c, gorunmez, '3');
                        continue;
                    }
                    fz_append_byte(c, gorunmez, veri[i]);
                }
                fz_drop_buffer(c, icerik);
                icerik = gorunmez;
                x = pdf_new_xobject(c, p->doc, fz_make_rect(0, 0, float(ps.width()), float(ps.height())), fz_identity, res, icerik);
            });
            yerlestir(p, x, ps.width(), ps.height(), QPointF(ps.width() / 2, ps.height() / 2), 0, 1, false, "ocr");
        } catch (...) {
            fz_drop_device(c, dev);
            fz_drop_buffer(c, icerik);
            pdf_drop_obj(c, res);
            pdf_drop_obj(c, x);
            throw;
        }
        fz_drop_device(c, dev);
        fz_drop_buffer(c, icerik);
        pdf_drop_obj(c, res);
        pdf_drop_obj(c, x);
    });
}

namespace {
void aciklamalariDonustur(pdf_page *p, fz_matrix m);
} // namespace

void rasterizePages(Document &doc, const QList<int> &pages, int dpi)
{
    rasterizePages(doc, pages, dpi, [](int, const QImage &r) { return r; });
}

void rasterizePages(Document &doc, const QList<int> &pages, int dpi, const std::function<QImage(int, const QImage &)> &filter)
{
    // Önce çiz (belge değişmeden), sonra tek adımda değiştir
    QHash<int, QImage> resimler;
    for (int n : pages)
        resimler.insert(n, filter(n, doc.render(n, dpi / 72.0, false)));
    sayfalarda(doc, pages, "Sayfaları rasterleştir", [&](pdf_page *p, int n) {
        fz_context *c = C();
        const QSizeF ps = gorunenBoyut(p);
        fz_matrix ctm = fz_identity;
        muCall([&] { pdf_page_transform(c, p, nullptr, &ctm); });
        // eski PDF uzayı -> yeni (döndürmesiz, görünen boyutta) PDF uzayı
        const fz_matrix m = fz_concat(ctm, fz_make_matrix(1, 0, 0, -1, 0, float(ps.height())));
        pdf_obj *x = resimNesnesi(p->doc, resimler.value(n), ps.width(), ps.height());
        try {
            muCall([&] {
                pdf_obj *res = pdf_new_dict(c, p->doc, 1);
                pdf_obj *xd = pdf_dict_put_dict(c, res, PDF_NAME(XObject), 1);
                pdf_dict_puts(c, xd, "Sayfa", x);
                pdf_dict_put_drop(c, p->obj, PDF_NAME(Resources), res);
                fz_buffer *b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>("/Sayfa Do\n"), 10);
                pdf_obj *akis = pdf_add_stream(c, p->doc, b, nullptr, 0);
                fz_drop_buffer(c, b);
                pdf_dict_put_drop(c, p->obj, PDF_NAME(Contents), akis);
                pdf_dict_put_rect(c, p->obj, PDF_NAME(MediaBox), fz_make_rect(0, 0, float(ps.width()), float(ps.height())));
                pdf_dict_put_int(c, p->obj, PDF_NAME(Rotate), 0);
                for (pdf_obj *k : {PDF_NAME(CropBox), PDF_NAME(TrimBox), PDF_NAME(ArtBox), PDF_NAME(BleedBox), PDF_NAME(Group)})
                    pdf_dict_del(c, p->obj, k);
            });
        } catch (...) {
            pdf_drop_obj(c, x);
            throw;
        }
        pdf_drop_obj(c, x);
        aciklamalariDonustur(p, m);
    });
}

namespace {
int isaretSayisi(pdf_page *p, const char *tur, bool sil)
{
    fz_context *c = C();
    int adet = 0;
    muCall([&] {
        pdf_obj *icerik = pdf_dict_get(c, p->obj, PDF_NAME(Contents));
        if (!pdf_is_array(c, icerik))
            return;
        for (int i = pdf_array_len(c, icerik) - 1; i >= 0; --i) {
            pdf_obj *a = pdf_array_get(c, icerik, i);
            const char *ad = pdf_to_name(c, pdf_dict_gets(c, a, "PAMark"));
            if (ad && std::strcmp(ad, tur) == 0) {
                ++adet;
                if (sil)
                    pdf_array_delete(c, icerik, i);
            }
        }
    });
    return adet;
}
} // namespace

int removeMarks(Document &doc, Kind kind)
{
    int adet = 0;
    const int n = doc.pageCount();
    doc.edit("İşaretleri kaldır", [&] {
        for (int i = 0; i < n; ++i) {
            Sayfa s(doc, i);
            adet += isaretSayisi(s.p, kindName(kind), true);
        }
    });
    return adet;
}

int countMarks(const Document &doc, Kind kind)
{
    if (!doc.isPdf())
        return 0;
    int adet = 0;
    for (int i = 0, n = doc.pageCount(); i < n; ++i) {
        Sayfa s(doc, i);
        adet += isaretSayisi(s.p, kindName(kind), false);
    }
    return adet;
}

// ================================================================ geometri

namespace {

fz_rect kutuOku(pdf_obj *sayfa, pdf_obj *ad)
{
    fz_rect r = fz_empty_rect;
    muCall([&] {
        pdf_obj *o = pdf_dict_get_inheritable(C(), sayfa, ad);
        if (pdf_is_array(C(), o))
            r = pdf_to_rect(C(), o);
    });
    return r;
}

// Görünen (MuPDF) uzaydaki dikdörtgeni CropBox yapar
void kirpmaKutusu(pdf_page *p, fz_rect gorunen)
{
    fz_context *c = C();
    muCall([&] {
        fz_matrix ctm;
        fz_rect mb;
        pdf_page_transform(c, p, &mb, &ctm);
        fz_rect r = fz_transform_rect(gorunen, fz_invert_matrix(ctm));
        fz_rect medya = pdf_to_rect(c, pdf_dict_get_inheritable(c, p->obj, PDF_NAME(MediaBox)));
        r = fz_intersect_rect(r, medya);
        if (fz_is_empty_rect(r) || r.x1 - r.x0 < 5 || r.y1 - r.y0 < 5)
            fz_throw(c, FZ_ERROR_ARGUMENT, "Kırpma alanı çok küçük.");
        pdf_dict_put_rect(c, p->obj, PDF_NAME(CropBox), r);
    });
}

// Açıklama ve alan geometrisini PDF uzayında matrisle dönüştürür
void aciklamalariDonustur(pdf_page *p, fz_matrix m)
{
    fz_context *c = C();
    muCall([&] {
        pdf_obj *liste = pdf_dict_get(c, p->obj, PDF_NAME(Annots));
        for (int i = 0, n = pdf_array_len(c, liste); i < n; ++i) {
            pdf_obj *a = pdf_array_get(c, liste, i);
            pdf_obj *r = pdf_dict_get(c, a, PDF_NAME(Rect));
            if (pdf_is_array(c, r))
                pdf_dict_put_rect(c, a, PDF_NAME(Rect), fz_transform_rect(pdf_to_rect(c, r), m));
            for (pdf_obj *anahtar : {PDF_NAME(QuadPoints), PDF_NAME(Vertices), PDF_NAME(L), PDF_NAME(CL)}) {
                pdf_obj *dz = pdf_dict_get(c, a, anahtar);
                for (int k = 0; k + 1 < pdf_array_len(c, dz); k += 2) {
                    fz_point q = fz_transform_point(fz_make_point(pdf_array_get_real(c, dz, k), pdf_array_get_real(c, dz, k + 1)), m);
                    pdf_array_put_real(c, dz, k, q.x);
                    pdf_array_put_real(c, dz, k + 1, q.y);
                }
            }
            pdf_obj *ink = pdf_dict_get(c, a, PDF_NAME(InkList));
            for (int s = 0; s < pdf_array_len(c, ink); ++s) {
                pdf_obj *dz = pdf_array_get(c, ink, s);
                for (int k = 0; k + 1 < pdf_array_len(c, dz); k += 2) {
                    fz_point q = fz_transform_point(fz_make_point(pdf_array_get_real(c, dz, k), pdf_array_get_real(c, dz, k + 1)), m);
                    pdf_array_put_real(c, dz, k, q.x);
                    pdf_array_put_real(c, dz, k + 1, q.y);
                }
            }
        }
    });
}

} // namespace

void cropMargins(Document &doc, const QList<int> &pages, const QMarginsF &m)
{
    sayfalarda(doc, pages, "Sayfaları kırp", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        kirpmaKutusu(p, fz_make_rect(float(m.left()), float(m.top()), float(ps.width() - m.right()), float(ps.height() - m.bottom())));
    });
}

void autoCrop(Document &doc, const QList<int> &pages, double padding)
{
    sayfalarda(doc, pages, "Kenarları otomatik kırp", [&](pdf_page *p, int) {
        fz_rect kutu = fz_empty_rect, sinir;
        fz_device *dev = nullptr;
        try {
            muCall([&] {
                sinir = fz_bound_page(C(), &p->super);
                dev = fz_new_bbox_device(C(), &kutu);
                fz_run_page_contents(C(), &p->super, dev, fz_identity, nullptr);
                fz_close_device(C(), dev);
            });
        } catch (...) {
            fz_drop_device(C(), dev);
            throw;
        }
        fz_drop_device(C(), dev);
        if (fz_is_empty_rect(kutu))
            return;   // boş sayfa
        kutu = fz_intersect_rect(fz_expand_rect(kutu, float(padding)), sinir);
        kirpmaKutusu(p, kutu);
    });
}

void resetCrop(Document &doc, const QList<int> &pages)
{
    sayfalarda(doc, pages, "Kırpmayı kaldır", [&](pdf_page *p, int) {
        muCall([&] {
            pdf_dict_del(C(), p->obj, PDF_NAME(CropBox));
            pdf_dict_del(C(), p->obj, PDF_NAME(TrimBox));
            pdf_dict_del(C(), p->obj, PDF_NAME(ArtBox));
            pdf_dict_del(C(), p->obj, PDF_NAME(BleedBox));
        });
    });
}

void resizePages(Document &doc, const QList<int> &pages, QSizeF target)
{
    if (target.width() < 10 || target.height() < 10)
        throw MuError("Geçersiz kağıt boyutu.");
    sayfalarda(doc, pages, "Sayfaları yeniden boyutlandır", [&](pdf_page *p, int) {
        fz_context *c = C();
        fz_rect mb = kutuOku(p->obj, PDF_NAME(MediaBox));
        fz_rect cb = kutuOku(p->obj, PDF_NAME(CropBox));
        if (fz_is_empty_rect(cb))
            cb = mb;
        else
            cb = fz_intersect_rect(cb, mb);
        int donus = 0;
        muCall([&] { donus = pdf_to_int(c, pdf_dict_get_inheritable(c, p->obj, PDF_NAME(Rotate))); });
        donus = ((donus % 360) + 360) % 360;
        double pw = target.width(), ph = target.height();
        if (donus == 90 || donus == 270)
            std::swap(pw, ph);
        const double cw = cb.x1 - cb.x0, ch = cb.y1 - cb.y0;
        const double s = qMin(pw / cw, ph / ch);
        const double dx = (pw - cw * s) / 2 - cb.x0 * s, dy = (ph - ch * s) / 2 - cb.y0 * s;
        const fz_matrix m = fz_make_matrix(float(s), 0, 0, float(s), float(dx), float(dy));
        const QByteArray bas = QStringLiteral("q %1 0 0 %1 %2 %3 cm\n").arg(s, 0, 'f', 6).arg(dx, 0, 'f', 4).arg(dy, 0, 'f', 4).toLatin1();
        pdf_obj *q1 = isaretliAkis(p->doc, bas, "resize");
        pdf_obj *q2 = isaretliAkis(p->doc, "\nQ\n", "resize");
        try {
            muCall([&] {
                pdf_obj *eski = pdf_dict_get(c, p->obj, PDF_NAME(Contents));
                pdf_obj *yeni = pdf_new_array(c, p->doc, 4);
                pdf_array_push(c, yeni, q1);
                if (pdf_is_array(c, eski))
                    for (int i = 0, n = pdf_array_len(c, eski); i < n; ++i)
                        pdf_array_push(c, yeni, pdf_array_get(c, eski, i));
                else if (eski)
                    pdf_array_push(c, yeni, eski);
                pdf_array_push(c, yeni, q2);
                pdf_dict_put_drop(c, p->obj, PDF_NAME(Contents), yeni);
                pdf_dict_put_rect(c, p->obj, PDF_NAME(MediaBox), fz_make_rect(0, 0, float(pw), float(ph)));
                for (pdf_obj *k : {PDF_NAME(CropBox), PDF_NAME(TrimBox), PDF_NAME(ArtBox), PDF_NAME(BleedBox)})
                    pdf_dict_del(c, p->obj, k);
            });
        } catch (...) {
            pdf_drop_obj(c, q1);
            pdf_drop_obj(c, q2);
            throw;
        }
        pdf_drop_obj(c, q1);
        pdf_drop_obj(c, q2);
        aciklamalariDonustur(p, m);
    });
}

void addMargins(Document &doc, const QList<int> &pages, const QMarginsF &m)
{
    sayfalarda(doc, pages, "Kenar boşluğu ekle", [&](pdf_page *p, int) {
        const QSizeF ps = gorunenBoyut(p);
        muCall([&] {
            fz_context *c = C();
            fz_matrix ctm;
            pdf_page_transform(c, p, nullptr, &ctm);
            const fz_rect yeniG = fz_make_rect(float(-m.left()), float(-m.top()), float(ps.width() + m.right()),
                                               float(ps.height() + m.bottom()));
            const fz_rect yeni = fz_transform_rect(yeniG, fz_invert_matrix(ctm));
            fz_rect mb = pdf_to_rect(c, pdf_dict_get_inheritable(c, p->obj, PDF_NAME(MediaBox)));
            pdf_dict_put_rect(c, p->obj, PDF_NAME(MediaBox), fz_union_rect(mb, yeni));
            if (pdf_dict_get(c, p->obj, PDF_NAME(CropBox)))
                pdf_dict_put_rect(c, p->obj, PDF_NAME(CropBox), yeni);
        });
    });
}

QList<QList<int>> findDuplicatePages(const Document &doc)
{
    QHash<QByteArray, QList<int>> gruplar;
    QList<QByteArray> sira;
    const int n = doc.pageCount();
    for (int i = 0; i < n; ++i) {
        QCryptographicHash h(QCryptographicHash::Sha1);
        h.addData(doc.pageText(i).simplified().toUtf8());
        // küçük gri tonlu çizimin fark özeti (dHash)
        const QSizeF ps = doc.pageSize(i);
        const QImage img = doc.render(i, 48.0 / qMax(1.0, ps.width()), true).convertToFormat(QImage::Format_Grayscale8)
                               .scaled(9, 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        quint64 d = 0;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                d = (d << 1) | (qGray(img.pixel(x, y)) > qGray(img.pixel(x + 1, y)) ? 1 : 0);
        h.addData(QByteArray::number(d));
        h.addData(QByteArray::number(qRound(ps.width())) + 'x' + QByteArray::number(qRound(ps.height())));
        const QByteArray anahtar = h.result();
        if (!gruplar.contains(anahtar))
            sira.append(anahtar);
        gruplar[anahtar].append(i);
    }
    QList<QList<int>> sonuc;
    for (const QByteArray &a : sira)
        if (gruplar[a].size() > 1)
            sonuc.append(gruplar[a]);
    return sonuc;
}

} // namespace pa::marks

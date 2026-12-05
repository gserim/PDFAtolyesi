#include "core/Reflow.h"

#include <QBuffer>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

#include "core/Document.h"

namespace pa::reflow {

namespace {

inline fz_context *C() { return ctx(); }
inline QRectF qr(const fz_rect &r) { return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)); }

// ================================================================ yazı tipi adları
struct YaziBilgi {
    QString aile;
    bool bold = false, italic = false;
};

QString bosluklaKelime(QString s)
{
    // "TimesNewRoman" → "Times New Roman"
    static const QRegularExpression buyuk(QStringLiteral("(?<=[a-z])(?=[A-Z])"));
    s.replace(buyuk, QStringLiteral(" "));
    return s.simplified();
}

} // namespace

QString cleanFontName(const QString &raw, bool *boldOut, bool *italicOut)
{
    QString s = raw;
    const int art = s.indexOf(QLatin1Char('+'));
    if (art == 6)
        s = s.mid(7);
    bool bold = false, italic = false;
    const QString kucuk = s.toLower();
    if (kucuk.contains(QLatin1String("bold")) || kucuk.contains(QLatin1String("black")) || kucuk.contains(QLatin1String("heavy")) ||
        kucuk.contains(QLatin1String("semibold")) || kucuk.contains(QLatin1String("demi")))
        bold = true;
    if (kucuk.contains(QLatin1String("italic")) || kucuk.contains(QLatin1String("oblique")))
        italic = true;
    // PostScript adları
    static const QList<QPair<QString, QString>> bilinen = {
        {QStringLiteral("timesnewroman"), QStringLiteral("Times New Roman")}, {QStringLiteral("times-"), QStringLiteral("Times New Roman")},
        {QStringLiteral("times"), QStringLiteral("Times New Roman")}, {QStringLiteral("arial"), QStringLiteral("Arial")},
        {QStringLiteral("helvetica"), QStringLiteral("Arial")}, {QStringLiteral("couriernew"), QStringLiteral("Courier New")},
        {QStringLiteral("courier"), QStringLiteral("Courier New")}, {QStringLiteral("calibri"), QStringLiteral("Calibri")},
        {QStringLiteral("cambria"), QStringLiteral("Cambria")}, {QStringLiteral("verdana"), QStringLiteral("Verdana")},
        {QStringLiteral("tahoma"), QStringLiteral("Tahoma")}, {QStringLiteral("georgia"), QStringLiteral("Georgia")},
        {QStringLiteral("segoeui"), QStringLiteral("Segoe UI")}, {QStringLiteral("trebuchet"), QStringLiteral("Trebuchet MS")},
        {QStringLiteral("garamond"), QStringLiteral("Garamond")}, {QStringLiteral("consolas"), QStringLiteral("Consolas")},
        {QStringLiteral("liberationsans"), QStringLiteral("Liberation Sans")}, {QStringLiteral("liberationserif"), QStringLiteral("Liberation Serif")},
        {QStringLiteral("dejavusans"), QStringLiteral("DejaVu Sans")}, {QStringLiteral("dejavuserif"), QStringLiteral("DejaVu Serif")},
        {QStringLiteral("dejavusansmono"), QStringLiteral("DejaVu Sans Mono")}, {QStringLiteral("symbol"), QStringLiteral("Symbol")}};
    QString kompakt = kucuk;
    kompakt.remove(QLatin1Char(' ')).remove(QLatin1Char('_'));
    QString sonuc;
    // en uzun eşleşme
    int enUzun = 0;
    for (const auto &b : bilinen)
        if (kompakt.startsWith(b.first) && b.first.size() > enUzun) {
            enUzun = int(b.first.size());
            sonuc = b.second;
        }
    if (sonuc.isEmpty()) {
        QString t = s;
        const int tire = t.indexOf(QLatin1Char('-'));
        if (tire > 0)
            t = t.left(tire);
        static const QRegularExpression son(QStringLiteral("(PSMT|MT|PS|Regular|Book|Roman|Bold|Italic|Oblique|Light|Medium)+$"));
        t.remove(son);
        sonuc = bosluklaKelime(t);
        // "DejaVu Sans Book" gibi sonek kalmışsa temizle
        sonuc.remove(QRegularExpression(QStringLiteral("\\s+(Book|Regular|Roman)$")));
    }
    if (sonuc.isEmpty())
        sonuc = QStringLiteral("Arial");
    if (boldOut)
        *boldOut = bold;
    if (italicOut)
        *italicOut = italic;
    return sonuc;
}

QString Para::plain() const
{
    QString s;
    for (const Run &r : runs)
        s += r.text;
    return s;
}

QString Cell::plain() const
{
    QStringList l;
    for (const Para &p : paras)
        l << p.plain();
    return l.join(QLatin1Char('\n'));
}

QList<QStringList> Table::grid() const
{
    QList<QStringList> g;
    for (int r = 0; r < rows(); ++r)
        g.append(QStringList(cols(), QString()));
    for (const Cell &c : cells)
        if (c.row < rows() && c.col < cols())
            g[c.row][c.col] = c.plain();
    return g;
}

namespace {

// ================================================================ ham veriler
struct Kar {
    char32_t c = 0;
    QRectF box;
    double size = 11;
    double baseY = 0;
    QString font;
    bool bold = false, italic = false;
    QColor color = Qt::black;
};

struct Satir {
    QRectF box;
    double baseline = 0;
    double size = 11;
    QList<Kar> kar;
    int blokNo = 0;
    bool tuketildi = false;

    QString metin() const
    {
        QString s;
        for (const Kar &k : kar)
            s += QString::fromUcs4(&k.c, 1);
        return s;
    }
};

struct Seg {            // eksene hizalı çizgi
    bool yatay = true;
    double sabit = 0;   // yatay: y, dikey: x
    double a = 0, b = 0;
};

struct Ham {
    QList<Satir> satirlar;
    QList<Image> resimler;
    QList<Seg> cizgiler;
};

struct SegAygit {
    fz_device super;
    QList<Seg> *liste;
    double w, h;
};

struct YolDurum {
    QList<Seg> *liste;
    fz_matrix m;
    double cx = 0, cy = 0, sx = 0, sy = 0;
    bool kalin = false;   // ince dolgu dikdörtgen mi
};

void segEkle(QList<Seg> *l, double x0, double y0, double x1, double y1)
{
    if (std::fabs(y1 - y0) < 0.6 && std::fabs(x1 - x0) >= 3)
        l->append({true, (y0 + y1) / 2, std::min(x0, x1), std::max(x0, x1)});
    else if (std::fabs(x1 - x0) < 0.6 && std::fabs(y1 - y0) >= 3)
        l->append({false, (x0 + x1) / 2, std::min(y0, y1), std::max(y0, y1)});
}

fz_point dn(const YolDurum *d, float x, float y) { return fz_transform_point(fz_make_point(x, y), d->m); }

void yMove(fz_context *, void *a, float x, float y)
{
    auto *d = static_cast<YolDurum *>(a);
    const fz_point p = dn(d, x, y);
    d->cx = d->sx = p.x;
    d->cy = d->sy = p.y;
}
void yLine(fz_context *, void *a, float x, float y)
{
    auto *d = static_cast<YolDurum *>(a);
    const fz_point p = dn(d, x, y);
    segEkle(d->liste, d->cx, d->cy, p.x, p.y);
    d->cx = p.x;
    d->cy = p.y;
}
void yCurve(fz_context *, void *a, float, float, float, float, float x3, float y3)
{
    auto *d = static_cast<YolDurum *>(a);
    const fz_point p = dn(d, x3, y3);
    d->cx = p.x;
    d->cy = p.y;
}
void yClose(fz_context *, void *a)
{
    auto *d = static_cast<YolDurum *>(a);
    segEkle(d->liste, d->cx, d->cy, d->sx, d->sy);
    d->cx = d->sx;
    d->cy = d->sy;
}
void yRect(fz_context *, void *a, float x1, float y1, float x2, float y2)
{
    auto *d = static_cast<YolDurum *>(a);
    const fz_point p1 = dn(d, x1, y1), p2 = dn(d, x2, y1), p3 = dn(d, x2, y2), p4 = dn(d, x1, y2);
    segEkle(d->liste, p1.x, p1.y, p2.x, p2.y);
    segEkle(d->liste, p2.x, p2.y, p3.x, p3.y);
    segEkle(d->liste, p3.x, p3.y, p4.x, p4.y);
    segEkle(d->liste, p4.x, p4.y, p1.x, p1.y);
}

const fz_path_walker g_yurur = {yMove, yLine, yCurve, yClose, nullptr, nullptr, nullptr, yRect};

void cbStroke(fz_context *c, fz_device *dev, const fz_path *p, const fz_stroke_state *, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    auto *d = reinterpret_cast<SegAygit *>(dev);
    YolDurum st;
    st.liste = d->liste;
    st.m = m;
    fz_walk_path(c, p, &g_yurur, &st);
}

void cbFill(fz_context *c, fz_device *dev, const fz_path *p, int, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    auto *d = reinterpret_cast<SegAygit *>(dev);
    const fz_rect r = fz_bound_path(c, p, nullptr, m);
    const double w = r.x1 - r.x0, h = r.y1 - r.y0;
    // yalnızca ince dikdörtgen dolgular çizgi sayılır (Word/LibreOffice tablo kenarlıkları)
    if (h <= 2.5 && w >= 4 && w < d->w * 0.995)
        d->liste->append({true, (r.y0 + r.y1) / 2, r.x0, r.x1});
    else if (w <= 2.5 && h >= 4 && h < d->h * 0.995)
        d->liste->append({false, (r.x0 + r.x1) / 2, r.y0, r.y1});
}

QByteArray resimBaytlari(fz_image *im, QString *ext)
{
    fz_context *c = C();
    QByteArray sonuc;
    fz_buffer *buf = nullptr;
    fz_var(buf);
    try {
        muCall([&] {
            fz_compressed_buffer *cb = fz_compressed_image_buffer(c, im);
            if (cb && cb->buffer && cb->params.type == FZ_IMAGE_JPEG && !im->mask && !im->imagemask) {
                unsigned char *v = nullptr;
                const size_t n = fz_buffer_storage(c, cb->buffer, &v);
                sonuc = QByteArray(reinterpret_cast<const char *>(v), qsizetype(n));
                *ext = QStringLiteral("jpeg");
                return;
            }
            buf = fz_new_buffer_from_image_as_png(c, im, fz_default_color_params);
            unsigned char *v = nullptr;
            const size_t n = fz_buffer_storage(c, buf, &v);
            sonuc = QByteArray(reinterpret_cast<const char *>(v), qsizetype(n));
            *ext = QStringLiteral("png");
        });
    } catch (...) {
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_buffer(c, buf);
    return sonuc;
}

Ham hamOku(const Document &doc, int page, QSizeF *boyut)
{
    Ham h;
    fz_context *c = C();
    fz_page *pg = nullptr;
    fz_stext_page *st = nullptr;
    fz_rect sinir = fz_empty_rect;
    fz_var(pg);
    fz_var(st);
    try {
        muCall([&] {
            pg = fz_load_page(c, doc.fz(), page);
            sinir = fz_bound_page(c, pg);
            fz_stext_options o{};
            o.flags = FZ_STEXT_PRESERVE_IMAGES;
            st = fz_new_stext_page_from_page(c, pg, &o);
        });
        *boyut = QSizeF(sinir.x1 - sinir.x0, sinir.y1 - sinir.y0);

        QHash<fz_font *, YaziBilgi> yaziOnbellek;
        int blokNo = 0;
        for (fz_stext_block *bl = st->first_block; bl; bl = bl->next, ++blokNo) {
            if (bl->type == FZ_STEXT_BLOCK_IMAGE) {
                Image im;
                im.box = qr(bl->bbox);
                try {
                    im.data = resimBaytlari(bl->u.i.image, &im.ext);
                } catch (const std::exception &) {
                    continue;
                }
                if (!im.data.isEmpty() && im.box.width() > 2 && im.box.height() > 2)
                    h.resimler.append(im);
                continue;
            }
            if (bl->type != FZ_STEXT_BLOCK_TEXT)
                continue;
            for (fz_stext_line *ln = bl->u.t.first_line; ln; ln = ln->next) {
                Satir s;
                s.blokNo = blokNo;
                s.box = qr(ln->bbox);
                QHash<int, int> boyutlar;
                for (fz_stext_char *ch = ln->first_char; ch; ch = ch->next) {
                    Kar k;
                    k.c = char32_t(ch->c);
                    k.box = qr(fz_rect_from_quad(ch->quad));
                    k.size = ch->size;
                    k.baseY = ch->origin.y;
                    k.color = QColor((ch->argb >> 16) & 0xff, (ch->argb >> 8) & 0xff, ch->argb & 0xff);
                    if (ch->font) {
                        auto it = yaziOnbellek.find(ch->font);
                        if (it == yaziOnbellek.end()) {
                            YaziBilgi yb;
                            const QString ham = QString::fromUtf8(fz_font_name(c, ch->font));
                            bool b = false, i = false;
                            yb.aile = cleanFontName(ham, &b, &i);
                            yb.bold = b || fz_font_is_bold(c, ch->font);
                            yb.italic = i || fz_font_is_italic(c, ch->font);
                            it = yaziOnbellek.insert(ch->font, yb);
                        }
                        k.font = it->aile;
                        k.bold = it->bold || (ch->flags & FZ_STEXT_BOLD);
                        k.italic = it->italic;
                    } else {
                        k.font = QStringLiteral("Arial");
                    }
                    if (k.c == 0)
                        continue;
                    if (k.c != ' ')
                        boyutlar[qRound(k.size * 4)]++;
                    s.kar.append(k);
                    s.baseline = ch->origin.y;
                }
                if (s.kar.isEmpty())
                    continue;
                int enCok = 0;
                s.size = s.kar.first().size;
                for (auto it = boyutlar.begin(); it != boyutlar.end(); ++it)
                    if (it.value() > enCok) {
                        enCok = it.value();
                        s.size = it.key() / 4.0;
                    }
                // yalnızca boşluklardan oluşan satırları at
                bool dolu = false;
                for (const Kar &k : s.kar)
                    if (k.c != ' ' && k.c != 0xA0) {
                        dolu = true;
                        break;
                    }
                if (dolu)
                    h.satirlar.append(s);
            }
        }
        // çizgiler
        SegAygit *ad = reinterpret_cast<SegAygit *>(0);
        (void)ad;
        fz_device *dev = nullptr;
        fz_var(dev);
        try {
            muCall([&] {
                SegAygit *d = reinterpret_cast<SegAygit *>(fz_new_device_of_size(c, sizeof(SegAygit)));
                dev = &d->super;
                d->liste = &h.cizgiler;
                d->w = *boyut == QSizeF() ? 1e9 : boyut->width();
                d->h = boyut->height();
                dev->fill_path = cbFill;
                dev->stroke_path = cbStroke;
                fz_run_page_contents(c, pg, dev, fz_identity, nullptr);
                fz_close_device(c, dev);
            });
        } catch (...) {
            fz_drop_device(c, dev);
            throw;
        }
        fz_drop_device(c, dev);
    } catch (...) {
        fz_drop_stext_page(c, st);
        fz_drop_page(c, pg);
        throw;
    }
    fz_drop_stext_page(c, st);
    fz_drop_page(c, pg);
    return h;
}

// ================================================================ yardımcılar
bool benzer(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

QList<Run> calistir(const QList<Kar> &kar)
{
    QList<Run> runs;
    for (const Kar &k : kar) {
        QString ch = QString::fromUcs4(&k.c, 1);
        if (k.c == 0xA0)
            ch = QStringLiteral(" ");
        const bool bosluk = ch == QLatin1String(" ");
        if (!runs.isEmpty()) {
            Run &r = runs.last();
            // boşluklar mevcut çalıştırmaya eklenir; aksi halde biçim değişince yeni çalıştırma
            const bool ayni = r.font == k.font && r.bold == k.bold && r.italic == k.italic && r.color == k.color &&
                              std::fabs(r.size - k.size) < 0.26;
            if (ayni || bosluk) {
                r.text += ch;
                continue;
            }
        }
        Run r;
        r.text = ch;
        r.font = k.font;
        r.size = std::round(k.size * 2) / 2.0;
        r.bold = k.bold;
        r.italic = k.italic;
        r.color = k.color;
        runs.append(r);
    }
    // baş ve sondaki boşlukları kırp; çift boşlukları sadeleştir
    if (!runs.isEmpty()) {
        while (!runs.isEmpty()) {
            QString &t = runs.first().text;
            int i = 0;
            while (i < t.size() && t[i] == QLatin1Char(' '))
                ++i;
            t.remove(0, i);
            if (t.isEmpty())
                runs.removeFirst();
            else
                break;
        }
        while (!runs.isEmpty()) {
            QString &t = runs.last().text;
            while (t.endsWith(QLatin1Char(' ')))
                t.chop(1);
            if (t.isEmpty())
                runs.removeLast();
            else
                break;
        }
    }
    for (Run &r : runs) {
        static const QRegularExpression cift(QStringLiteral(" {2,}"));
        r.text.replace(cift, QStringLiteral(" "));
    }
    // boş çalıştırmaları ayıkla, boşluk-yalnız olanı komşuya kat
    QList<Run> temiz;
    for (const Run &r : runs) {
        if (r.text.isEmpty())
            continue;
        if (!temiz.isEmpty() && temiz.last().font == r.font && temiz.last().bold == r.bold && temiz.last().italic == r.italic &&
            temiz.last().color == r.color && std::fabs(temiz.last().size - r.size) < 0.26)
            temiz.last().text += r.text;
        else
            temiz.append(r);
    }
    return temiz;
}

QRectF birlestir(const QRectF &a, const QRectF &b) { return a.isNull() ? b : a.united(b); }


// Liste işaretinin ayrı bir satır/blok olarak çizildiği PDF'lerde (Word, LibreOffice) işareti metinle birleştirir
bool yalnizIsaret(const QString &t)
{
    const QString k = t.trimmed();
    if (k.isEmpty() || k.size() > 4)
        return false;
    static const QString madde = QString::fromUtf8("•▪●◦‣⁃∙·○■◆▶►–—-*\uF0B7\uF0A7\uF0D8\uF076");
    if (k.size() == 1 && madde.contains(k[0]))
        return true;
    static const QRegularExpression re(QStringLiteral(R"(^\(?(\d{1,3}|[a-z])[.)]$)"));
    return re.match(k).hasMatch();
}

void isaretleriBirlestir(QList<Satir> &sat)
{
    QList<Satir> sonuc;
    QVector<bool> atla(sat.size(), false);
    for (int i = 0; i < sat.size(); ++i) {
        if (atla[i])
            continue;
        const Satir &a = sat[i];
        if (yalnizIsaret(a.metin())) {
            int hedef = -1;
            double enYakin = 1e9;
            for (int j = 0; j < sat.size(); ++j) {
                if (j == i || atla[j] || yalnizIsaret(sat[j].metin()))
                    continue;
                const Satir &b = sat[j];
                if (std::fabs(b.baseline - a.baseline) > std::max(2.0, a.size * 0.5))
                    continue;
                const double aralik = b.box.left() - a.box.right();
                if (aralik < -1 || aralik > 60)
                    continue;
                if (aralik < enYakin) {
                    enYakin = aralik;
                    hedef = j;
                }
            }
            if (hedef >= 0) {
                Satir m = sat[hedef];
                QList<Kar> kar = a.kar;
                while (!kar.isEmpty() && kar.last().c == ' ')
                    kar.removeLast();
                Kar bosluk = kar.isEmpty() ? Kar() : kar.last();
                bosluk.c = ' ';
                kar.append(bosluk);
                kar += m.kar;
                m.kar = kar;
                m.box = a.box.united(m.box);
                m.blokNo = sat[hedef].blokNo;
                // hedefi yerinde güncelle
                if (hedef > i) {
                    sat[hedef] = m;
                    continue;          // işaret satırı atlanır
                }
                // hedef daha önce eklendi
                for (Satir &s : sonuc)
                    if (std::fabs(s.baseline - m.baseline) < 0.01 && s.kar.size() == sat[hedef].kar.size() && s.box == sat[hedef].box) {
                        s = m;
                        break;
                    }
                continue;
            }
        }
        sonuc.append(a);
    }
    sat = sonuc;
}

// ---------------------------------------------------------------- çizgili tablolar
struct Izgara {
    QRectF box;
    QVector<double> xs, ys;
    QList<Seg> yatay, dikey;
};

QVector<double> kumele(QList<double> v, double tol)
{
    std::sort(v.begin(), v.end());
    QVector<double> r;
    QList<double> grup;
    for (double x : v) {
        if (!grup.isEmpty() && x - grup.last() > tol) {
            double t = 0;
            for (double g : grup) t += g;
            r.append(t / grup.size());
            grup.clear();
        }
        grup.append(x);
    }
    if (!grup.isEmpty()) {
        double t = 0;
        for (double g : grup) t += g;
        r.append(t / grup.size());
    }
    return r;
}

// Yatay ve dikey çizgilerden bağlı kümeleri çıkarır
QList<Izgara> izgaralar(const QList<Seg> &tum, QSizeF sayfa)
{
    QList<Seg> yat, dik;
    for (const Seg &s : tum)
        (s.yatay ? yat : dik).append(s);
    const int ny = int(yat.size()), nd = int(dik.size());
    // birleşik küme: çizgiler kesişiyorsa aynı kümede
    QVector<int> ebeveyn(ny + nd);
    for (int i = 0; i < ny + nd; ++i) ebeveyn[i] = i;
    std::function<int(int)> bul = [&](int i) { return ebeveyn[i] == i ? i : ebeveyn[i] = bul(ebeveyn[i]); };
    const double tol = 2.5;
    for (int i = 0; i < ny; ++i)
        for (int j = 0; j < nd; ++j) {
            const Seg &h = yat[i], &v = dik[j];
            if (v.sabit >= h.a - tol && v.sabit <= h.b + tol && h.sabit >= v.a - tol && h.sabit <= v.b + tol)
                ebeveyn[bul(i)] = bul(ny + j);
        }
    QMap<int, Izgara> kumeler;
    for (int i = 0; i < ny; ++i) kumeler[bul(i)].yatay.append(yat[i]);
    for (int j = 0; j < nd; ++j) kumeler[bul(ny + j)].dikey.append(dik[j]);
    QList<Izgara> sonuc;
    for (auto it = kumeler.begin(); it != kumeler.end(); ++it) {
        Izgara &g = it.value();
        if (g.yatay.size() < 2 && g.dikey.size() < 2)
            continue;
        if (g.yatay.isEmpty() || g.dikey.isEmpty())
            continue;
        QList<double> xs, ys;
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (const Seg &s : g.yatay) {
            ys << s.sabit;
            x0 = std::min(x0, s.a); x1 = std::max(x1, s.b);
        }
        for (const Seg &s : g.dikey) {
            xs << s.sabit;
            y0 = std::min(y0, s.a); y1 = std::max(y1, s.b);
        }
        g.xs = kumele(xs, 2.5);
        g.ys = kumele(ys, 2.5);
        g.box = QRectF(QPointF(std::min(x0, g.xs.first()), std::min(y0, g.ys.first())),
                       QPointF(std::max(x1, g.xs.last()), std::max(y1, g.ys.last())));
        // sayfayı kaplayan çerçeve ya da çok küçük şekilleri at
        if (g.xs.size() < 2 || g.ys.size() < 2)
            continue;
        if (g.box.width() < 20 || g.box.height() < 8)
            continue;
        if (g.box.width() > sayfa.width() * 0.98 && g.box.height() > sayfa.height() * 0.98)
            continue;
        // ızgara hücreleri çok ince (dekoratif) ise at
        if ((g.xs.size() - 1) * (g.ys.size() - 1) > 4000)
            continue;
        sonuc.append(g);
    }
    return sonuc;
}

bool yatayVar(const Izgara &g, double y, double x0, double x1)
{
    // [x0,x1] aralığının büyük kısmı y konumunda bir yatay çizgiyle örtülüyor mu
    double kapli = 0;
    QList<QPair<double, double>> aralik;
    for (const Seg &s : g.yatay)
        if (benzer(s.sabit, y, 2.5)) {
            const double a = std::max(s.a, x0), b = std::min(s.b, x1);
            if (b > a) aralik.append({a, b});
        }
    std::sort(aralik.begin(), aralik.end());
    double son = x0;
    for (const auto &r : aralik) {
        const double a = std::max(r.first, son);
        if (r.second > a) {
            kapli += r.second - a;
            son = r.second;
        }
    }
    return kapli >= (x1 - x0) * 0.6;
}

bool dikeyVar(const Izgara &g, double x, double y0, double y1)
{
    double kapli = 0;
    QList<QPair<double, double>> aralik;
    for (const Seg &s : g.dikey)
        if (benzer(s.sabit, x, 2.5)) {
            const double a = std::max(s.a, y0), b = std::min(s.b, y1);
            if (b > a) aralik.append({a, b});
        }
    std::sort(aralik.begin(), aralik.end());
    double son = y0;
    for (const auto &r : aralik) {
        const double a = std::max(r.first, son);
        if (r.second > a) {
            kapli += r.second - a;
            son = r.second;
        }
    }
    return kapli >= (y1 - y0) * 0.6;
}

// Izgaradan hücre dikdörtgenleri (birleşik hücreler dahil)
Table tabloIzgaradan(const Izgara &g)
{
    Table t;
    t.ruled = true;
    t.box = g.box;
    t.colEdges = g.xs;
    t.rowEdges = g.ys;
    const int R = t.rows(), Cn = t.cols();
    QVector<QVector<bool>> kullanildi(R, QVector<bool>(Cn, false));
    for (int r = 0; r < R; ++r)
        for (int c = 0; c < Cn; ++c) {
            if (kullanildi[r][c])
                continue;
            int cs = 1, rs = 1;
            // sağ kenar yoksa genişlet
            while (c + cs < Cn && !dikeyVar(g, g.xs[c + cs], g.ys[r], g.ys[r + 1]))
                ++cs;
            // alt kenar yoksa (tüm genişlik boyunca) genişlet
            while (r + rs < R && !yatayVar(g, g.ys[r + rs], g.xs[c], g.xs[c + cs]))
                ++rs;
            for (int a = r; a < r + rs; ++a)
                for (int b = c; b < c + cs; ++b)
                    kullanildi[a][b] = true;
            Cell h;
            h.row = r; h.col = c; h.rowSpan = rs; h.colSpan = cs;
            h.box = QRectF(QPointF(g.xs[c], g.ys[r]), QPointF(g.xs[c + cs], g.ys[r + rs]));
            t.cells.append(h);
        }
    return t;
}

// ---------------------------------------------------------------- paragraflar
struct Baglam {
    double govdeBoyut = 11;
    QList<double> baslikBoyutlari;   // büyükten küçüğe
    QSizeF sayfa;
    double solSinir = 0, sagSinir = 0;
    Options opt;
};

struct Isaret {
    ListKind tur = ListKind::None;
    QString fmt;
    int baslangic = 1;
    int uzunluk = 0;       // isaret + boşluk karakter sayısı
};

Isaret listeIsareti(const QString &t)
{
    Isaret r;
    if (t.isEmpty())
        return r;
    const QChar c = t[0];
    static const QString madde = QString::fromUtf8("•▪●◦‣⁃∙·○■◆▶►–—-*");
    if (madde.contains(c) && t.size() >= 2 && (t[1] == QLatin1Char(' ') || t[1] == QChar(0xA0))) {
        // "-" ve "–" yalnızca ardından boşluk varsa madde işareti
        r.tur = ListKind::Bullet;
        r.uzunluk = 2;
        while (r.uzunluk < t.size() && t[r.uzunluk] == QLatin1Char(' '))
            ++r.uzunluk;
        return r;
    }
    static const QRegularExpression sayi(QStringLiteral(R"(^\(?(\d{1,3})[.)]\s+)"));
    static const QRegularExpression harf(QStringLiteral(R"(^\(?([a-z])[.)]\s+)"));
    auto m = sayi.match(t);
    if (m.hasMatch()) {
        r.tur = ListKind::Number;
        r.fmt = QStringLiteral("decimal");
        r.baslangic = m.captured(1).toInt();
        r.uzunluk = int(m.capturedLength(0));
        return r;
    }
    m = harf.match(t);
    if (m.hasMatch()) {
        r.tur = ListKind::Number;
        r.fmt = QStringLiteral("lowerLetter");
        r.baslangic = m.captured(1)[0].unicode() - u'a' + 1;
        r.uzunluk = int(m.capturedLength(0));
    }
    return r;
}

// Çalıştırmaların başından n karakter siler
void bastanSil(QList<Run> &runs, int n)
{
    while (n > 0 && !runs.isEmpty()) {
        QString &t = runs.first().text;
        if (t.size() <= n) {
            n -= int(t.size());
            runs.removeFirst();
        } else {
            t.remove(0, n);
            n = 0;
        }
    }
}

bool sayisalMi(const QString &s)
{
    static const QRegularExpression re(QStringLiteral(R"(^[\s(+\-−]*[\d.,]+\s*[%)€$₺]?[\s)]*$)"));
    return re.match(s).hasMatch();
}

struct SatirGrubu {
    QList<const Satir *> satirlar;
};

Para paragrafYap(const QList<const Satir *> &sat, const Baglam &b)
{
    Para p;
    p.lineCount = int(sat.size());
    QRectF kutu;
    double enSol = 1e9;
    for (const Satir *s : sat) {
        kutu = birlestir(kutu, s->box);
        enSol = std::min(enSol, s->box.left());
        p.lineBoxes.append(s->box);
    }
    p.box = kutu;
    p.firstBaseline = sat.first()->baseline;
    p.lastBaseline = sat.last()->baseline;
    p.size = sat.first()->size;
    // çalıştırmalar: satırlar boşlukla birleşir (tireleme sonu hariç)
    QList<Run> hepsi;
    for (int i = 0; i < sat.size(); ++i) {
        QList<Run> r = calistir(sat[i]->kar);
        if (r.isEmpty())
            continue;
        if (!hepsi.isEmpty()) {
            QString &son = hepsi.last().text;
            if (son.endsWith(QLatin1Char('-')) && son.size() > 1 && son[son.size() - 2].isLetter() && r.first().text[0].isLower())
                son.chop(1);
            else
                son += QLatin1Char(' ');
        }
        for (const Run &x : r) {
            if (!hepsi.isEmpty() && hepsi.last().font == x.font && hepsi.last().bold == x.bold && hepsi.last().italic == x.italic &&
                hepsi.last().color == x.color && std::fabs(hepsi.last().size - x.size) < 0.26)
                hepsi.last().text += x.text;
            else
                hepsi.append(x);
        }
    }
    p.runs = hepsi;

    // hizalama
    const double sol = b.solSinir, sag = b.sagSinir, orta = (sol + sag) / 2;
    const double gen = sag - sol;
    if (sat.size() == 1) {
        const QRectF k = sat.first()->box;
        if (benzer(k.center().x(), orta, 4) && k.left() - sol > 12 && sag - k.right() > 12)
            p.align = Align::Center;
        else if (benzer(k.right(), sag, 3) && k.left() - sol > gen * 0.25)
            p.align = Align::Right;
    } else {
        bool tumOrta = true, sagHizali = true, solHizali = true, dolgun = true;
        const double ortaP = kutu.center().x();
        for (int i = 0; i < sat.size(); ++i) {
            const QRectF k = sat[i]->box;
            if (!benzer(k.center().x(), ortaP, 3.5)) tumOrta = false;
            if (!benzer(k.right(), kutu.right(), 3)) sagHizali = false;
            if (i > 0 && !benzer(k.left(), sat[1]->box.left(), 3)) solHizali = false;
            if (i + 1 < sat.size() && !benzer(k.right(), kutu.right(), 3)) dolgun = false;
        }
        if (dolgun && sat.size() >= 3 && solHizali)
            p.align = Align::Justify;
        else if (tumOrta && !solHizali)
            p.align = Align::Center;
        else if (sagHizali && !solHizali && kutu.left() - sol > gen * 0.1)
            p.align = Align::Right;
    }

    // girintiler
    const double ikinciSol = sat.size() > 1 ? sat[1]->box.left() : sat.first()->box.left();
    p.indentLeft = std::max(0.0, ikinciSol - sol);
    p.firstLine = sat.first()->box.left() - ikinciSol;
    if (sat.size() == 1) {
        p.indentLeft = std::max(0.0, sat.first()->box.left() - sol);
        p.firstLine = 0;
    }
    if (std::fabs(p.firstLine) < 2)
        p.firstLine = 0;
    if (p.indentLeft < 2)
        p.indentLeft = 0;
    if (p.align == Align::Center || p.align == Align::Right) {
        p.indentLeft = 0;
        p.firstLine = 0;
    }
    // satır aralığı
    if (sat.size() >= 2) {
        const double d = (sat.last()->baseline - sat.first()->baseline) / (sat.size() - 1);
        const double m = d / (p.size * 1.17);
        p.lineMultiple = std::round(qBound(0.8, m, 3.0) * 20) / 20.0;
        if (std::fabs(p.lineMultiple - 1.0) < 0.07)
            p.lineMultiple = 1.0;
    }
    return p;
}

// satırların aynı paragrafa ait olup olmadığı
bool ayniParagraf(const Satir &a, const Satir &c, const Baglam &b, bool ortakSag)
{
    const double d = c.baseline - a.baseline;
    const double sz = std::max(a.size, c.size);
    if (d < sz * 0.55 || d > sz * 1.7)
        return false;
    if (std::fabs(a.size - c.size) > std::max(0.8, a.size * 0.12))
        return false;
    // yatay çakışma
    if (c.box.right() < a.box.left() || c.box.left() > a.box.right())
        return false;
    const bool ayniBlok = a.blokNo == c.blokNo;
    if (b.opt.lists && listeIsareti(c.metin().trimmed()).tur != ListKind::None)
        return false;
    // başlık benzeri tek satır ile gövde karışmasın
    const bool aKalin = !a.kar.isEmpty() && a.kar.first().bold, cKalin = !c.kar.isEmpty() && c.kar.first().bold;
    if (aKalin != cKalin && a.size >= b.govdeBoyut * 1.0 && !ayniBlok)
        return false;
    if (ayniBlok)
        return true;
    // farklı bloklar: hizalı ve önceki satır uzunsa devam
    if (d > sz * 1.4)
        return false;
    if (!benzer(a.box.left(), c.box.left(), sz * 0.6) && !(c.box.left() > a.box.left() && c.box.left() - a.box.left() < sz * 3))
        return false;
    return ortakSag - a.box.right() < sz * 3.5;
}

// ---------------------------------------------------------------- çizgisiz tablolar
struct Parca {
    QRectF box;
    QList<Kar> kar;
    QString metin() const
    {
        QString s;
        for (const Kar &k : kar) s += QString::fromUcs4(&k.c, 1);
        return s.trimmed();
    }
};

struct GorselSatir {
    QList<const Satir *> satirlar;
    double baseline = 0;
    double size = 11;
    QList<Parca> parcalar;
    QRectF box;
};

QList<Parca> parcala(const QList<const Satir *> &sat)
{
    // aynı görsel satırdaki tüm karakterleri x'e göre sırala, büyük boşlukta böl
    QList<Kar> hepsi;
    double sz = 0;
    for (const Satir *s : sat) {
        hepsi += s->kar;
        sz = std::max(sz, s->size);
    }
    std::sort(hepsi.begin(), hepsi.end(), [](const Kar &a, const Kar &b) { return a.box.left() < b.box.left(); });
    QList<Parca> r;
    Parca cur;
    double sonSag = -1e9;
    for (const Kar &k : hepsi) {
        if (k.c == ' ' || k.c == 0xA0) {
            if (!cur.kar.isEmpty())
                cur.kar.append(k);
            continue;
        }
        if (!cur.kar.isEmpty() && k.box.left() - sonSag > std::max(sz * 1.6, 11.0)) {
            while (!cur.kar.isEmpty() && cur.kar.last().c == ' ') cur.kar.removeLast();
            r.append(cur);
            cur = Parca();
        }
        cur.box = birlestir(cur.box, k.box);
        cur.kar.append(k);
        sonSag = std::max(sonSag, k.box.right());
    }
    if (!cur.kar.isEmpty()) {
        while (!cur.kar.isEmpty() && cur.kar.last().c == ' ') cur.kar.removeLast();
        r.append(cur);
    }
    return r;
}

// ---------------------------------------------------------------- hücre içeriği
QList<Para> hucreParagraflari(const QList<const Satir *> &sat, const Baglam &b, const QRectF &hucre)
{
    QList<Para> sonuc;
    if (sat.isEmpty())
        return sonuc;
    QList<const Satir *> sirali = sat;
    std::sort(sirali.begin(), sirali.end(), [](const Satir *a, const Satir *c) { return a->baseline < c->baseline; });
    QList<const Satir *> grup;
    Baglam hb = b;
    hb.solSinir = hucre.left();
    hb.sagSinir = hucre.right();
    auto bitir = [&] {
        if (grup.isEmpty()) return;
        Para p = paragrafYap(grup, hb);
        p.indentLeft = 0;
        p.firstLine = 0;
        p.spaceBefore = 0;
        const QString t = p.plain();
        if (p.align == Align::Left && sayisalMi(t) && std::fabs(p.box.right() - hucre.right()) < 6 && p.box.left() - hucre.left() > 4)
            p.align = Align::Right;
        else if (p.align == Align::Justify)
            p.align = Align::Left;
        sonuc.append(p);
        grup.clear();
    };
    for (const Satir *s : sirali) {
        if (!grup.isEmpty()) {
            const Satir *o = grup.last();
            const double d = s->baseline - o->baseline;
            if (d > std::max(s->size, o->size) * 1.45 || d < std::max(s->size, o->size) * 0.5)
                bitir();
        }
        grup.append(s);
    }
    bitir();
    return sonuc;
}

// Çizgi dışı karakterleri bir hücre sınırına göre satırlara ayırır
Satir kesit(const Satir &s, const QRectF &r)
{
    Satir k;
    k.blokNo = s.blokNo;
    k.size = s.size;
    k.baseline = s.baseline;
    for (const Kar &c : s.kar)
        if (r.contains(c.box.center()))
            k.kar.append(c);
    if (!k.kar.isEmpty()) {
        for (const Kar &c : k.kar)
            k.box = birlestir(k.box, c.box);
    }
    return k;
}

} // namespace

// ================================================================ analiz
namespace {

struct SayfaVerisi {
    Ham ham;
    QSizeF boyut;
    QList<Satir> kalanSatirlar;   // kopyalar: işaretçiler için kararlı depo
};

double ortancaBoyut(const QList<SayfaVerisi> &sv)
{
    QMap<int, int> h;
    for (const SayfaVerisi &s : sv)
        for (const Satir &l : s.ham.satirlar)
            for (const Kar &k : l.kar)
                if (k.c != ' ')
                    h[qRound(k.size * 2)]++;
    int enCok = 0, boyut = 22;
    for (auto it = h.begin(); it != h.end(); ++it)
        if (it.value() > enCok) {
            enCok = it.value();
            boyut = it.key();
        }
    return boyut / 2.0;
}

} // namespace

Result analyze(const Document &doc, const QList<int> &pages, const Options &opt, const Progress &prog)
{
    Result sonuc;
    QList<int> liste = pages;
    if (liste.isEmpty())
        for (int i = 0; i < doc.pageCount(); ++i)
            liste.append(i);

    QList<SayfaVerisi> veri;
    veri.reserve(liste.size());
    int k = 0;
    for (int pg : liste) {
        if (prog && !prog(k++, int(liste.size()) * 2))
            throw MuError("İptal edildi.");
        SayfaVerisi sv;
        sv.ham = hamOku(doc, pg, &sv.boyut);
        veri.append(sv);
    }
    sonuc.bodySize = ortancaBoyut(veri);

    // başlık boyutları (belge genelinde)
    Baglam gb;
    gb.govdeBoyut = sonuc.bodySize;
    gb.opt = opt;
    {
        QMap<int, int> boyutSayac;      // boyut*2 → karakter
        for (const SayfaVerisi &s : veri)
            for (const Satir &l : s.ham.satirlar)
                for (const Kar &c : l.kar)
                    if (c.c != ' ')
                        boyutSayac[qRound(c.size * 2)]++;
        QList<int> buyukler;
        for (auto it = boyutSayac.begin(); it != boyutSayac.end(); ++it)
            if (it.key() >= qRound(sonuc.bodySize * 2 * 1.18))
                buyukler.append(it.key());
        std::sort(buyukler.begin(), buyukler.end(), std::greater<int>());
        // yakın boyutları birleştir
        QList<double> sinif;
        for (int b : buyukler) {
            const double v = b / 2.0;
            if (sinif.isEmpty() || sinif.last() - v > 1.2)
                sinif.append(v);
        }
        gb.baslikBoyutlari = sinif;
    }

    // tekrar eden üst/alt bilgi adayları
    struct Aday { int sayfa; int satirNo; QString anahtar; double y; };
    QMap<QString, QList<Aday>> adaylar;

    k = 0;
    for (int vi = 0; vi < veri.size(); ++vi) {
        if (prog && !prog(int(liste.size()) + k++, int(liste.size()) * 2))
            throw MuError("İptal edildi.");
        SayfaVerisi &sv = veri[vi];
        Page sayfa;
        sayfa.index = liste[vi];
        sayfa.size = sv.boyut;
        Baglam b = gb;
        b.sayfa = sv.boyut;

        // metin kapsamı
        QRectF kapsam;
        for (const Satir &l : sv.ham.satirlar)
            kapsam = birlestir(kapsam, l.box);
        // tam sayfa resimleri (taranmış belge)
        QList<Image> akisResimleri;
        for (const Image &im : sv.ham.resimler) {
            const double alan = im.box.width() * im.box.height();
            if (alan > sv.boyut.width() * sv.boyut.height() * 0.72) {
                sayfa.backgrounds.append(im);
                sayfa.hasScanImage = true;
            } else if (opt.images) {
                akisResimleri.append(im);
            }
        }
        for (const Image &im : akisResimleri)
            kapsam = birlestir(kapsam, im.box);
        if (kapsam.isNull())
            kapsam = QRectF(36, 36, sv.boyut.width() - 72, sv.boyut.height() - 72);
        sayfa.content = kapsam;
        b.solSinir = kapsam.left();
        b.sagSinir = kapsam.right();
        {
            // sağ sınır: uzun satırların 90. yüzdeliği (başlık gibi tek satırlar sağ sınırı bozmasın)
            QList<double> sagLar;
            for (const Satir &l : sv.ham.satirlar)
                if (l.box.width() > kapsam.width() * 0.5)
                    sagLar << l.box.right();
            if (!sagLar.isEmpty()) {
                std::sort(sagLar.begin(), sagLar.end());
                b.sagSinir = sagLar[std::min<int>(int(sagLar.size()) - 1, int(sagLar.size() * 0.9))];
            }
        }

        QList<Satir> &satirlar = sv.ham.satirlar;
        isaretleriBirlestir(satirlar);
        // ---- çizgili tablolar ----
        QList<Table> tablolar;
        if (opt.tables) {
            const QList<Izgara> gl = izgaralar(sv.ham.cizgiler, sv.boyut);
            for (const Izgara &g : gl) {
                Table t = tabloIzgaradan(g);
                // metni hücrelere dağıt
                int dolu = 0;
                for (Cell &h : t.cells) {
                    QList<Satir> parcalar;
                    for (Satir &s : satirlar) {
                        if (!s.box.intersects(h.box.adjusted(-1, -1, 1, 1)))
                            continue;
                        Satir ks = kesit(s, h.box.adjusted(0.5, 0.5, -0.5, -0.5));
                        if (!ks.kar.isEmpty())
                            parcalar.append(ks);
                    }
                    QList<const Satir *> ptr;
                    for (const Satir &s : parcalar) ptr.append(&s);
                    h.paras = hucreParagraflari(ptr, b, h.box);
                    if (!h.paras.isEmpty()) ++dolu;
                }
                if (dolu == 0 && t.cells.size() < 4)
                    continue;     // metinsiz küçük şekil: tablo değil
                // tabloya giren satırları tüket
                for (Satir &s : satirlar) {
                    int icinde = 0;
                    for (const Kar &c : s.kar)
                        if (t.box.adjusted(-1, -1, 1, 1).contains(c.box.center()))
                            ++icinde;
                    if (icinde > 0 && icinde * 2 >= s.kar.size())
                        s.tuketildi = true;
                    else if (icinde > 0) {
                        // kısmen içeride: dışarıdaki kısım kalsın
                        QList<Kar> disari;
                        for (const Kar &c : s.kar)
                            if (!t.box.adjusted(-1, -1, 1, 1).contains(c.box.center()))
                                disari.append(c);
                        s.kar = disari;
                        s.box = QRectF();
                        for (const Kar &c : s.kar) s.box = birlestir(s.box, c.box);
                    }
                }
                tablolar.append(t);
            }
            QList<Satir> kalan;
            for (const Satir &s : satirlar)
                if (!s.tuketildi && !s.kar.isEmpty())
                    kalan.append(s);
            satirlar = kalan;
        }

        // ---- satırları okuma sırasına göre sırala ----
        // (MuPDF'nin blok sırası korunur; yalnızca blok içinde yukarıdan aşağı)
        // ---- çizgisiz tablolar ----
        if (opt.tables && opt.borderlessTables && !satirlar.isEmpty()) {
            // görsel satırlar
            QList<int> sira;
            for (int i = 0; i < satirlar.size(); ++i) sira << i;
            std::sort(sira.begin(), sira.end(), [&](int a, int c) {
                return satirlar[a].baseline < satirlar[c].baseline || (satirlar[a].baseline == satirlar[c].baseline && satirlar[a].box.left() < satirlar[c].box.left());
            });
            QList<GorselSatir> gs;
            for (int i : sira) {
                const Satir &s = satirlar[i];
                if (!gs.isEmpty() && benzer(gs.last().baseline, s.baseline, std::max(1.5, s.size * 0.4))) {
                    gs.last().satirlar.append(&s);
                    gs.last().box = birlestir(gs.last().box, s.box);
                } else {
                    GorselSatir g;
                    g.satirlar = {&s};
                    g.baseline = s.baseline;
                    g.size = s.size;
                    g.box = s.box;
                    gs.append(g);
                }
            }
            for (GorselSatir &g : gs)
                g.parcalar = parcala(g.satirlar);
            // ardışık çok parçalı satır grupları
            int i = 0;
            while (i < gs.size()) {
                if (gs[i].parcalar.size() < 2) { ++i; continue; }
                int j = i;
                while (j + 1 < gs.size() && gs[j + 1].parcalar.size() >= 2 &&
                       gs[j + 1].baseline - gs[j].baseline < std::max(gs[j].size, gs[j + 1].size) * 3.2)
                    ++j;
                const int n = j - i + 1;
                if (n >= 3) {
                    // en sık parça sayısı
                    QMap<int, int> sayac;
                    for (int r = i; r <= j; ++r) sayac[int(gs[r].parcalar.size())]++;
                    int modal = 0, enCok = 0;
                    for (auto it = sayac.begin(); it != sayac.end(); ++it)
                        if (it.value() > enCok) { enCok = it.value(); modal = it.key(); }
                    // tipik satırların izdüşümünden sütun bantları
                    QList<QPair<double, double>> araliklar;
                    for (int r = i; r <= j; ++r)
                        if (gs[r].parcalar.size() == modal)
                            for (const Parca &p : gs[r].parcalar) araliklar.append({p.box.left(), p.box.right()});
                    std::sort(araliklar.begin(), araliklar.end());
                    QList<QPair<double, double>> bantlar;
                    for (const auto &a : araliklar) {
                        if (!bantlar.isEmpty() && a.first - bantlar.last().second < 6)
                            bantlar.last().second = std::max(bantlar.last().second, a.second);
                        else
                            bantlar.append(a);
                    }
                    // kalite: bant sayısı = modal; kolon düzeni düzensiz değil; düz yazı değil
                    double ortUzunluk = 0;
                    int ps = 0;
                    for (int r = i; r <= j; ++r)
                        for (const Parca &p : gs[r].parcalar) { ortUzunluk += p.metin().size(); ++ps; }
                    ortUzunluk /= std::max(1, ps);
                    bool uygun = modal >= 2 && bantlar.size() == modal && enCok >= std::max(3, int(n * 0.6)) && ortUzunluk <= 38;
                    if (uygun && modal == 2) {
                        // iki sütunlu düz yazı: iki parça da uzunsa tablo sayma
                        int uzun = 0;
                        for (int r = i; r <= j; ++r)
                            if (gs[r].parcalar.size() == 2 && gs[r].parcalar[0].metin().size() > 30 && gs[r].parcalar[1].metin().size() > 30)
                                ++uzun;
                        if (uzun * 2 > n) uygun = false;
                    }
                    if (uygun) {
                        Table t;
                        t.ruled = false;
                        QRectF kutu;
                        t.colEdges.append(bantlar.first().first - 2);
                        for (int c = 0; c + 1 < bantlar.size(); ++c)
                            t.colEdges.append((bantlar[c].second + bantlar[c + 1].first) / 2);
                        t.colEdges.append(bantlar.last().second + 2);
                        for (int r = i; r <= j; ++r) {
                            const double ust = r == i ? gs[r].box.top() - 1 : (gs[r - 1].box.bottom() + gs[r].box.top()) / 2;
                            if (r == i) t.rowEdges.append(ust);
                            const double alt = r == j ? gs[r].box.bottom() + 1 : (gs[r].box.bottom() + gs[r + 1].box.top()) / 2;
                            t.rowEdges.append(alt);
                            kutu = birlestir(kutu, gs[r].box);
                            for (const Parca &p : gs[r].parcalar) {
                                // parçanın kapladığı bantlar
                                int c0 = -1, c1 = -1;
                                for (int c = 0; c < bantlar.size(); ++c)
                                    if (p.box.right() >= bantlar[c].first - 1 && p.box.left() <= bantlar[c].second + 1) {
                                        if (c0 < 0) c0 = c;
                                        c1 = c;
                                    }
                                if (c0 < 0) continue;
                                Cell h;
                                h.row = r - i;
                                h.col = c0;
                                h.colSpan = c1 - c0 + 1;
                                h.box = QRectF(QPointF(t.colEdges[c0], t.rowEdges[r - i]), QPointF(t.colEdges[c1 + 1], alt));
                                Satir ks;
                                ks.kar = p.kar;
                                ks.box = p.box;
                                ks.size = gs[r].size;
                                ks.baseline = gs[r].baseline;
                                static QList<Satir> dummy;
                                Para pa;
                                Baglam hb = b;
                                hb.solSinir = h.box.left();
                                hb.sagSinir = h.box.right();
                                pa = paragrafYap({&ks}, hb);
                                pa.indentLeft = 0;
                                pa.firstLine = 0;
                                if (pa.align == Align::Left && sayisalMi(pa.plain()) && p.box.left() - h.box.left() > 5)
                                    pa.align = Align::Right;
                                else if (pa.align != Align::Right)
                                    pa.align = Align::Left;
                                h.paras.append(pa);
                                t.cells.append(h);
                            }
                        }
                        t.box = kutu.adjusted(-2, -1, 2, 1);
                        for (int r = i; r <= j; ++r)
                            for (const Satir *s : gs[r].satirlar)
                                const_cast<Satir *>(s)->tuketildi = true;
                        tablolar.append(t);
                    }
                }
                i = j + 1;
            }
            QList<Satir> kalan;
            for (const Satir &s : satirlar)
                if (!s.tuketildi)
                    kalan.append(s);
            satirlar = kalan;
        }

        // ---- paragraflar ----
        QList<Para> paragraflar;
        {
            QList<const Satir *> grup;
            double sagMax = 0;
            for (const Satir &s : satirlar) sagMax = std::max(sagMax, s.box.right());
            for (int i = 0; i < satirlar.size(); ++i) {
                const Satir &s = satirlar[i];
                if (!grup.isEmpty() && !ayniParagraf(*grup.last(), s, b, b.sagSinir)) {
                    paragraflar.append(paragrafYap(grup, b));
                    grup.clear();
                }
                grup.append(&s);
            }
            if (!grup.isEmpty())
                paragraflar.append(paragrafYap(grup, b));
        }

        // ---- başlık, liste ----
        double enKucukIsaretSol = 1e9;
        for (const Para &p : paragraflar)
            if (opt.lists && listeIsareti(p.plain().trimmed()).tur != ListKind::None)
                enKucukIsaretSol = std::min(enKucukIsaretSol, p.box.left());
        for (Para &p : paragraflar) {
            const QString t = p.plain().trimmed();
            bool hepsiKalin = !p.runs.isEmpty();
            for (const Run &r : p.runs)
                if (!r.bold) hepsiKalin = false;
            bool baslik = false;
            if (opt.headings && p.lineCount <= 3 && t.size() <= 140) {
                for (int d = 0; d < gb.baslikBoyutlari.size() && d < 4; ++d)
                    if (std::fabs(p.size - gb.baslikBoyutlari[d]) < 1.3) {
                        p.headingLevel = d + 1;
                        baslik = true;
                        break;
                    }
                if (!baslik && hepsiKalin && p.lineCount == 1 && p.size >= gb.govdeBoyut * 0.98 && t.size() <= 90 &&
                    !t.endsWith(QLatin1Char('.')) && !t.endsWith(QLatin1Char(',')) && !t.endsWith(QLatin1Char(';'))) {
                    p.headingLevel = std::min<int>(4, int(gb.baslikBoyutlari.size()) + 1);
                    baslik = true;
                }
            }
            if (!baslik && opt.lists) {
                const Isaret is = listeIsareti(t);
                if (is.tur != ListKind::None) {
                    p.list = is.tur;
                    p.numFmt = is.fmt;
                    p.listStart = is.baslangic;
                    // işareti kaldır
                    const QString tam = p.plain();
                    int ofset = 0;
                    while (ofset < tam.size() && tam[ofset] == QLatin1Char(' ')) ++ofset;
                    bastanSil(p.runs, ofset + is.uzunluk);
                    const double metinSol = p.lineCount > 1 ? p.box.left() + p.indentLeft + std::max(0.0, p.firstLine < 0 ? -p.firstLine : 0.0) : p.box.left() + 18;
                    (void)metinSol;
                    p.listLevel = qBound(0, int(std::round((p.box.left() - enKucukIsaretSol) / 18.0)), 4);
                    // girinti Word'ün liste düzeniyle yönetilir
                    p.indentLeft = 0;
                    p.firstLine = 0;
                }
            }
        }
        // sütun atlaması (okuma sırasında yukarı sıçrama): sağ sütunu akışa katarken büyük girintiyi kaldır
        {
            double sutunSol = -1;
            for (int i = 1; i < paragraflar.size(); ++i) {
                Para &p = paragraflar[i];
                if (sutunSol >= 0 && benzer(p.box.left(), sutunSol, 6)) {
                    p.indentLeft = 0;
                    p.firstLine = std::max(0.0, p.firstLine);
                    continue;
                }
                if (p.box.top() < paragraflar[i - 1].box.top() - 1 && p.indentLeft > kapsam.width() * 0.25) {
                    sutunSol = p.box.left();
                    p.indentLeft = 0;
                    p.firstLine = std::max(0.0, p.firstLine);
                } else {
                    sutunSol = -1;
                }
            }
        }
        // liste grupları (art arda gelen aynı türdeki öğeler)
        {
            int grupNo = 0;
            ListKind onceki = ListKind::None;
            QString oncekiFmt;
            for (Para &p : paragraflar) {
                if (p.list == ListKind::None) {
                    onceki = ListKind::None;
                    continue;
                }
                if (p.list != onceki || (p.list == ListKind::Number && p.numFmt != oncekiFmt))
                    ++grupNo;
                p.listGroup = grupNo;
                onceki = p.list;
                oncekiFmt = p.numFmt;
            }
        }

        // ---- üst/alt bilgi adayları ----
        for (int i = 0; i < paragraflar.size(); ++i) {
            const Para &p = paragraflar[i];
            if (p.lineCount != 1)
                continue;
            const bool ustte = p.box.bottom() < sv.boyut.height() * 0.11;
            const bool altta = p.box.top() > sv.boyut.height() * 0.89;
            if (!ustte && !altta)
                continue;
            QString anahtar = p.plain().trimmed();
            static const QRegularExpression rakam(QStringLiteral(R"(\d+)"));
            anahtar.replace(rakam, QStringLiteral("#"));
            anahtar = QString(ustte ? QStringLiteral("U|") : QStringLiteral("A|")) + anahtar;
            adaylar[anahtar].append({vi, i, anahtar, p.box.top()});
        }

        // ---- blokları sırayla birleştir: tablo/resim konumuna göre araya gir ----
        struct Girdi { double ust; double sol; Block blok; };
        QList<Girdi> girdiler;
        double oncekiAlt = kapsam.top();
        // paragraflar kendi sırasını korur; tablolar ve resimler y konumuna göre eklenir
        QList<Block> bloklar;
        QList<Block> ekler;
        for (const Table &t : tablolar) {
            Block bl;
            bl.type = Block::TableBlock;
            bl.table = t;
            bl.box = t.box;
            ekler.append(bl);
        }
        for (const Image &im : akisResimleri) {
            Block bl;
            bl.type = Block::ImageBlock;
            bl.image = im;
            bl.box = im.box;
            ekler.append(bl);
        }
        std::sort(ekler.begin(), ekler.end(), [](const Block &a, const Block &c) { return a.box.top() < c.box.top(); });
        int ei = 0;
        for (int i = 0; i < paragraflar.size(); ++i) {
            while (ei < ekler.size() && ekler[ei].box.top() <= paragraflar[i].box.top() + 0.5) {
                bloklar.append(ekler[ei++]);
            }
            Block bl;
            bl.type = Block::Paragraph;
            bl.para = paragraflar[i];
            bl.box = paragraflar[i].box;
            bloklar.append(bl);
        }
        while (ei < ekler.size())
            bloklar.append(ekler[ei++]);
        // paragraf öncesi boşluklar
        for (int i = 0; i < bloklar.size(); ++i) {
            Block &bl = bloklar[i];
            const double alt = i == 0 ? kapsam.top() : bloklar[i - 1].box.bottom();
            if (bl.type == Block::Paragraph) {
                double bosluk = bl.box.top() - alt;
                if (i > 0 && bloklar[i - 1].type == Block::Paragraph) {
                    // taban çizgisi farkından doğal satır aralığını düş
                    const double d = bl.para.firstBaseline - bloklar[i - 1].para.lastBaseline;
                    const double dogal = bl.para.size * 1.17 * bl.para.lineMultiple;
                    bosluk = std::max(0.0, d - dogal);
                } else if (i == 0) {
                    bosluk = 0;
                }
                bl.para.spaceBefore = std::round(std::max(0.0, std::min(bosluk, 200.0)) * 2) / 2.0;
            }
            oncekiAlt = bl.box.bottom();
        }
        sayfa.blocks = bloklar;
        sonuc.pages.append(sayfa);
    }

    // ---- üst/alt bilgi kararı ----
    if (opt.headersFooters && sonuc.pages.size() >= 3) {
        const int esik = std::max(3, int(sonuc.pages.size() * 0.6));
        QSet<QPair<int, int>> kaldir;   // (sayfa indeksi, blok indeksi değil — paragraf eşleşmesi metinle yapılacak)
        QMap<int, QSet<QString>> sayfaAnahtarlari;
        for (auto it = adaylar.begin(); it != adaylar.end(); ++it) {
            QSet<int> sayfalar;
            for (const Aday &a : it.value()) sayfalar.insert(a.sayfa);
            if (sayfalar.size() < esik)
                continue;
            // y konumları tutarlı mı
            double ymin = 1e9, ymax = -1e9;
            for (const Aday &a : it.value()) { ymin = std::min(ymin, a.y); ymax = std::max(ymax, a.y); }
            if (ymax - ymin > 8)
                continue;
            for (int s : sayfalar) sayfaAnahtarlari[s].insert(it.key());
            const bool ust = it.key().startsWith(QLatin1String("U|"));
            // ilk örnekten üst/alt bilgi paragrafı
            const Aday &a0 = it.value().first();
            // paragraf bulunamıyorsa atla
            int bulunan = 0;
            Para ornek;
            {
                int pi = 0;
                for (const Block &bl : sonuc.pages[a0.sayfa].blocks) {
                    if (bl.type != Block::Paragraph) continue;
                    if (pi++ == a0.satirNo) { ornek = bl.para; bulunan = 1; break; }
                }
                (void)pi;
            }
            (void)bulunan;
            // numaraları sayfa numarası alanına çevir
            Para hp = ornek;
            {
                static const QRegularExpression rakam(QStringLiteral(R"(\d+)"));
                QList<Run> yeni;
                bool alanVar = false;
                for (const Run &r : hp.runs) {
                    const auto m = alanVar ? QRegularExpressionMatch() : rakam.match(r.text);
                    if (!m.hasMatch()) {
                        yeni.append(r);
                        continue;
                    }
                    alanVar = true;
                    Run once = r, alan = r, sonra = r;
                    once.text = r.text.left(m.capturedStart());
                    alan.text = QString();
                    alan.pageNumber = true;
                    sonra.text = r.text.mid(m.capturedEnd());
                    if (!once.text.isEmpty()) yeni.append(once);
                    yeni.append(alan);
                    if (!sonra.text.isEmpty()) yeni.append(sonra);
                }
                hp.runs = yeni;
            }
            hp.spaceBefore = 0;
            (ust ? sonuc.header : sonuc.footer).append(hp);
        }
        // yinelenen paragrafları gövdeden çıkar
        for (int pi = 0; pi < sonuc.pages.size(); ++pi) {
            Page &s = sonuc.pages[pi];
            QList<Block> yeni;
            for (const Block &bl : s.blocks) {
                if (bl.type == Block::Paragraph && bl.para.lineCount == 1) {
                    const bool ustte = bl.box.bottom() < s.size.height() * 0.11;
                    const bool altta = bl.box.top() > s.size.height() * 0.89;
                    if (ustte || altta) {
                        QString anahtar = bl.para.plain().trimmed();
                        static const QRegularExpression rakam(QStringLiteral(R"(\d+)"));
                        anahtar.replace(rakam, QStringLiteral("#"));
                        anahtar = QString(ustte ? QStringLiteral("U|") : QStringLiteral("A|")) + anahtar;
                        if (sayfaAnahtarlari.value(pi).contains(anahtar))
                            continue;
                    }
                }
                yeni.append(bl);
            }
            s.blocks = yeni;
        }
    }
    if (prog)
        prog(int(liste.size()) * 2, int(liste.size()) * 2);
    return sonuc;
}

} // namespace pa::reflow

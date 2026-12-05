#include "core/Layout.h"

#include <QMap>
#include <algorithm>
#include <vector>

#include "core/Document.h"

namespace pa::layout {

namespace {

struct Kaynak {
    pdf_obj *xobj = nullptr;     // Form XObject (yeni belgede)
    double w = 0, h = 0;         // görünen boyut
};

void yorumlariIsle(Document &d)
{
    try {
        muCall(d.context(), [&] { pdf_bake_document(d.context(), d.pdf(), 1, 1); });
    } catch (const MuError &) {
        // işlenecek yorum yoksa ya da bozuksa sessizce geç
    }
}

// Sayfanın içeriğini tek akışta toplar
fz_buffer *icerikBirlestir(fz_context *c, pdf_obj *sayfa)
{
    fz_buffer *tampon = fz_new_buffer(c, 1024);
    fz_try(c)
    {
        pdf_obj *ic = pdf_dict_get(c, sayfa, PDF_NAME(Contents));
        if (pdf_is_array(c, ic)) {
            for (int i = 0, n = pdf_array_len(c, ic); i < n; ++i) {
                fz_buffer *b = pdf_load_stream(c, pdf_array_get(c, ic, i));
                fz_try(c) {
                    fz_append_buffer(c, tampon, b);
                    fz_append_byte(c, tampon, '\n');
                }
                fz_always(c) fz_drop_buffer(c, b);
                fz_catch(c) fz_rethrow(c);
            }
        } else if (ic && pdf_is_stream(c, ic)) {
            fz_buffer *b = pdf_load_stream(c, ic);
            fz_try(c) fz_append_buffer(c, tampon, b);
            fz_always(c) fz_drop_buffer(c, b);
            fz_catch(c) fz_rethrow(c);
        }
    }
    fz_catch(c)
    {
        fz_drop_buffer(c, tampon);
        fz_rethrow(c);
    }
    return tampon;
}

// Yeni belgeye aktarılmış sayfadan Form XObject üretir
Kaynak xobjeUret(Document &out, int sayfaNo)
{
    fz_context *c = out.context();
    Kaynak k;
    muCall(c, [&] {
        pdf_page *pg = pdf_load_page(c, out.pdf(), sayfaNo);
        fz_try(c)
        {
            fz_rect sinirlar;
            fz_matrix ctm;
            pdf_page_transform(c, pg, &sinirlar, &ctm);
            const float w = sinirlar.x1 - sinirlar.x0, h = sinirlar.y1 - sinirlar.y0;
            // kullanıcı uzayı (y yukarı) -> görünen uzay (y yukarı, başlangıç sol alt)
            fz_matrix m = fz_concat(ctm, fz_make_matrix(1, 0, 0, -1, 0, h));
            fz_rect mb = pdf_to_rect(c, pdf_dict_get_inheritable(c, pg->obj, PDF_NAME(MediaBox)));
            fz_rect cb = pdf_to_rect(c, pdf_dict_get_inheritable(c, pg->obj, PDF_NAME(CropBox)));
            fz_rect kutu = fz_is_empty_rect(cb) ? mb : fz_intersect_rect(cb, mb);
            if (fz_is_empty_rect(kutu))
                kutu = mb;
            pdf_obj *res = pdf_dict_get_inheritable(c, pg->obj, PDF_NAME(Resources));
            pdf_obj *yeniRes = nullptr;
            if (!res)
                res = yeniRes = pdf_new_dict(c, out.pdf(), 1);
            fz_buffer *icerik = icerikBirlestir(c, pg->obj);
            fz_try(c) k.xobj = pdf_new_xobject(c, out.pdf(), kutu, m, res, icerik);
            fz_always(c)
            {
                fz_drop_buffer(c, icerik);
                pdf_drop_obj(c, yeniRes);
            }
            fz_catch(c) fz_rethrow(c);
            k.w = w;
            k.h = h;
        }
        fz_always(c) fz_drop_page(c, &pg->super);
        fz_catch(c) fz_rethrow(c);
    });
    return k;
}

struct Hucre { double x, y, w, h; };   // sol alt başlangıçlı

QByteArray f(double v) { return QByteArray::number(v, 'f', 4); }

// Sayfaları ızgaraya yerleştirip çıktı belgesini yazar
void yerlestir(const Document &src, const QList<int> &siralama, int cols, int rows, QSizeF sheet, double margin, double gap,
               bool border, bool byColumns, bool rtl, const QString &outPath, const Progress &prog)
{
    src.requirePdf();
    if (cols < 1 || rows < 1 || cols * rows > 64)
        throw MuError("Geçersiz yerleşim.");
    Document kopya;
    kopya.setJournalEnabled(false);
    kopya.openFromBuffer(src.toBytes(), QStringLiteral("kopya.pdf"));
    yorumlariIsle(kopya);

    Document out;
    out.setJournalEnabled(false);
    out.createNew(1, sheet);
    fz_context *c = out.context();

    // kullanılan benzersiz kaynak sayfalar
    QList<int> benzersiz;
    for (int n : siralama)
        if (n >= 0 && !benzersiz.contains(n))
            benzersiz.append(n);
    if (benzersiz.isEmpty())
        throw MuError("Yerleştirilecek sayfa yok.");
    pdf_graft_map *harita = nullptr;
    muCall(c, [&] {
        harita = pdf_new_graft_map(c, out.pdf());
        for (int n : benzersiz)
            pdf_graft_mapped_page(c, harita, -1, kopya.pdf(), n);
    });
    pdf_drop_graft_map(c, harita);
    QMap<int, Kaynak> kaynaklar;
    try {
        for (int i = 0; i < benzersiz.size(); ++i)
            kaynaklar.insert(benzersiz[i], xobjeUret(out, 1 + i));
        // aktarılan geçici sayfaları at (nesneler XObject'ler tarafından tutulur)
        muCall(c, [&] {
            for (int i = 0; i < benzersiz.size(); ++i)
                pdf_delete_page(c, out.pdf(), 1);
        });

        const int perSheet = cols * rows;
        const int sheets = (siralama.size() + perSheet - 1) / perSheet;
        const double cw = (sheet.width() - 2 * margin - (cols - 1) * gap) / cols;
        const double ch = (sheet.height() - 2 * margin - (rows - 1) * gap) / rows;
        if (cw < 10 || ch < 10)
            throw MuError("Kenar boşluğu ve aralık kâğıda sığmıyor.");
        for (int s = 0; s < sheets; ++s) {
            if (prog && !prog(s, sheets))
                throw MuError("İptal edildi.");
            QByteArray akis;
            QList<int> kullanilan;
            for (int i = 0; i < perSheet; ++i) {
                const int idx = s * perSheet + i;
                if (idx >= siralama.size() || siralama[idx] < 0)
                    continue;
                int r = byColumns ? i % rows : i / cols;
                int cI = byColumns ? i / rows : i % cols;
                if (rtl)
                    cI = cols - 1 - cI;
                const double x0 = margin + cI * (cw + gap);
                const double yUst = sheet.height() - margin - r * (ch + gap);
                const Kaynak &k = kaynaklar[siralama[idx]];
                const double sc = qMin(cw / k.w, ch / k.h);
                const double w = k.w * sc, h = k.h * sc;
                const double tx = x0 + (cw - w) / 2, ty = yUst - ch + (ch - h) / 2;
                akis += "q " + f(sc) + " 0 0 " + f(sc) + " " + f(tx) + " " + f(ty) + " cm /P" + QByteArray::number(siralama[idx]) + " Do Q\n";
                if (border)
                    akis += "q 0.5 w 0.5 G " + f(tx) + " " + f(ty) + " " + f(w) + " " + f(h) + " re S Q\n";
                if (!kullanilan.contains(siralama[idx]))
                    kullanilan.append(siralama[idx]);
            }
            std::vector<int> idler(kullanilan.begin(), kullanilan.end());
            std::vector<pdf_obj *> nesneler;
            for (int n : kullanilan)
                nesneler.push_back(kaynaklar[n].xobj);
            muCall(c, [&] {
                fz_buffer *icerik = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(akis.constData()), size_t(akis.size()));
                pdf_obj *res = nullptr, *xd = nullptr, *sayfa = nullptr;
                fz_try(c)
                {
                    res = pdf_new_dict(c, out.pdf(), 1);
                    xd = pdf_new_dict(c, out.pdf(), int(idler.size()));
                    char ad[24];
                    for (size_t i = 0; i < idler.size(); ++i) {
                        fz_snprintf(ad, sizeof ad, "P%d", idler[i]);
                        pdf_dict_puts(c, xd, ad, nesneler[i]);
                    }
                    pdf_dict_put(c, res, PDF_NAME(XObject), xd);
                    sayfa = pdf_add_page(c, out.pdf(), fz_make_rect(0, 0, float(sheet.width()), float(sheet.height())), 0, res, icerik);
                    pdf_insert_page(c, out.pdf(), -1, sayfa);
                }
                fz_always(c)
                {
                    pdf_drop_obj(c, sayfa);
                    pdf_drop_obj(c, xd);
                    pdf_drop_obj(c, res);
                    fz_drop_buffer(c, icerik);
                }
                fz_catch(c) fz_rethrow(c);
            });
        }
        muCall(c, [&] { pdf_delete_page(c, out.pdf(), 0); });
    } catch (...) {
        for (const Kaynak &k : std::as_const(kaynaklar))
            pdf_drop_obj(c, k.xobj);
        throw;
    }
    for (const Kaynak &k : std::as_const(kaynaklar))
        pdf_drop_obj(c, k.xobj);
    out.save(outPath);
    if (prog)
        prog(1, 1);
}

QList<int> tumSayfalar(const Document &d)
{
    QList<int> l;
    for (int i = 0; i < d.pageCount(); ++i)
        l.append(i);
    return l;
}

} // namespace

void nup(const Document &src, const QList<int> &order, const NUpOptions &o, const QString &outPath, const Progress &p)
{
    yerlestir(src, order.isEmpty() ? tumSayfalar(src) : order, o.cols, o.rows, o.sheet, o.margin, o.gap, o.border, o.byColumns,
              o.rightToLeft, outPath, p);
}

QList<int> bookletOrder(int pageCount, bool rtl)
{
    int n = (pageCount + 3) / 4 * 4;
    QList<int> sonuc;
    auto sayfa = [&](int i) { return i < pageCount ? i : -1; };
    for (int s = 0; s < n / 4; ++s) {
        // ön yüz: solda son-2s, sağda 2s; arka yüz: solda 2s+1, sağda son-2s-1
        int a = sayfa(n - 1 - 2 * s), b = sayfa(2 * s), c = sayfa(2 * s + 1), d = sayfa(n - 2 - 2 * s);
        if (rtl) {
            sonuc << b << a << d << c;
        } else {
            sonuc << a << b << c << d;
        }
    }
    return sonuc;
}

void booklet(const Document &src, const QList<int> &pages, const BookletOptions &o, const QString &outPath, const Progress &p)
{
    QList<int> kaynak = pages.isEmpty() ? tumSayfalar(src) : pages;
    // seçili sayfaları 0..n-1'e eşle
    const QList<int> sira = bookletOrder(kaynak.size(), false);
    QList<int> gercek;
    for (int i : sira)
        gercek.append(i < 0 ? -1 : kaynak[i]);
    if (o.rightToLeft) {
        // her yüzde sol-sağ yer değiştirir
        for (int i = 0; i + 1 < gercek.size(); i += 2)
            std::swap(gercek[i], gercek[i + 1]);
    }
    yerlestir(src, gercek, 2, 1, o.sheet, o.margin, o.gap, o.border, false, false, outPath, p);
}

void poster(const Document &src, int page, const PosterOptions &o, const QString &outPath)
{
    src.requirePdf();
    if (page < 0 || page >= src.pageCount())
        throw MuError("Geçersiz sayfa.");
    Document kopya;
    kopya.setJournalEnabled(false);
    kopya.openFromBuffer(src.toBytes(), QStringLiteral("kopya.pdf"));
    yorumlariIsle(kopya);
    Document out;
    out.setJournalEnabled(false);
    out.createNew(1, o.sheet);
    fz_context *c = out.context();
    pdf_graft_map *harita = nullptr;
    muCall(c, [&] {
        harita = pdf_new_graft_map(c, out.pdf());
        pdf_graft_mapped_page(c, harita, -1, kopya.pdf(), page);
    });
    pdf_drop_graft_map(c, harita);
    Kaynak k = xobjeUret(out, 1);
    try {
        muCall(c, [&] { pdf_delete_page(c, out.pdf(), 1); });
        // büyütülmüş sayfa: cols x rows kâğıdın birleşik alanına sığar
        const double alanW = o.cols * o.sheet.width() - (o.cols - 1) * o.overlap;
        const double alanH = o.rows * o.sheet.height() - (o.rows - 1) * o.overlap;
        const double sc = qMin(alanW / k.w, alanH / k.h);
        const double bw = k.w * sc, bh = k.h * sc;
        const double ox = (alanW - bw) / 2, oy = (alanH - bh) / 2;
        for (int r = 0; r < o.rows; ++r)
            for (int cI = 0; cI < o.cols; ++cI) {
                // bu kâğıdın birleşik alandaki sol-alt köşesi
                const double px = cI * (o.sheet.width() - o.overlap);
                const double py = (o.rows - 1 - r) * (o.sheet.height() - o.overlap);
                QByteArray akis = "q " + f(sc) + " 0 0 " + f(sc) + " " + f(ox - px) + " " + f(oy - py) + " cm /P Do Q\n";
                if (o.marks) {
                    const double L = 10;
                    akis += "q 0.4 w 0.3 G\n";
                    for (double x : {0.0, o.sheet.width()})
                        for (double y : {0.0, o.sheet.height()}) {
                            const double dx = x == 0 ? L : -L, dy = y == 0 ? L : -L;
                            akis += f(x) + " " + f(y + dy) + " m " + f(x) + " " + f(y) + " l " + f(x + dx) + " " + f(y) + " l S\n";
                        }
                    akis += "Q\n";
                }
                muCall(c, [&] {
                    fz_buffer *icerik = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(akis.constData()), size_t(akis.size()));
                    pdf_obj *res = nullptr, *xd = nullptr, *sayfa = nullptr;
                    fz_try(c)
                    {
                        res = pdf_new_dict(c, out.pdf(), 1);
                        xd = pdf_new_dict(c, out.pdf(), 1);
                        pdf_dict_puts(c, xd, "P", k.xobj);
                        pdf_dict_put(c, res, PDF_NAME(XObject), xd);
                        sayfa = pdf_add_page(c, out.pdf(), fz_make_rect(0, 0, float(o.sheet.width()), float(o.sheet.height())), 0, res, icerik);
                        pdf_insert_page(c, out.pdf(), -1, sayfa);
                    }
                    fz_always(c)
                    {
                        pdf_drop_obj(c, sayfa);
                        pdf_drop_obj(c, xd);
                        pdf_drop_obj(c, res);
                        fz_drop_buffer(c, icerik);
                    }
                    fz_catch(c) fz_rethrow(c);
                });
            }
        muCall(c, [&] { pdf_delete_page(c, out.pdf(), 0); });
    } catch (...) {
        pdf_drop_obj(c, k.xobj);
        throw;
    }
    pdf_drop_obj(c, k.xobj);
    out.save(outPath);
}

} // namespace pa::layout

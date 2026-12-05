#include "core/Tagging.h"

#include <QMap>
#include <QSet>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/Document.h"
#include "core/MuContext.h"
#include "core/PageObjects.h"
#include "core/Reflow.h"

namespace pa::tagging {

namespace {

inline fz_context *C() { return ctx(); }

struct SayfaTut {
    pdf_page *p = nullptr;
    SayfaTut(const Document &d, int n)
    {
        d.requirePdf();
        if (n < 0 || n >= d.pageCount())
            throw MuError("Geçersiz sayfa numarası.");
        muCall([&] { p = pdf_load_page(C(), d.pdf(), n); });
    }
    ~SayfaTut() { if (p) fz_drop_page(C(), &p->super); }
    SayfaTut(const SayfaTut &) = delete;
    SayfaTut &operator=(const SayfaTut &) = delete;
};

// ===================================================================== içerik belirteçleme

struct Seg {
    bool str = false;
    QByteArray s;
    double n = 0;
};

struct Op {
    QByteArray name;
    int start = 0, end = 0;
    QVector<double> nums;
    QByteArray nameArg;
    QVector<Seg> segs;
    bool hasMcid = false;
};

bool bosluk(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\0'; }

QVector<Op> belirtec(const QByteArray &veri)
{
    fz_context *c = C();
    QVector<Op> ops;
    fz_stream *st = nullptr;
    pdf_lexbuf lb;
    muCall([&] {
        st = fz_open_memory(c, reinterpret_cast<const unsigned char *>(veri.constData()), size_t(veri.size()));
        pdf_lexbuf_init(c, &lb, PDF_LEXBUF_SMALL);
    });
    Op cur;
    int dizi = 0, sozluk = 0;
    int basla = 0;
    try {
        for (;;) {
            pdf_token tok = PDF_TOK_EOF;
            muCall([&] { tok = pdf_lex(c, st, &lb); });
            if (tok == PDF_TOK_EOF || tok == PDF_TOK_ERROR)
                break;
            switch (tok) {
            case PDF_TOK_OPEN_ARRAY: ++dizi; break;
            case PDF_TOK_CLOSE_ARRAY: dizi = qMax(0, dizi - 1); break;
            case PDF_TOK_OPEN_DICT: ++sozluk; break;
            case PDF_TOK_CLOSE_DICT: sozluk = qMax(0, sozluk - 1); break;
            case PDF_TOK_INT:
            case PDF_TOK_REAL: {
                const double v = tok == PDF_TOK_INT ? double(lb.i) : double(lb.f);
                if (sozluk == 0) {
                    if (dizi == 0) {
                        cur.nums.append(v);
                    } else {
                        Seg s;
                        s.n = v;
                        cur.segs.append(s);
                    }
                }
                break;
            }
            case PDF_TOK_STRING:
                if (sozluk == 0) {
                    Seg s;
                    s.str = true;
                    s.s = QByteArray(lb.scratch, int(lb.len));
                    cur.segs.append(s);
                }
                break;
            case PDF_TOK_NAME:
                if (sozluk == 0 && dizi == 0 && cur.nameArg.isEmpty())
                    cur.nameArg = QByteArray(lb.scratch);
                else if (sozluk > 0 && std::strcmp(lb.scratch, "MCID") == 0)
                    cur.hasMcid = true;
                break;
            case PDF_TOK_KEYWORD: {
                cur.name = QByteArray(lb.scratch);
                int son = 0;
                muCall([&] { son = int(fz_tell(c, st)); });
                if (cur.name == "BI") {
                    for (;;) {
                        pdf_token t2 = PDF_TOK_EOF;
                        muCall([&] { t2 = pdf_lex(c, st, &lb); });
                        if (t2 == PDF_TOK_EOF || t2 == PDF_TOK_ERROR || (t2 == PDF_TOK_KEYWORD && std::strcmp(lb.scratch, "ID") == 0))
                            break;
                    }
                    int veriBas = 0;
                    muCall([&] { veriBas = int(fz_tell(c, st)); });
                    int ei = -1;
                    for (int j = veriBas; j + 1 < veri.size(); ++j)
                        if (veri[j] == 'E' && veri[j + 1] == 'I' && (j == 0 || bosluk(veri[j - 1])) &&
                            (j + 2 >= veri.size() || bosluk(veri[j + 2]))) {
                            ei = j + 2;
                            break;
                        }
                    son = ei < 0 ? int(veri.size()) : ei;
                    muCall([&] { fz_seek(c, st, son, SEEK_SET); });
                }
                cur.start = basla;
                cur.end = son;
                ops.append(cur);
                basla = son;
                cur = Op();
                dizi = sozluk = 0;
                break;
            }
            default: break;
            }
        }
    } catch (...) {
        fz_drop_stream(c, st);
        throw;
    }
    fz_drop_stream(c, st);
    return ops;
}

// ===================================================================== yazı tipi ve metin ölçüleri

struct Yazilar {
    pdf_page *p = nullptr;
    pdf_document *pdf = nullptr;
    pdf_obj *res = nullptr;
    QMap<QByteArray, pdf_font_desc *> onbellek;
    QMap<QByteArray, int> xnesne;     // 0 bilinmiyor, 1 resim, 2 form

    Yazilar(pdf_page *sayfa, pdf_document *d) : p(sayfa), pdf(d)
    {
        muCall([&] { res = pdf_page_resources(C(), p); });
    }
    ~Yazilar()
    {
        for (pdf_font_desc *f : std::as_const(onbellek))
            if (f)
                pdf_drop_font(C(), f);
    }
    Yazilar(const Yazilar &) = delete;
    Yazilar &operator=(const Yazilar &) = delete;

    pdf_font_desc *yazi(const QByteArray &ad)
    {
        auto it = onbellek.constFind(ad);
        if (it != onbellek.constEnd())
            return *it;
        pdf_font_desc *fd = nullptr;
        fz_context *c = C();
        fz_var(fd);
        muCall([&] {
            fz_try(c) {
                pdf_obj *f = pdf_dict_gets(c, pdf_dict_get(c, res, PDF_NAME(Font)), ad.constData());
                if (f)
                    fd = pdf_load_font(c, pdf, res, f);
            }
            fz_catch(c) {
                fd = nullptr;
            }
        });
        onbellek.insert(ad, fd);
        return fd;
    }

    int xnesneTuru(const QByteArray &ad)
    {
        auto it = xnesne.constFind(ad);
        if (it != xnesne.constEnd())
            return *it;
        int t = 0;
        fz_context *c = C();
        muCall([&] {
            pdf_obj *x = pdf_dict_gets(c, pdf_dict_get(c, res, PDF_NAME(XObject)), ad.constData());
            pdf_obj *s = pdf_dict_get(c, x, PDF_NAME(Subtype));
            t = pdf_name_eq(c, s, PDF_NAME(Image)) ? 1 : (pdf_name_eq(c, s, PDF_NAME(Form)) ? 2 : 0);
        });
        xnesne.insert(ad, t);
        return t;
    }
};

// Dizgenin toplam genişliği (1/1000 em) ve sözcük boşluğu sayısı
double dizgeGenisligi(pdf_font_desc *fd, const QByteArray &s, int *bosluklar)
{
    int sp = 0;
    double toplam = 0;
    if (!fd) {
        for (char ch : s)
            if (ch == ' ')
                ++sp;
        *bosluklar = sp;
        return 500.0 * s.size();
    }
    fz_context *c = C();
    const unsigned char *basla = reinterpret_cast<const unsigned char *>(s.constData());
    const int n = int(s.size());
    muCall([&] {
        unsigned char *q = const_cast<unsigned char *>(basla), *e = q + n;
        while (q < e) {
            unsigned int cpt = 0;
            int w = pdf_decode_cmap(fd->encoding, q, e, &cpt);
            if (w <= 0)
                w = 1;
            q += w;
            const int cid = pdf_lookup_cmap(fd->encoding, cpt);
            if (cid < 0)
                continue;
            toplam += pdf_lookup_hmtx(c, fd, cid).w;
            if (cpt == 32 && w == 1)
                ++sp;
        }
    });
    *bosluklar = sp;
    return toplam;
}

// ===================================================================== birimler (içerik akışındaki işaretlenecek parçalar)

struct Birim {
    enum Tur { Metin, Resim, Form, SatirResim, Yol, Golge } tur = Metin;
    int s = 0, e = 0;                 // bayt aralığı
    QPointF nokta;                    // metin başlangıcı (taban çizgisi), sayfa uzayı
    double boyut = 0;                 // sayfa uzayında yazı boyutu
    QRectF kutu;
    int epok = 0;                     // q/Q/BT/ET sayacı: aynı değerdeki bitişik birimler birleştirilebilir
    bool gorunmez = false;
    int dugum = -1;                   // yapı düğümü (-1 = eşleşmedi)
    bool sus = false;                 // süs içerik (Artifact)
    QByteArray susAlt;                // "Header" / "Footer" / boş
};

struct DurumM {
    fz_matrix ctm = fz_identity;
    double fs = 0, tc = 0, tw = 0, th = 1, tl = 0, rise = 0;
    int tr = 0;
    QByteArray yazi;
};

fz_matrix matrisNums(const QVector<double> &n)
{
    fz_matrix m = fz_identity;
    if (n.size() >= 6) {
        m.a = float(n[0]); m.b = float(n[1]); m.c = float(n[2]); m.d = float(n[3]); m.e = float(n[4]); m.f = float(n[5]);
    }
    return m;
}

QRectF birimKare(const fz_matrix &m)
{
    const fz_rect r = fz_transform_rect(fz_unit_rect, m);
    return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1));
}

QVector<Birim> birimlerCikar(const QVector<Op> &ops, Yazilar &yz, const fz_matrix &U)
{
    QVector<Birim> sonuc;
    DurumM g;
    QVector<DurumM> yigin;
    fz_matrix tm = fz_identity, tlm = fz_identity;
    bool metinde = false;
    int epok = 0;
    int yolBas = -1;

    auto goster = [&](const Op &op, bool satirBasi) {
        if (!metinde)
            return;
        if (satirBasi) {
            tlm = fz_concat(fz_translate(0, float(-g.tl)), tlm);
            tm = tlm;
        }
        pdf_font_desc *fd = g.yazi.isEmpty() ? nullptr : yz.yazi(g.yazi);
        const fz_matrix tamSon = fz_concat(fz_concat(tm, g.ctm), U);
        Birim b;
        b.tur = Birim::Metin;
        b.s = op.start;
        b.e = op.end;
        b.epok = epok;
        b.gorunmez = g.tr == 3;
        const fz_point p0 = fz_transform_point(fz_make_point(0, float(g.rise)), tamSon);
        b.nokta = QPointF(p0.x, p0.y);
        b.boyut = qMax(1.0, g.fs * std::hypot(double(tamSon.c), double(tamSon.d)));
        for (const Seg &sg : op.segs) {
            if (sg.str) {
                int sp = 0;
                const double w = dizgeGenisligi(fd, sg.s, &sp);
                const double adet = fd ? 0 : 0;
                Q_UNUSED(adet);
                const double tx = ((w / 1000.0) * g.fs + g.tc * double(sg.s.size() > 0 ? 1 : 0) + g.tw * sp) * g.th;
                // karakter aralığı her glif için uygulanır; glif sayısı yaklaşık bayt sayısıdır
                const double glif = fd && fd->encoding ? qMax(1.0, double(sg.s.size()) / (fd->size > 0 ? 1.0 : 1.0)) : double(sg.s.size());
                const double duzeltme = (glif - 1.0) * g.tc * g.th;
                tm = fz_concat(fz_translate(float(tx + duzeltme), 0), tm);
            } else {
                tm = fz_concat(fz_translate(float(-sg.n / 1000.0 * g.fs * g.th), 0), tm);
            }
        }
        const fz_matrix sonM = fz_concat(fz_concat(tm, g.ctm), U);
        const fz_point p1 = fz_transform_point(fz_make_point(0, float(g.rise)), sonM);
        b.kutu = QRectF(QPointF(qMin(p0.x, p1.x), p0.y - b.boyut * 0.8), QPointF(qMax(p0.x, p1.x), p0.y + b.boyut * 0.25));
        sonuc.append(b);
    };

    for (int i = 0; i < ops.size(); ++i) {
        const Op &op = ops[i];
        const QByteArray &n = op.name;
        const QVector<double> &v = op.nums;
        if (n == "q") {
            yigin.append(g);
            ++epok;
        } else if (n == "Q") {
            if (!yigin.isEmpty()) {
                g = yigin.takeLast();
            }
            ++epok;
        } else if (n == "cm" && v.size() >= 6) {
            g.ctm = fz_concat(matrisNums(v), g.ctm);
        } else if (n == "BT") {
            metinde = true;
            tm = tlm = fz_identity;
            ++epok;
        } else if (n == "ET") {
            metinde = false;
            ++epok;
        } else if (n == "Tc" && !v.isEmpty()) {
            g.tc = v[0];
        } else if (n == "Tw" && !v.isEmpty()) {
            g.tw = v[0];
        } else if (n == "Tz" && !v.isEmpty()) {
            g.th = v[0] / 100.0;
        } else if (n == "TL" && !v.isEmpty()) {
            g.tl = v[0];
        } else if (n == "Ts" && !v.isEmpty()) {
            g.rise = v[0];
        } else if (n == "Tr" && !v.isEmpty()) {
            g.tr = int(v[0]);
        } else if (n == "Tf") {
            g.yazi = op.nameArg;
            if (!v.isEmpty())
                g.fs = v.last();
        } else if ((n == "Td" || n == "TD") && v.size() >= 2) {
            if (n == "TD")
                g.tl = -v[1];
            tlm = fz_concat(fz_translate(float(v[0]), float(v[1])), tlm);
            tm = tlm;
        } else if (n == "Tm" && v.size() >= 6) {
            tm = tlm = matrisNums(v);
        } else if (n == "T*") {
            tlm = fz_concat(fz_translate(0, float(-g.tl)), tlm);
            tm = tlm;
        } else if (n == "Tj" || n == "TJ") {
            goster(op, false);
        } else if (n == "'") {
            goster(op, true);
        } else if (n == "\"") {
            if (v.size() >= 2) {
                g.tw = v[0];
                g.tc = v[1];
            }
            goster(op, true);
        } else if (n == "Do") {
            const int t = yz.xnesneTuru(op.nameArg);
            if (t == 1 || t == 2) {
                Birim b;
                b.tur = t == 1 ? Birim::Resim : Birim::Form;
                b.s = op.start;
                b.e = op.end;
                b.epok = epok;
                b.kutu = birimKare(fz_concat(g.ctm, U));
                sonuc.append(b);
            }
        } else if (n == "BI") {
            Birim b;
            b.tur = Birim::SatirResim;
            b.s = op.start;
            b.e = op.end;
            b.epok = epok;
            b.kutu = birimKare(fz_concat(g.ctm, U));
            sonuc.append(b);
        } else if (n == "sh") {
            Birim b;
            b.tur = Birim::Golge;
            b.s = op.start;
            b.e = op.end;
            b.epok = epok;
            sonuc.append(b);
        } else if (n == "m" || n == "l" || n == "c" || n == "v" || n == "y" || n == "re" || n == "h") {
            if (yolBas < 0)
                yolBas = op.start;
        } else if (n == "S" || n == "s" || n == "f" || n == "F" || n == "f*" || n == "B" || n == "B*" || n == "b" || n == "b*" || n == "n") {
            if (yolBas >= 0) {
                Birim b;
                b.tur = Birim::Yol;
                b.s = yolBas;
                b.e = op.end;
                b.epok = epok;
                sonuc.append(b);
                yolBas = -1;
            }
        }
    }
    return sonuc;
}

// ===================================================================== yapı düğümleri

struct Dugum {
    QByteArray tag;
    int sayfa = -1;
    int ebeveyn = -1;
    QVector<int> mcid;
    QVector<int> cocuk;
    QString alt;
    QRectF kutu;                      // sayfa uzayı (Figure)
    bool kutuVar = false;
    int satirAraligi = 1, sutunAraligi = 1;
    QByteArray kapsam;                // TH: "Column"
    int annotNum = -1;                // OBJR için ek açıklama nesne numarası
    int tabloKodu = 0;
};

struct Bolge {
    QRectF r;
    int dugum = -1;
    double alan = 0;
};

struct Dizi {
    int s = 0, e = 0;
    QByteArray tag;
    int mcid = -1;                    // -1: süs
    QByteArray susAlt;
    int dugum = -1;
};

double kesisim(const QRectF &a, const QRectF &b)
{
    const QRectF k = a.intersected(b);
    return k.isValid() ? k.width() * k.height() : 0;
}

// ===================================================================== yazıcı (MuPDF nesneleri)

struct Yazici {
    pdf_document *pdf = nullptr;
    fz_context *c = nullptr;
    explicit Yazici(pdf_document *d) : pdf(d), c(C()) {}

    pdf_obj *yeniSozluk(int n = 4)
    {
        pdf_obj *d = nullptr;
        muCall([&] { d = pdf_add_new_dict(c, pdf, n); });
        return d;
    }
    void put(pdf_obj *d, const char *k, pdf_obj *v) { muCall([&] { pdf_dict_puts(c, d, k, v); }); }
    void putInt(pdf_obj *d, const char *k, int v) { muCall([&] { pdf_dict_puts_drop(c, d, k, pdf_new_int(c, v)); }); }
    void putAd(pdf_obj *d, const char *k, const char *ad) { muCall([&] { pdf_dict_puts_drop(c, d, k, pdf_new_name(c, ad)); }); }
    void putMetin(pdf_obj *d, const char *k, const QString &s)
    {
        const QByteArray u = s.toUtf8();
        muCall([&] { pdf_dict_puts_drop(c, d, k, pdf_new_text_string(c, u.constData())); });
    }
    pdf_obj *dizi(pdf_obj *d, const char *k, int n = 4)
    {
        pdf_obj *a = nullptr;
        muCall([&] {
            pdf_dict_puts_drop(c, d, k, pdf_new_array(c, pdf, n));
            a = pdf_dict_gets(c, d, k);
        });
        return a;
    }
    void pushInt(pdf_obj *a, int v) { muCall([&] { pdf_array_push_int(c, a, v); }); }
    void push(pdf_obj *a, pdf_obj *v) { muCall([&] { pdf_array_push(c, a, v); }); }
    void birak(pdf_obj *o) { pdf_drop_obj(c, o); }
};

struct SayfaMcid {
    QVector<int> dugum;               // MCID -> düğüm
};

} // namespace

// ===================================================================== kamu: yardımcılar

bool isTagged(const Document &doc)
{
    if (!doc.isPdf())
        return false;
    fz_context *c = C();
    bool var = false;
    muCall([&] {
        pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
        var = pdf_dict_get(c, kok, PDF_NAME(StructTreeRoot)) != nullptr;
    });
    return var;
}

namespace {

const QSet<QByteArray> &standartEtiketler()
{
    static const QSet<QByteArray> s = {"P", "H", "H1", "H2", "H3", "H4", "H5", "H6", "Span", "Figure", "Artifact", "Table", "TR", "TH", "TD",
                                       "L", "LI", "LBody", "Lbl", "Link", "Sect", "Div", "Art", "Part", "Document", "Form", "Caption",
                                       "Note", "Quote", "Code", "Formula", "Reference", "BibEntry", "TOC", "TOCI", "Annot", "NonStruct",
                                       "Private", "THead", "TBody", "TFoot", "Index", "BlockQuote", "Title"};
    return s;
}

// İşaretli içerik sarmalayıcılarını (BMC/BDC..EMC) kaldırılmış hâlde döndürür
QByteArray sarmalayicilariKaldir(const QByteArray &akis, int *kaldirilan)
{
    const QVector<Op> ops = belirtec(akis);
    QVector<QPair<int, int>> sil;
    QVector<bool> yigin;
    QVector<int> eslesen; // yığındaki BDC için silinen aralığın dizini
    for (const Op &op : ops) {
        if (op.name == "BMC" || op.name == "BDC") {
            const bool kaldir = op.hasMcid || standartEtiketler().contains(op.nameArg);
            yigin.append(kaldir);
            if (kaldir)
                sil.append({op.start, op.end});
        } else if (op.name == "EMC") {
            if (!yigin.isEmpty() && yigin.takeLast())
                sil.append({op.start, op.end});
        }
    }
    if (kaldirilan)
        *kaldirilan = int(sil.size());
    if (sil.isEmpty())
        return akis;
    std::sort(sil.begin(), sil.end());
    QByteArray r;
    int konum = 0;
    for (const auto &a : std::as_const(sil)) {
        if (a.first < konum)
            continue;
        r.append(akis.mid(konum, a.first - konum));
        r.append('\n');
        konum = a.second;
    }
    r.append(akis.mid(konum));
    return r;
}

} // namespace

void removeTags(Document &doc)
{
    doc.requirePdf();
    const int n = doc.pageCount();
    QVector<QByteArray> yeni(n);
    QVector<bool> degisti(n, false);
    for (int i = 0; i < n; ++i) {
        const QByteArray eski = objects::pageContent(doc, i);
        int adet = 0;
        yeni[i] = sarmalayicilariKaldir(eski, &adet);
        degisti[i] = adet > 0;
    }
    doc.edit("Etiketleri kaldır", [&] {
        for (int i = 0; i < n; ++i)
            if (degisti[i])
                objects::setPageContent(doc, i, yeni[i]);
        fz_context *c = C();
        for (int i = 0; i < n; ++i) {
            SayfaTut s(doc, i);
            muCall([&] {
                pdf_dict_dels(c, s.p->obj, "StructParents");
                pdf_obj *liste = pdf_dict_get(c, s.p->obj, PDF_NAME(Annots));
                const int k = pdf_array_len(c, liste);
                for (int j = 0; j < k; ++j)
                    pdf_dict_dels(c, pdf_array_get(c, liste, j), "StructParent");
            });
        }
        muCall([&] {
            pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
            pdf_dict_dels(c, kok, "StructTreeRoot");
            pdf_dict_dels(c, kok, "MarkInfo");
        });
    });
}

// ===================================================================== otomatik etiketleme

Report autoTag(Document &doc, const Options &opt, const std::function<bool(int, int)> &progress)
{
    doc.requirePdf();
    Report rap;
    if (isTagged(doc)) {
        if (!opt.replace)
            throw MuError("Belge zaten etiketli. Önce etiketleri kaldırın ya da yeniden etiketlemeyi seçin.");
    }
    const int sayfaSayisi = doc.pageCount();
    rap.pages = sayfaSayisi;

    // 1) mizanpaj çözümlemesi (çalışma belgesi etiketliyse önce temiz içerikle analiz edilir; içerik zaten
    //    işaretli içerik sarmalayıcıları dışında aynıdır, bu yüzden doğrudan kullanılabilir)
    QList<int> tum;
    for (int i = 0; i < sayfaSayisi; ++i)
        tum.append(i);
    reflow::Options ro;
    ro.headersFooters = true;
    const reflow::Result sonuc = reflow::analyze(doc, tum, ro, [&](int d, int t) { return !progress || progress(d, t * 2); });
    if (progress && !progress(sayfaSayisi, sayfaSayisi * 2))
        throw MuError("İşlem iptal edildi.");

    QVector<Dugum> dugumler;
    {
        Dugum kok;
        kok.tag = "Document";
        dugumler.append(kok);
    }
    auto yeniDugum = [&](const QByteArray &tag, int ebeveyn, int sayfa) {
        Dugum d;
        d.tag = tag;
        d.ebeveyn = ebeveyn;
        d.sayfa = sayfa;
        dugumler.append(d);
        const int id = int(dugumler.size()) - 1;
        dugumler[ebeveyn].cocuk.append(id);
        return id;
    };

    struct SayfaPlani {
        QByteArray icerik;
        bool degisti = false;
        SayfaMcid mcid;
    };
    QVector<SayfaPlani> planlar(sayfaSayisi);

    int tabloSayac = 0;
    int mevcutListe = -1, mevcutListeGrup = -1, mevcutListeSayfa = -1;

    for (int pi = 0; pi < sayfaSayisi; ++pi) {
        if (progress && !progress(sayfaSayisi + pi, sayfaSayisi * 2))
            throw MuError("İşlem iptal edildi.");
        const reflow::Page &rp = sonuc.pages.value(pi);
        const QByteArray akis = objects::pageContent(doc, pi);
        const QVector<Op> ops = belirtec(akis);

        SayfaTut st(doc, pi);
        fz_context *c = C();
        fz_matrix U = fz_identity;
        muCall([&] {
            fz_rect kutu;
            pdf_page_transform(c, st.p, &kutu, &U);
        });
        QVector<Birim> birimler;
        {
            Yazilar yz(st.p, doc.pdf());
            birimler = birimlerCikar(ops, yz, U);
        }
        int metinSayisi = 0;
        for (const Birim &b : std::as_const(birimler))
            metinSayisi += b.tur == Birim::Metin ? 1 : 0;

        // 2) bloklardan düğümler ve bölgeler
        QVector<Bolge> bolgeler;
        struct ResimKutu { QRectF r; int dugum; bool kullanildi = false; };
        QVector<ResimKutu> resimKutular;
        auto bolgeEkle = [&](const reflow::Para &p, int dugum) {
            if (p.lineBoxes.isEmpty()) {
                bolgeler.append({p.box, dugum, p.box.width() * p.box.height()});
            } else {
                for (const QRectF &r : p.lineBoxes)
                    bolgeler.append({r, dugum, r.width() * r.height()});
            }
        };
        for (const reflow::Block &bl : rp.blocks) {
            if (bl.type == reflow::Block::Paragraph) {
                const reflow::Para &p = bl.para;
                int icerik = -1;
                if (p.list != reflow::ListKind::None) {
                    if (mevcutListe < 0 || mevcutListeGrup != p.listGroup || mevcutListeSayfa != pi) {
                        mevcutListe = yeniDugum("L", 0, pi);
                        mevcutListeGrup = p.listGroup;
                        mevcutListeSayfa = pi;
                        ++rap.lists;
                    }
                    const int li = yeniDugum("LI", mevcutListe, pi);
                    const int govde = yeniDugum("LBody", li, pi);
                    icerik = yeniDugum("P", govde, pi);
                    ++rap.listItems;
                } else {
                    mevcutListe = -1;
                    if (p.headingLevel > 0) {
                        icerik = yeniDugum("H" + QByteArray::number(qMin(6, p.headingLevel)), 0, pi);
                        ++rap.headings;
                    } else {
                        icerik = yeniDugum("P", 0, pi);
                        ++rap.paragraphs;
                    }
                }
                bolgeEkle(p, icerik);
            } else if (bl.type == reflow::Block::TableBlock) {
                mevcutListe = -1;
                const reflow::Table &tb = bl.table;
                const int tablo = yeniDugum("Table", 0, pi);
                dugumler[tablo].tabloKodu = ++tabloSayac;
                ++rap.tables;
                const int satirlar = tb.rows();
                QVector<int> satirDugum(qMax(0, satirlar), -1);
                QList<const reflow::Cell *> hucreler;
                for (const reflow::Cell &h : tb.cells)
                    hucreler.append(&h);
                std::sort(hucreler.begin(), hucreler.end(), [](const reflow::Cell *a, const reflow::Cell *b) {
                    return a->row != b->row ? a->row < b->row : a->col < b->col;
                });
                for (const reflow::Cell *h : std::as_const(hucreler)) {
                    if (h->row < 0 || h->row >= satirlar)
                        continue;
                    if (satirDugum[h->row] < 0)
                        satirDugum[h->row] = yeniDugum("TR", tablo, pi);
                    const bool baslik = opt.firstRowHeader && satirlar > 1 && h->row == 0;
                    const int hd = yeniDugum(baslik ? "TH" : "TD", satirDugum[h->row], pi);
                    dugumler[hd].satirAraligi = h->rowSpan;
                    dugumler[hd].sutunAraligi = h->colSpan;
                    if (baslik)
                        dugumler[hd].kapsam = "Column";
                    const int p = yeniDugum("P", hd, pi);
                    ++rap.tableCells;
                    for (const reflow::Para &para : h->paras)
                        bolgeEkle(para, p);
                    if (h->paras.isEmpty() || true)
                        bolgeler.append({h->box, p, h->box.width() * h->box.height()});
                }
            } else {
                mevcutListe = -1;
                const int f = yeniDugum("Figure", 0, pi);
                resimKutular.append({bl.image.box.isEmpty() ? bl.box : bl.image.box, f, false});
            }
        }

        auto eslestir = [&](const Birim &b) -> int {
            const QPointF t(b.nokta.x() + 1.0, b.nokta.y() - 0.3 * b.boyut);
            int en = -1;
            double enAlan = 1e18;
            for (const Bolge &g : std::as_const(bolgeler))
                if (g.r.adjusted(-1.5, -1.5, 1.5, 1.5).contains(t) && g.alan < enAlan) {
                    en = g.dugum;
                    enAlan = g.alan;
                }
            if (en >= 0)
                return en;
            const double dy = 0.6 * b.boyut, dx = 0.5 * b.boyut;
            for (const Bolge &g : std::as_const(bolgeler))
                if (g.r.adjusted(-dx, -dy, dx, dy).contains(t) && g.alan < enAlan) {
                    en = g.dugum;
                    enAlan = g.alan;
                }
            return en;
        };

        const double sayfaY = rp.size.height() > 0 ? rp.size.height() : 842;
        const double sayfaAlan = qMax(1.0, rp.size.width() * rp.size.height());

        // 3) birimlere düğüm / süs ata
        int serbestP = -1;
        for (Birim &b : birimler) {
            if (b.tur == Birim::Metin) {
                b.dugum = eslestir(b);
                if (b.dugum < 0) {
                    const double y = b.nokta.y();
                    if (y < sayfaY * 0.07 || y > sayfaY * 0.93) {
                        b.sus = true;
                        b.susAlt = y < sayfaY * 0.5 ? "Header" : "Footer";
                    } else {
                        if (serbestP < 0)
                            serbestP = yeniDugum("P", 0, pi);
                        b.dugum = serbestP;
                    }
                }
            } else if (b.tur == Birim::Resim || b.tur == Birim::SatirResim || b.tur == Birim::Form) {
                int en = -1;
                double enIou = 0.3;
                for (int k = 0; k < resimKutular.size(); ++k) {
                    const double ks = kesisim(b.kutu, resimKutular[k].r);
                    const double bir = b.kutu.width() * b.kutu.height() + resimKutular[k].r.width() * resimKutular[k].r.height() - ks;
                    const double iou = bir > 0 ? ks / bir : 0;
                    if (iou > enIou) {
                        enIou = iou;
                        en = k;
                    }
                }
                const double oran = (b.kutu.width() * b.kutu.height()) / sayfaAlan;
                if (en >= 0) {
                    b.dugum = resimKutular[en].dugum;
                    resimKutular[en].kullanildi = true;
                } else if (oran > 0.8 && metinSayisi > 0) {
                    b.sus = true; // tam sayfa arka plan (ör. OCR'lı tarama)
                } else if (b.tur == Birim::Form && metinSayisi > 0 && eslestir(Birim{Birim::Metin, 0, 0, b.kutu.center(), 0, b.kutu, 0, false, -1, false, {}}) >= 0) {
                    b.dugum = eslestir(Birim{Birim::Metin, 0, 0, b.kutu.center(), 0, b.kutu, 0, false, -1, false, {}});
                } else {
                    b.dugum = yeniDugum("Figure", 0, pi);
                }
                if (b.dugum >= 0 && dugumler[b.dugum].tag == "Figure") {
                    dugumler[b.dugum].kutu = b.kutu;
                    dugumler[b.dugum].kutuVar = true;
                }
            } else {
                b.sus = true; // yol ve gölgelendirme: süs
            }
        }

        // 4) dizileri kur (bitişik aynı düğümlü/aynı epoklu birimler birleşir)
        QVector<Dizi> diziler;
        int mcidSayac = 0;
        auto etiketAdi = [&](const Birim &b) -> QByteArray {
            if (b.sus)
                return "Artifact";
            const QByteArray &t = dugumler[b.dugum].tag;
            if (t == "Figure")
                return QByteArray("Figure");
            if (t.startsWith('H') && t.size() == 2)
                return t;
            return QByteArray("P");
        };
        for (int i = 0; i < birimler.size(); ++i) {
            const Birim &b = birimler[i];
            if (b.tur == Birim::Metin && !b.sus && b.dugum >= 0 && dugumler[b.dugum].tag == "Figure")
                continue;
            const bool birlesebilir = b.tur == Birim::Metin || b.tur == Birim::Yol || b.tur == Birim::Golge;
            if (!diziler.isEmpty() && birlesebilir && i > 0) {
                const Birim &o = birimler[i - 1];
                Dizi &son = diziler.last();
                const bool ayniTur = (o.tur == Birim::Metin) == (b.tur == Birim::Metin);
                const bool ayni = ayniTur && o.epok == b.epok && o.sus == b.sus && o.dugum == b.dugum && o.susAlt == b.susAlt &&
                                  (o.tur == Birim::Metin || o.sus) && (b.tur == Birim::Metin || b.sus);
                if (ayni && son.e <= b.s) {
                    son.e = b.e;
                    continue;
                }
            }
            Dizi d;
            d.s = b.s;
            d.e = b.e;
            d.tag = etiketAdi(b);
            d.susAlt = b.susAlt;
            d.dugum = b.dugum;
            if (!b.sus) {
                d.mcid = mcidSayac++;
                planlar[pi].mcid.dugum.append(b.dugum);
                dugumler[b.dugum].mcid.append(d.mcid);
                dugumler[b.dugum].sayfa = pi;
            } else {
                ++rap.artifacts;
            }
            diziler.append(d);
        }
        rap.markedSequences += int(diziler.size());

        // 5) yeni içerik
        if (!diziler.isEmpty()) {
            QByteArray yeni;
            yeni.reserve(akis.size() + diziler.size() * 40);
            int konum = 0;
            for (const Dizi &d : std::as_const(diziler)) {
                if (d.s < konum)
                    continue;
                yeni.append(akis.mid(konum, d.s - konum));
                if (d.mcid >= 0) {
                    yeni.append("\n/" + d.tag + " <</MCID " + QByteArray::number(d.mcid) + ">> BDC");
                } else if (!d.susAlt.isEmpty()) {
                    yeni.append("\n/Artifact <</Type /Pagination /Subtype /" + d.susAlt + ">> BDC");
                } else {
                    yeni.append("\n/Artifact BMC");
                }
                yeni.append(akis.mid(d.s, d.e - d.s));
                yeni.append("\nEMC\n");
                konum = d.e;
            }
            yeni.append(akis.mid(konum));
            planlar[pi].icerik = yeni;
            planlar[pi].degisti = true;
        }
    }

    // 6) boş düğümleri buda (içeriği ve alt öğesi olmayan P/TD vb.), figürleri say
    {
        QVector<bool> tut(dugumler.size(), false);
        for (int i = int(dugumler.size()) - 1; i >= 1; --i) {
            bool icerik = !dugumler[i].mcid.isEmpty();
            for (int k : std::as_const(dugumler[i].cocuk))
                icerik = icerik || tut[k];
            const QByteArray &t = dugumler[i].tag;
            // tablo hücreleri boş olsa da kalır (ızgara bütünlüğü); satır/tablo çocuğa bağlı
            if (t == "TD" || t == "TH")
                icerik = true;
            tut[i] = icerik;
            if (t == "TR" || t == "Table") {
                bool cocukVar = false;
                for (int k : std::as_const(dugumler[i].cocuk))
                    cocukVar = cocukVar || tut[k];
                tut[i] = cocukVar;
            }
        }
        // boş P'leri olan hücreler: P budanır
        for (Dugum &d : dugumler) {
            QVector<int> yeniCocuk;
            for (int k : std::as_const(d.cocuk))
                if (tut[k])
                    yeniCocuk.append(k);
            d.cocuk = yeniCocuk;
        }
        for (int i = 1; i < dugumler.size(); ++i)
            if (!tut[i])
                dugumler[i].ebeveyn = -2; // silindi
    }
    for (const Dugum &d : std::as_const(dugumler))
        if (d.ebeveyn != -2 && d.tag == "Figure") {
            ++rap.figures;
        }

    // 7) yaz: içerik akışları, yapı ağacı
    doc.edit("Erişilebilirlik etiketleme", [&] {
        fz_context *c = C();
        pdf_document *pdf = doc.pdf();
        for (int i = 0; i < sayfaSayisi; ++i)
            if (planlar[i].degisti)
                objects::setPageContent(doc, i, planlar[i].icerik);
        if (opt.replace) {
            muCall([&] {
                pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Root));
                pdf_dict_dels(c, kok, "StructTreeRoot");
            });
        }

        Yazici y(pdf);
        QVector<pdf_obj *> nesne(dugumler.size(), nullptr);
        pdf_obj *koku = y.yeniSozluk(5);
        y.putAd(koku, "Type", "StructTreeRoot");
        QVector<pdf_obj *> sayfaRef(sayfaSayisi, nullptr);
        for (int i = 0; i < sayfaSayisi; ++i) {
            SayfaTut s(doc, i);
            muCall([&] { sayfaRef[i] = pdf_new_indirect(c, pdf, pdf_to_num(c, s.p->obj), 0); });
        }
        QVector<pdf_obj *> hepsi;
        hepsi << koku;

        for (int i = 0; i < dugumler.size(); ++i) {
            const Dugum &d = dugumler[i];
            if (d.ebeveyn == -2)
                continue;
            pdf_obj *o = y.yeniSozluk(8);
            nesne[i] = o;
            hepsi << o;
            y.putAd(o, "Type", "StructElem");
            y.putAd(o, "S", d.tag.constData());
            y.put(o, "P", i == 0 ? koku : nesne[d.ebeveyn]);
            if (d.sayfa >= 0 && i > 0)
                y.put(o, "Pg", sayfaRef[d.sayfa]);
            if (!d.alt.isEmpty())
                y.putMetin(o, "Alt", d.alt);
            if (d.tag == "TH" || d.tag == "TD") {
                pdf_obj *a = y.yeniSozluk(4);
                hepsi << a;
                y.putAd(a, "O", "Table");
                if (!d.kapsam.isEmpty())
                    y.putAd(a, "Scope", d.kapsam.constData());
                if (d.satirAraligi > 1)
                    y.putInt(a, "RowSpan", d.satirAraligi);
                if (d.sutunAraligi > 1)
                    y.putInt(a, "ColSpan", d.sutunAraligi);
                y.put(o, "A", a);
            }
        }
        // K dizileri
        for (int i = 0; i < dugumler.size(); ++i) {
            const Dugum &d = dugumler[i];
            if (d.ebeveyn == -2)
                continue;
            if (d.mcid.isEmpty() && d.cocuk.isEmpty())
                continue;
            pdf_obj *k = y.dizi(nesne[i], "K", int(d.mcid.size() + d.cocuk.size()));
            for (int m : d.mcid)
                y.pushInt(k, m);
            for (int ch : d.cocuk)
                if (nesne[ch])
                    y.push(k, nesne[ch]);
        }
        // kök K
        {
            pdf_obj *k = y.dizi(koku, "K", 1);
            y.push(k, nesne[0]);
        }

        // Şekil sınırları (BBox) ve yer tutucu alternatif metin
        int altEksik = 0;
        for (int i = 1; i < dugumler.size(); ++i) {
            const Dugum &d = dugumler[i];
            if (d.ebeveyn == -2 || d.tag != "Figure")
                continue;
            if (d.kutuVar) {
                // sayfa uzayından (sol üst) PDF kullanıcı uzayına
                SayfaTut s(doc, d.sayfa);
                fz_matrix U = fz_identity;
                muCall([&] {
                    fz_rect kutu;
                    pdf_page_transform(c, s.p, &kutu, &U);
                });
                const fz_matrix ters = fz_invert_matrix(U);
                const fz_rect r = fz_transform_rect(fz_make_rect(float(d.kutu.left()), float(d.kutu.top()), float(d.kutu.right()), float(d.kutu.bottom())), ters);
                pdf_obj *a = y.yeniSozluk(3);
                hepsi << a;
                y.putAd(a, "O", "Layout");
                pdf_obj *bb = y.dizi(a, "BBox", 4);
                muCall([&] {
                    pdf_array_push_real(c, bb, r.x0);
                    pdf_array_push_real(c, bb, r.y0);
                    pdf_array_push_real(c, bb, r.x1);
                    pdf_array_push_real(c, bb, r.y1);
                });
                y.put(nesne[i], "A", a);
            }
            if (!opt.placeholderAlt.isEmpty())
                y.putMetin(nesne[i], "Alt", opt.placeholderAlt);
            else
                ++altEksik;
        }
        if (altEksik)
            rap.warnings << QStringLiteral("%1 şekle alternatif metin girilmeli (Erişilebilirlik > Şekil Alternatif Metinleri).").arg(altEksik);

        // ParentTree: sayfa anahtarı = sayfa dizini; ek açıklamalar sonra
        pdf_obj *pt = y.yeniSozluk(2);
        hepsi << pt;
        pdf_obj *nums = y.dizi(pt, "Nums", sayfaSayisi * 2 + 8);
        int sonrakiAnahtar = sayfaSayisi;
        for (int i = 0; i < sayfaSayisi; ++i) {
            const SayfaMcid &sm = planlar[i].mcid;
            if (sm.dugum.isEmpty())
                continue;
            y.pushInt(nums, i);
            pdf_obj *a = nullptr;
            muCall([&] { a = pdf_array_push_array(c, nums, int(sm.dugum.size())); });
            for (int d : sm.dugum)
                y.push(a, nesne[d]);
            SayfaTut s(doc, i);
            muCall([&] {
                pdf_dict_puts_drop(c, s.p->obj, "StructParents", pdf_new_int(c, i));
                pdf_dict_puts_drop(c, s.p->obj, "Tabs", pdf_new_name(c, "S"));
            });
        }
        // bağlantı, form alanı ve diğer ek açıklamalar
        for (int i = 0; i < sayfaSayisi; ++i) {
            SayfaTut s(doc, i);
            pdf_obj *liste = nullptr;
            int adet = 0;
            muCall([&] {
                liste = pdf_dict_get(c, s.p->obj, PDF_NAME(Annots));
                adet = pdf_array_len(c, liste);
            });
            for (int j = 0; j < adet; ++j) {
                pdf_obj *a = nullptr;
                const char *tur = nullptr;
                bool dolayli = false;
                muCall([&] {
                    a = pdf_array_get(c, liste, j);
                    dolayli = pdf_is_indirect(c, a);
                    tur = pdf_to_name(c, pdf_dict_get(c, a, PDF_NAME(Subtype)));
                });
                if (!dolayli || !tur || std::strcmp(tur, "Popup") == 0)
                    continue;
                const bool baglanti = std::strcmp(tur, "Link") == 0, form = std::strcmp(tur, "Widget") == 0;
                const char *etiket = baglanti ? "Link" : (form ? "Form" : "Annot");
                if (baglanti)
                    ++rap.links;
                else if (form)
                    ++rap.forms;
                pdf_obj *e = y.yeniSozluk(7);
                hepsi << e;
                y.putAd(e, "Type", "StructElem");
                y.putAd(e, "S", etiket);
                y.put(e, "P", nesne[0]);
                y.put(e, "Pg", sayfaRef[i]);
                // alternatif açıklama: Link için /Contents, form alanı için /TU
                QString alt;
                muCall([&] {
                    if (baglanti && !pdf_dict_get(c, a, PDF_NAME(Contents))) {
                        pdf_obj *act = pdf_dict_get(c, a, PDF_NAME(A));
                        const char *uri = pdf_to_text_string(c, pdf_dict_get(c, act, PDF_NAME(URI)));
                        pdf_dict_put_text_string(c, a, PDF_NAME(Contents), uri && *uri ? uri : "Bağlantı");
                    }
                    if (form && !pdf_dict_get_inheritable(c, a, PDF_NAME(TU))) {
                        char *ad = pdf_load_field_name(c, a);
                        pdf_dict_put_text_string(c, a, PDF_NAME(TU), ad && *ad ? ad : "Form alanı");
                        fz_free(c, ad);
                    }
                });
                pdf_obj *k = y.dizi(e, "K", 1);
                pdf_obj *objr = nullptr;
                muCall([&] { objr = pdf_array_push_dict(c, k, 3); });
                y.putAd(objr, "Type", "OBJR");
                y.put(objr, "Obj", a);
                y.put(objr, "Pg", sayfaRef[i]);
                // Link/Alt: yapı öğesine Contents'ten
                muCall([&] {
                    const char *ct = pdf_to_text_string(c, pdf_dict_get(c, a, PDF_NAME(Contents)));
                    if (ct && *ct)
                        pdf_dict_put_text_string(c, e, PDF_NAME(Alt), ct);
                });
                const int anahtar = sonrakiAnahtar++;
                y.putInt(a, "StructParent", anahtar);
                y.pushInt(nums, anahtar);
                y.push(nums, e);
                // belge öğesinin altına ekle
                pdf_obj *kokK = nullptr;
                muCall([&] { kokK = pdf_dict_gets(c, nesne[0], "K"); });
                if (!kokK)
                    kokK = y.dizi(nesne[0], "K", 4);
                y.push(kokK, e);
            }
        }
        y.putInt(pt, "ParentTreeNextKeyDummy", 0);
        muCall([&] { pdf_dict_dels(c, pt, "ParentTreeNextKeyDummy"); });
        y.put(koku, "ParentTree", pt);
        y.putInt(koku, "ParentTreeNextKey", sonrakiAnahtar);

        // katalog
        muCall([&] {
            pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Root));
            pdf_dict_puts(c, kok, "StructTreeRoot", koku);
            pdf_obj *mi = pdf_new_dict(c, pdf, 2);
            pdf_dict_puts_drop(c, mi, "Marked", PDF_TRUE);
            pdf_dict_puts_drop(c, kok, "MarkInfo", mi);
            const QByteArray dil = opt.language.trimmed().toUtf8();
            if (!dil.isEmpty())
                pdf_dict_put_text_string(c, kok, PDF_NAME(Lang), dil.constData());
            pdf_obj *vp = pdf_dict_gets(c, kok, "ViewerPreferences");
            if (!vp) {
                vp = pdf_new_dict(c, pdf, 1);
                pdf_dict_puts_drop(c, kok, "ViewerPreferences", vp);
                vp = pdf_dict_gets(c, kok, "ViewerPreferences");
            }
            pdf_dict_puts_drop(c, vp, "DisplayDocTitle", PDF_TRUE);
            if (!opt.title.trimmed().isEmpty()) {
                const QByteArray t = opt.title.trimmed().toUtf8();
                pdf_obj *info = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Info));
                if (!info) {
                    info = pdf_add_new_dict(c, pdf, 3);
                    pdf_dict_put_drop(c, pdf_trailer(c, pdf), PDF_NAME(Info), info);
                    info = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Info));
                }
                pdf_dict_put_text_string(c, info, PDF_NAME(Title), t.constData());
            }
        });
        for (pdf_obj *o : std::as_const(hepsi))
            y.birak(o);
        for (pdf_obj *o : std::as_const(sayfaRef))
            y.birak(o);
    });
    if (rap.figures == 0 && rap.headings == 0 && rap.paragraphs == 0 && rap.tables == 0 && rap.lists == 0)
        rap.warnings << QStringLiteral("Etiketlenecek içerik bulunamadı (taranmış sayfa olabilir; önce OCR uygulayın).");
    if (rap.headings == 0)
        rap.warnings << QStringLiteral("Belgede başlık algılanmadı; ekran okuyucuyla gezinme için başlık stilleri önerilir.");
    return rap;
}

// ===================================================================== yapı gezintisi

namespace {

struct Gezgin {
    Summary ozet;
    QList<FigureInfo> sekiller;
    bool sekilIste = false;
    QSet<int> gorulen;
    int sinirsiz = 0;
};

void gez(fz_context *c, pdf_document *pdf, pdf_obj *o, Gezgin &g, bool *icindeBaslikVar, int sayfaBilgisi);

void gezDizi(fz_context *c, pdf_document *pdf, pdf_obj *k, Gezgin &g, bool *tabloBaslikVar)
{
    if (!k)
        return;
    if (pdf_is_array(c, k)) {
        const int n = pdf_array_len(c, k);
        for (int i = 0; i < n; ++i)
            gez(c, pdf, pdf_array_get(c, k, i), g, tabloBaslikVar, -1);
    } else {
        gez(c, pdf, k, g, tabloBaslikVar, -1);
    }
}

void gez(fz_context *c, pdf_document *pdf, pdf_obj *o, Gezgin &g, bool *tabloBaslikVar, int)
{
    if (++g.sinirsiz > 200000)
        return;
    if (pdf_is_int(c, o)) {
        ++g.ozet.mcids;
        return;
    }
    if (!pdf_is_dict(c, o))
        return;
    pdf_obj *tip = pdf_dict_get(c, o, PDF_NAME(Type));
    if (tip && std::strcmp(pdf_to_name(c, tip), "MCR") == 0) {
        ++g.ozet.mcids;
        return;
    }
    if (tip && std::strcmp(pdf_to_name(c, tip), "OBJR") == 0)
        return;
    const int num = pdf_to_num(c, o);
    if (num > 0) {
        if (g.gorulen.contains(num))
            return;
        g.gorulen.insert(num);
    }
    const char *s = pdf_to_name(c, pdf_dict_get(c, o, PDF_NAME(S)));
    const QByteArray ad = s ? QByteArray(s) : QByteArray();
    bool buTabloBaslik = false;
    if (ad.size() == 2 && ad[0] == 'H' && ad[1] >= '1' && ad[1] <= '6') {
        const int seviye = ad[1] - '0';
        if (g.ozet.headingLevels.isEmpty())
            g.ozet.firstHeadingLevel = seviye;
        else if (seviye > g.ozet.headingLevels.last() + 1)
            ++g.ozet.headingSkips;
        g.ozet.headingLevels.append(seviye);
        ++g.ozet.headings;
    } else if (ad == "P") {
        ++g.ozet.paragraphs;
    } else if (ad == "L") {
        ++g.ozet.lists;
    } else if (ad == "Table") {
        ++g.ozet.tables;
    } else if (ad == "TH") {
        if (tabloBaslikVar)
            *tabloBaslikVar = true;
    } else if (ad == "Link") {
        ++g.ozet.links;
    } else if (ad == "Form") {
        ++g.ozet.forms;
    } else if (ad == "Figure") {
        ++g.ozet.figures;
        pdf_obj *alt = pdf_dict_get(c, o, PDF_NAME(Alt));
        const char *at = alt ? pdf_to_text_string(c, alt) : nullptr;
        if (at && *at)
            ++g.ozet.figuresWithAlt;
        if (g.sekilIste) {
            FigureInfo f;
            f.objNum = num;
            f.alt = QString::fromUtf8(at ? at : "");
            pdf_obj *pg = pdf_dict_gets(c, o, "Pg");
            f.page = pg ? pdf_lookup_page_number(c, pdf, pg) : 0;
            pdf_obj *bb = pdf_dict_getl(c, o, PDF_NAME(A), PDF_NAME(BBox), NULL);
            if (bb && pdf_array_len(c, bb) == 4) {
                f.box = QRectF(QPointF(pdf_array_get_real(c, bb, 0), pdf_array_get_real(c, bb, 1)),
                               QPointF(pdf_array_get_real(c, bb, 2), pdf_array_get_real(c, bb, 3)));
            }
            g.sekiller.append(f);
        }
    }
    if (ad == "Table") {
        bool varMi = false;
        gezDizi(c, pdf, pdf_dict_get(c, o, PDF_NAME(K)), g, &varMi);
        if (varMi)
            ++g.ozet.tablesWithHeader;
        buTabloBaslik = varMi;
    } else {
        gezDizi(c, pdf, pdf_dict_get(c, o, PDF_NAME(K)), g, tabloBaslikVar);
    }
    Q_UNUSED(buTabloBaslik);
}

Gezgin yapiyiGez(const Document &doc, bool sekilListesi)
{
    Gezgin g;
    g.sekilIste = sekilListesi;
    if (!doc.isPdf())
        return g;
    fz_context *c = C();
    muCall([&] {
        pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
        pdf_obj *yapi = pdf_dict_get(c, kok, PDF_NAME(StructTreeRoot));
        if (yapi)
            gezDizi(c, doc.pdf(), pdf_dict_get(c, yapi, PDF_NAME(K)), g, nullptr);
    });
    return g;
}

} // namespace

Summary summary(const Document &doc) { return yapiyiGez(doc, false).ozet; }

QList<FigureInfo> figures(const Document &doc)
{
    Gezgin g = yapiyiGez(doc, true);
    QList<FigureInfo> l = g.sekiller;
    // BBox PDF kullanıcı uzayındadır; sayfa uzayına (sol üst) çevir
    for (FigureInfo &f : l) {
        if (f.box.isEmpty() && f.box.width() == 0 && f.box.height() == 0)
            continue;
        SayfaTut s(doc, f.page);
        fz_matrix U = fz_identity;
        fz_context *c = C();
        muCall([&] {
            fz_rect kutu;
            pdf_page_transform(c, s.p, &kutu, &U);
        });
        const fz_rect r = fz_transform_rect(fz_make_rect(float(f.box.left()), float(f.box.top()), float(f.box.right()), float(f.box.bottom())), U);
        f.box = QRectF(QPointF(qMin(r.x0, r.x1), qMin(r.y0, r.y1)), QPointF(qMax(r.x0, r.x1), qMax(r.y0, r.y1)));
    }
    return l;
}

void setFigureAlt(Document &doc, int objNum, const QString &alt)
{
    doc.requirePdf();
    const QByteArray u = alt.toUtf8();
    doc.edit("Şekil alternatif metni", [&] {
        fz_context *c = C();
        pdf_obj *o = nullptr;
        muCall([&] {
            o = pdf_load_object(c, doc.pdf(), objNum);
            if (!pdf_is_dict(c, o))
                fz_throw(c, FZ_ERROR_ARGUMENT, "Yapı öğesi bulunamadı.");
            if (u.isEmpty())
                pdf_dict_del(c, o, PDF_NAME(Alt));
            else
                pdf_dict_put_text_string(c, o, PDF_NAME(Alt), u.constData());
            pdf_drop_obj(c, o);
        });
    });
}

} // namespace pa::tagging

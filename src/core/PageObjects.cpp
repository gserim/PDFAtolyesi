#include "core/PageObjects.h"

#include <QBuffer>
#include <QHash>
#include <QMap>
#include <QVector>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

#include "core/Document.h"

namespace pa::objects {

QString kindName(Kind k)
{
    switch (k) {
    case Kind::Path: return QStringLiteral("Şekil / çizgi");
    case Kind::Text: return QStringLiteral("Metin");
    case Kind::Image: return QStringLiteral("Resim");
    case Kind::InlineImage: return QStringLiteral("Satır içi resim");
    case Kind::Form: return QStringLiteral("Grup (form)");
    case Kind::Shading: return QStringLiteral("Gölgelendirme");
    }
    return {};
}

namespace {

inline fz_context *C() { return ctx(); }

// ---------------------------------------------------------------- sayfa tutucu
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

// ---------------------------------------------------------------- içerik akışı
QByteArray icerikYukle(pdf_page *p)
{
    fz_context *c = C();
    QByteArray sonuc;
    pdf_obj *icerik = nullptr;
    int n = 0;
    muCall([&] {
        icerik = pdf_page_contents(c, p);
        n = icerik && pdf_is_array(c, icerik) ? pdf_array_len(c, icerik) : (icerik ? 1 : 0);
    });
    for (int i = 0; i < n; ++i) {
        fz_buffer *b = nullptr;
        const unsigned char *veri = nullptr;
        size_t len = 0;
        muCall([&] {
            pdf_obj *o = pdf_is_array(c, icerik) ? pdf_array_get(c, icerik, i) : icerik;
            if (pdf_is_stream(c, o)) {
                b = pdf_load_stream(c, o);
                len = fz_buffer_storage(c, b, const_cast<unsigned char **>(&veri));
            }
        });
        if (veri)
            sonuc.append(reinterpret_cast<const char *>(veri), qsizetype(len));
        sonuc.append('\n');
        fz_drop_buffer(c, b);
    }
    return sonuc;
}

// ---------------------------------------------------------------- belirteçleme
struct Op {
    QByteArray name;
    int start = 0, end = 0;
    QVector<double> nums;
    QByteArray nameArg;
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
    int derinlik = 0;
    int basla = 0;
    try {
        for (;;) {
            pdf_token tok = PDF_TOK_EOF;
            muCall([&] { tok = pdf_lex(c, st, &lb); });
            if (tok == PDF_TOK_EOF || tok == PDF_TOK_ERROR)
                break;
            switch (tok) {
            case PDF_TOK_OPEN_ARRAY: case PDF_TOK_OPEN_DICT: ++derinlik; break;
            case PDF_TOK_CLOSE_ARRAY: case PDF_TOK_CLOSE_DICT: derinlik = qMax(0, derinlik - 1); break;
            case PDF_TOK_INT: if (derinlik == 0) cur.nums.append(double(lb.i)); break;
            case PDF_TOK_REAL: if (derinlik == 0) cur.nums.append(double(lb.f)); break;
            case PDF_TOK_NAME: if (derinlik == 0 && cur.nameArg.isEmpty()) cur.nameArg = QByteArray(lb.scratch); break;
            case PDF_TOK_KEYWORD: {
                cur.name = QByteArray(lb.scratch);
                int son = 0;
                muCall([&] { son = int(fz_tell(c, st)); });
                if (cur.name == "BI") {
                    // satır içi resim: ID'ye kadar anahtar/değerler, sonra ham veri, EI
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
                derinlik = 0;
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

// ---------------------------------------------------------------- çözümleme
struct Bilgi {
    Kind kind = Kind::Path;
    int start = 0, end = 0;
    int topStart = 0, topEnd = 0;
    fz_matrix ctm = fz_identity;
    bool clipped = false, invisible = false;
    QByteArray res;
    QByteArray snapshot;
    bool hasFill = false, hasStroke = false;
    QColor fill, stroke;
    QRectF bbox;
};

struct Analiz {
    QByteArray akis;
    QList<Bilgi> nesneler;
    QVector<QPair<int, fz_matrix>> kokCtm;   // derinlik 0'da (konum, sonraki ctm)
    int ilkKokKirpma = INT_MAX;
    fz_matrix sayfaCtm = fz_identity;        // kullanıcı uzayı -> aygıt (sol üst, y aşağı)

    fz_matrix ctmAt(int pos) const
    {
        fz_matrix m = fz_identity;
        for (const auto &e : kokCtm)
            if (e.first <= pos)
                m = e.second;
            else
                break;
        return m;
    }
};

struct DurumGS {
    fz_matrix ctm = fz_identity;
    bool kirpma = false;
    QMap<QByteArray, QByteArray> st;
    QColor fill, stroke;
};

QColor renkOku(const QVector<double> &n, const QByteArray &op)
{
    auto k = [](double v) { return int(std::lround(qBound(0.0, v, 1.0) * 255)); };
    if (op == "g" && n.size() >= 1) return QColor(k(n[0]), k(n[0]), k(n[0]));
    if (op == "rg" && n.size() >= 3) return QColor(k(n[0]), k(n[1]), k(n[2]));
    if (op == "k" && n.size() >= 4) {
        const double c = n[0], m = n[1], y = n[2], kk = n[3];
        return QColor(k((1 - c) * (1 - kk)), k((1 - m) * (1 - kk)), k((1 - y) * (1 - kk)));
    }
    return QColor();
}

QByteArray dilim(const QByteArray &akis, const Op &o) { return akis.mid(o.start, o.end - o.start).trimmed(); }

// Nesne sınırı ölçümü: aygıt callback'leri
struct KutuAygit {
    fz_device super;
    fz_rect *kutular;
    int sayi;
    int cur;
};

bool isaret(fz_context *c, const fz_path *p, int *idx)
{
    const fz_rect r = fz_bound_path(c, p, nullptr, fz_identity);
    const float w = r.x1 - r.x0, h = r.y1 - r.y0;
    if (w >= 19999.5f && h > 0.9f && h < 1.1f) {
        *idx = int(w - 20000 + 0.5f);
        return true;
    }
    return false;
}

void ekle(KutuAygit *d, fz_rect r)
{
    if (d->cur < 0 || d->cur >= d->sayi || fz_is_empty_rect(r) || fz_is_infinite_rect(r))
        return;
    d->kutular[d->cur] = fz_is_empty_rect(d->kutular[d->cur]) ? r : fz_union_rect(d->kutular[d->cur], r);
}

void cbFillPath(fz_context *c, fz_device *dev, const fz_path *p, int, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    auto *d = reinterpret_cast<KutuAygit *>(dev);
    int idx;
    if (isaret(c, p, &idx)) {
        d->cur = idx;
        return;
    }
    ekle(d, fz_bound_path(c, p, nullptr, m));
}
void cbStrokePath(fz_context *c, fz_device *dev, const fz_path *p, const fz_stroke_state *s, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_bound_path(c, p, s, m));
}
void cbFillText(fz_context *c, fz_device *dev, const fz_text *t, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_bound_text(c, t, nullptr, m));
}
void cbStrokeText(fz_context *c, fz_device *dev, const fz_text *t, const fz_stroke_state *s, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_bound_text(c, t, s, m));
}
void cbIgnoreText(fz_context *c, fz_device *dev, const fz_text *t, fz_matrix m)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_bound_text(c, t, nullptr, m));
}
void cbFillShade(fz_context *c, fz_device *dev, fz_shade *s, fz_matrix m, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_bound_shade(c, s, m));
}
void cbFillImage(fz_context *, fz_device *dev, fz_image *, fz_matrix m, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_transform_rect(fz_unit_rect, m));
}
void cbFillImageMask(fz_context *, fz_device *dev, fz_image *, fz_matrix m, fz_colorspace *, const float *, float, fz_color_params)
{
    ekle(reinterpret_cast<KutuAygit *>(dev), fz_transform_rect(fz_unit_rect, m));
}

// Akışa her nesnenin başına işaret ekleyip yorumlayıcıdan geçirir; nesne sınırlarını döndürür
void sinirlariOlc(const Document &doc, pdf_page *p, Analiz &a)
{
    const int n = int(a.nesneler.size());
    if (n == 0)
        return;
    QByteArray enstr = a.akis;
    // sondan başa ekle ki konumlar bozulmasın
    QList<int> sira(n);
    for (int i = 0; i < n; ++i) sira[i] = i;
    std::sort(sira.begin(), sira.end(), [&](int x, int y) { return a.nesneler[x].start > a.nesneler[y].start; });
    for (int i : sira) {
        const QByteArray m = QByteArray("\n0 0 ") + QByteArray::number(20000 + i) + " 1 re f\n";
        enstr.insert(a.nesneler[i].start, m);
    }
    std::vector<fz_rect> kutular(size_t(n), fz_empty_rect);
    fz_context *c = C();
    fz_matrix ctm = fz_identity;
    pdf_obj *res = nullptr;
    muCall([&] {
        fz_rect kutu;
        pdf_page_transform(c, p, &kutu, &ctm);
        res = pdf_page_resources(c, p);
    });
    a.sayfaCtm = ctm;
    auto calistir = [&] {
        fz_buffer *b = nullptr;
        pdf_obj *akisObj = nullptr;
        fz_device *dev = nullptr;
        pdf_processor *proc = nullptr;
        fz_var(b);
        fz_var(akisObj);
        fz_var(dev);
        fz_var(proc);
        muCall([&] {
            fz_try(c) {
                b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(enstr.constData()), size_t(enstr.size()));
                akisObj = pdf_add_stream(c, doc.pdf(), b, nullptr, 0);
                KutuAygit *d = reinterpret_cast<KutuAygit *>(fz_new_device_of_size(c, sizeof(KutuAygit)));
                dev = &d->super;
                d->kutular = kutular.data();
                d->sayi = n;
                d->cur = -1;
                dev->fill_path = cbFillPath;
                dev->stroke_path = cbStrokePath;
                dev->fill_text = cbFillText;
                dev->stroke_text = cbStrokeText;
                dev->ignore_text = cbIgnoreText;
                dev->fill_shade = cbFillShade;
                dev->fill_image = cbFillImage;
                dev->fill_image_mask = cbFillImageMask;
                proc = pdf_new_run_processor(c, doc.pdf(), dev, ctm, -1, "View", nullptr, nullptr, nullptr, nullptr, nullptr);
                pdf_process_contents(c, proc, doc.pdf(), res, akisObj, nullptr, nullptr);
                pdf_close_processor(c, proc);
                fz_close_device(c, dev);
            }
            fz_always(c) {
                pdf_drop_processor(c, proc);
                fz_drop_device(c, dev);
                pdf_drop_obj(c, akisObj);
                fz_drop_buffer(c, b);
            }
            fz_catch(c) {
                fz_rethrow(c);
            }
        });
    };
    doc.scratch(calistir);
    for (int i = 0; i < n; ++i) {
        const fz_rect r = kutular[size_t(i)];
        a.nesneler[i].bbox = fz_is_empty_rect(r) ? QRectF() : QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1));
    }
}

Analiz cozumle(const Document &doc, int page)
{
    SayfaTut s(doc, page);
    Analiz a;
    a.akis = icerikYukle(s.p);
    const QVector<Op> ops = belirtec(a.akis);
    fz_context *c = C();
    pdf_obj *res = nullptr;
    muCall([&] { res = pdf_page_resources(c, s.p); });

    QList<DurumGS> yigin;
    yigin.append(DurumGS());
    a.kokCtm.append({0, fz_identity});
    int yolBas = -1, btBas = -1;
    bool yolKirp = false, btGorunmez = false;
    int kokBas = 0;
    QList<int> kokNesneler;

    auto ekleNesne = [&](Kind k, int bas, int son, const QByteArray &resAd, bool fill, bool stroke) {
        Bilgi b;
        b.kind = k;
        b.start = bas;
        b.end = son;
        const DurumGS &g = yigin.last();
        b.ctm = g.ctm;
        for (const DurumGS &x : yigin)
            if (x.kirpma) b.clipped = true;
        b.res = resAd;
        b.hasFill = fill;
        b.hasStroke = stroke;
        b.fill = g.fill;
        b.stroke = g.stroke;
        static const char *sirali[] = {"w", "J", "j", "M", "d", "ri", "i", "gs", "stroke", "fill", "Tc", "Tw", "Tz", "TL", "Tf", "Tr", "Ts"};
        for (const char *key : sirali)
            if (g.st.contains(key))
                b.snapshot += g.st.value(key) + "\n";
        const int derin = int(yigin.size()) - 1;
        b.topStart = bas;
        b.topEnd = son;
        a.nesneler.append(b);
        if (derin > 0)
            kokNesneler.append(int(a.nesneler.size()) - 1);
    };

    for (const Op &o : ops) {
        const QByteArray &ad = o.name;
        DurumGS &g = yigin.last();
        if (ad == "q") {
            if (yigin.size() == 1) {
                kokBas = o.start;
                kokNesneler.clear();
            }
            yigin.append(g);
        } else if (ad == "Q") {
            if (yigin.size() > 1) {
                yigin.removeLast();
                if (yigin.size() == 1) {
                    for (int i : kokNesneler) {
                        a.nesneler[i].topStart = kokBas;
                        a.nesneler[i].topEnd = o.end;
                    }
                    kokNesneler.clear();
                    a.kokCtm.append({o.end, yigin.last().ctm});
                }
            }
        } else if (ad == "cm" && o.nums.size() >= 6) {
            g.ctm = fz_concat(fz_make_matrix(float(o.nums[0]), float(o.nums[1]), float(o.nums[2]), float(o.nums[3]), float(o.nums[4]), float(o.nums[5])), g.ctm);
            if (yigin.size() == 1)
                a.kokCtm.append({o.end, g.ctm});
        } else if (ad == "m" || ad == "l" || ad == "c" || ad == "v" || ad == "y" || ad == "h" || ad == "re") {
            if (yolBas < 0)
                yolBas = o.start;
        } else if (ad == "W" || ad == "W*") {
            yolKirp = true;
        } else if (ad == "n") {
            if (yolKirp) {
                g.kirpma = true;
                if (yigin.size() == 1)
                    a.ilkKokKirpma = qMin(a.ilkKokKirpma, o.end);
            }
            yolBas = -1;
            yolKirp = false;
        } else if (ad == "S" || ad == "s" || ad == "f" || ad == "F" || ad == "f*" || ad == "B" || ad == "B*" || ad == "b" || ad == "b*") {
            if (yolBas >= 0) {
                const bool dolgu = ad != "S" && ad != "s";
                const bool cizgi = ad == "S" || ad == "s" || ad[0] == 'B' || ad[0] == 'b';
                ekleNesne(Kind::Path, yolBas, o.end, {}, dolgu, cizgi);
                if (yolKirp) {
                    yigin.last().kirpma = true;
                    if (yigin.size() == 1)
                        a.ilkKokKirpma = qMin(a.ilkKokKirpma, o.end);
                }
            }
            yolBas = -1;
            yolKirp = false;
        } else if (ad == "BT") {
            btBas = o.start;
            btGorunmez = false;
        } else if (ad == "ET") {
            if (btBas >= 0) {
                ekleNesne(Kind::Text, btBas, o.end, {}, true, false);
                a.nesneler.last().invisible = btGorunmez;
            }
            btBas = -1;
        } else if (ad == "Do") {
            Kind k = Kind::Form;
            muCall([&] {
                pdf_obj *xd = pdf_dict_get(c, res, PDF_NAME(XObject));
                pdf_obj *x = pdf_dict_gets(c, xd, o.nameArg.constData());
                if (x && pdf_name_eq(c, pdf_dict_get(c, x, PDF_NAME(Subtype)), PDF_NAME(Image)))
                    k = Kind::Image;
            });
            ekleNesne(k, o.start, o.end, o.nameArg, true, false);
        } else if (ad == "sh") {
            ekleNesne(Kind::Shading, o.start, o.end, o.nameArg, true, false);
        } else if (ad == "BI") {
            ekleNesne(Kind::InlineImage, o.start, o.end, {}, true, false);
        } else if (ad == "w" || ad == "J" || ad == "j" || ad == "M" || ad == "d" || ad == "ri" || ad == "i" ||
                   ad == "Tc" || ad == "Tw" || ad == "Tz" || ad == "TL" || ad == "Tf" || ad == "Ts") {
            g.st[ad] = dilim(a.akis, o);
        } else if (ad == "Tr") {
            g.st[ad] = dilim(a.akis, o);
            if (!o.nums.isEmpty() && int(o.nums[0]) == 3 && btBas >= 0)
                btGorunmez = true;
            // BT dışında ayarlandıysa sonraki metin nesneleri de görünmezdir
            if (btBas < 0 && !o.nums.isEmpty() && int(o.nums[0]) == 3)
                btGorunmez = true;
            else if (btBas < 0)
                btGorunmez = false;
        } else if (ad == "gs") {
            g.st["gs"] += dilim(a.akis, o) + "\n";
        } else if (ad == "CS" || ad == "G" || ad == "RG" || ad == "K") {
            g.st["stroke"] = dilim(a.akis, o);
            g.stroke = renkOku(o.nums, ad == "G" ? "g" : ad == "RG" ? "rg" : ad == "K" ? "k" : "");
        } else if (ad == "SC" || ad == "SCN") {
            g.st["stroke"] += "\n" + dilim(a.akis, o);
            g.stroke = QColor();
        } else if (ad == "cs" || ad == "g" || ad == "rg" || ad == "k") {
            g.st["fill"] = dilim(a.akis, o);
            g.fill = renkOku(o.nums, ad);
        } else if (ad == "sc" || ad == "scn") {
            g.st["fill"] += "\n" + dilim(a.akis, o);
            g.fill = QColor();
        }
    }
    for (int i : kokNesneler) {
        a.nesneler[i].topStart = kokBas;
        a.nesneler[i].topEnd = int(a.akis.size());
    }
    sinirlariOlc(doc, s.p, a);
    return a;
}

// ---------------------------------------------------------------- önbellek
struct Onbellek {
    const Document *doc = nullptr;
    int page = -1;
    quint64 rev = 0;
    Analiz analiz;
};
Onbellek g_onbellek;

const Analiz &analiz(const Document &doc, int page)
{
    if (g_onbellek.doc != &doc || g_onbellek.page != page || g_onbellek.rev != doc.revision()) {
        g_onbellek.analiz = cozumle(doc, page);
        g_onbellek.doc = &doc;
        g_onbellek.page = page;
        g_onbellek.rev = doc.revision();
    }
    return g_onbellek.analiz;
}

// ---------------------------------------------------------------- düzenleme yardımcıları
QByteArray sayi(double v)
{
    QByteArray s = QByteArray::number(v, 'f', 5);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return s.isEmpty() || s == "-0" ? QByteArray("0") : s;
}

QByteArray matrisMetni(const fz_matrix &m)
{
    return sayi(m.a) + " " + sayi(m.b) + " " + sayi(m.c) + " " + sayi(m.d) + " " + sayi(m.e) + " " + sayi(m.f) + " cm\n";
}

fz_matrix fzMatris(const QTransform &t)
{
    return fz_make_matrix(float(t.m11()), float(t.m12()), float(t.m21()), float(t.m22()), float(t.dx()), float(t.dy()));
}

// Sayfa koordinatındaki dönüşümün kullanıcı uzayındaki karşılığı
fz_matrix kullaniciDonusumu(const Analiz &a, const QTransform &t)
{
    return fz_concat(fz_concat(a.sayfaCtm, fzMatris(t)), fz_invert_matrix(a.sayfaCtm));
}

struct Duzen {
    QMap<int, QByteArray> ekle;                 // konum -> eklenecek bayt
    QVector<QPair<int, int>> sil;               // [bas, son)
    void ekleKonum(int pos, const QByteArray &b) { ekle[pos] += b; }
    void sill(int bas, int son) { sil.append({bas, son}); }
    QByteArray uygula(const QByteArray &akis) const
    {
        QVector<QPair<int, int>> s = sil;
        std::sort(s.begin(), s.end());
        QByteArray out;
        int pos = 0;
        auto kopyala = [&](int ustu) {
            while (pos < ustu) {
                bool atlandi = false;
                int sonraki = ustu;
                for (const auto &d : s) {
                    if (d.second <= pos) continue;
                    if (d.first <= pos) {
                        pos = qMin(d.second, ustu);
                        atlandi = true;
                        break;
                    }
                    sonraki = qMin(sonraki, d.first);
                    break;
                }
                if (atlandi) continue;
                out.append(akis.constData() + pos, sonraki - pos);
                pos = sonraki;
            }
        };
        for (auto it = ekle.begin(); it != ekle.end(); ++it) {
            kopyala(it.key());
            out.append(it.value());
        }
        kopyala(int(akis.size()));
        return out;
    }
};

void icerikYaz(pdf_page *p, const QByteArray &akis)
{
    fz_context *c = C();
    fz_buffer *b = nullptr;
    pdf_obj *s = nullptr;
    muCall([&] {
        b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(akis.constData()), size_t(akis.size()));
        s = pdf_add_stream(c, p->doc, b, nullptr, 0);
        pdf_dict_put_drop(c, p->obj, PDF_NAME(Contents), s);
    });
    fz_drop_buffer(c, b);
}

QList<int> gecerli(const Analiz &a, const QList<int> &l)
{
    QList<int> r;
    for (int i : l)
        if (i >= 0 && i < a.nesneler.size() && !r.contains(i))
            r.append(i);
    std::sort(r.begin(), r.end());
    if (r.isEmpty())
        throw MuError("Nesne seçilmedi.");
    return r;
}

template <class F>
void duzenle(Document &doc, int page, const char *ad, const QList<int> &secim, F &&fn)
{
    // çözümleme edit dışında yapılır (geçici akış gerekir)
    const Analiz a = analiz(doc, page);
    const QList<int> l = gecerli(a, secim);
    doc.edit(ad, [&] {
        SayfaTut s(doc, page);
        Duzen d;
        fn(a, l, d, s.p);
        icerikYaz(s.p, d.uygula(a.akis));
    });
}

} // namespace

// ================================================================ genel API

QList<Object> list(const Document &doc, int page)
{
    const Analiz &a = analiz(doc, page);
    QList<Object> r;
    for (int i = 0; i < a.nesneler.size(); ++i) {
        const Bilgi &b = a.nesneler[i];
        Object o;
        o.index = i;
        o.kind = b.kind;
        o.bbox = b.bbox;
        o.invisible = b.invisible;
        o.clipped = b.clipped;
        o.resource = QString::fromLatin1(b.res);
        o.hasFill = b.hasFill;
        o.hasStroke = b.hasStroke;
        o.fill = b.fill;
        o.stroke = b.stroke;
        r.append(o);
    }
    return r;
}

QByteArray pageContent(const Document &doc, int page)
{
    SayfaTut s(doc, page);
    return icerikYukle(s.p);
}

void setPageContent(Document &doc, int page, const QByteArray &content)
{
    SayfaTut s(doc, page);
    icerikYaz(s.p, content);
}

QRectF bounds(const Document &doc, int page, int index)
{
    const Analiz &a = analiz(doc, page);
    return index >= 0 && index < a.nesneler.size() ? a.nesneler[index].bbox : QRectF();
}

int hitTest(const Document &doc, int page, QPointF pos, double tol)
{
    const Analiz &a = analiz(doc, page);
    for (int i = int(a.nesneler.size()) - 1; i >= 0; --i) {
        const Bilgi &b = a.nesneler[i];
        if (b.invisible || b.bbox.isEmpty() || b.bbox.width() <= 0 || b.bbox.height() <= 0)
            continue;
        if (b.bbox.adjusted(-tol, -tol, tol, tol).contains(pos))
            return i;
    }
    return -1;
}

QList<int> inRect(const Document &doc, int page, const QRectF &rect)
{
    const Analiz &a = analiz(doc, page);
    QList<int> r;
    for (int i = 0; i < a.nesneler.size(); ++i)
        if (!a.nesneler[i].invisible && !a.nesneler[i].bbox.isEmpty() && rect.contains(a.nesneler[i].bbox))
            r.append(i);
    return r;
}

void transform(Document &doc, int page, const QList<int> &indices, const QTransform &t)
{
    duzenle(doc, page, "Nesneleri dönüştür", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *) {
        const fz_matrix U = kullaniciDonusumu(a, t);
        for (int i : l) {
            const Bilgi &b = a.nesneler[i];
            const fz_matrix M = fz_concat(fz_concat(b.ctm, U), fz_invert_matrix(b.ctm));
            d.ekleKonum(b.start, "\nq\n" + matrisMetni(M));
            d.ekleKonum(b.end, "\nQ\n");
        }
    });
}

void remove(Document &doc, int page, const QList<int> &indices)
{
    duzenle(doc, page, "Nesneleri sil", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *) {
        for (int i : l)
            d.sill(a.nesneler[i].start, a.nesneler[i].end);
    });
}

namespace {
// Nesneyi, başka bir kök konumuna taşınabilecek bağımsız bir sarmalayıcı olarak üretir
QByteArray tasinabilir(const Analiz &a, const Bilgi &b, const fz_matrix &U, const fz_matrix &P)
{
    const fz_matrix W = fz_concat(fz_concat(b.ctm, U), fz_invert_matrix(P));
    return "\nq\n" + matrisMetni(W) + b.snapshot + a.akis.mid(b.start, b.end - b.start) + "\nQ\n";
}
} // namespace

void reorder(Document &doc, int page, const QList<int> &indices, Order order)
{
    duzenle(doc, page, "Nesne sırasını değiştir", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *) {
        for (int i : l)
            if (a.nesneler[i].clipped)
                throw MuError("Kırpma yolu altındaki nesnelerin sırası değiştirilemez.");
        const int son = int(a.akis.size());
        QList<int> isle = l;
        if (order == Order::Forward)
            std::reverse(isle.begin(), isle.end());
        QByteArray basaEkle, sonaEkle;
        for (int i : isle) {
            const Bilgi &b = a.nesneler[i];
            d.sill(b.start, b.end);
            switch (order) {
            case Order::Back:
                basaEkle += tasinabilir(a, b, fz_identity, fz_identity);
                break;
            case Order::Front:
                if (son > a.ilkKokKirpma)
                    throw MuError("Sayfada kök düzeyde kırpma var; en öne getirilemez.");
                sonaEkle += tasinabilir(a, b, fz_identity, a.ctmAt(son));
                break;
            case Order::Forward:
            case Order::Backward: {
                int komsu = -1;
                if (order == Order::Forward) {
                    for (int j = i + 1; j < a.nesneler.size(); ++j)
                        if (!l.contains(j) && a.nesneler[j].topStart != b.topStart) { komsu = j; break; }
                } else {
                    for (int j = i - 1; j >= 0; --j)
                        if (!l.contains(j) && a.nesneler[j].topStart != b.topStart) { komsu = j; break; }
                }
                if (komsu < 0)
                    break;   // zaten en üst / en alt
                const int konum = order == Order::Forward ? a.nesneler[komsu].topEnd : a.nesneler[komsu].topStart;
                if (konum > a.ilkKokKirpma)
                    throw MuError("Hedef konumda kırpma var; sıra değiştirilemez.");
                d.ekleKonum(konum, tasinabilir(a, b, fz_identity, a.ctmAt(konum)));
                break;
            }
            }
        }
        if (!basaEkle.isEmpty())
            d.ekleKonum(0, basaEkle);
        if (!sonaEkle.isEmpty())
            d.ekleKonum(son, sonaEkle);
    });
}

QList<int> duplicate(Document &doc, int page, const QList<int> &indices, double dx, double dy)
{
    QList<int> yeni;
    duzenle(doc, page, "Nesneleri çoğalt", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *) {
        const fz_matrix U = kullaniciDonusumu(a, QTransform::fromTranslate(dx, dy));
        int k = 0;
        for (int i : l) {
            const Bilgi &b = a.nesneler[i];
            d.ekleKonum(b.topEnd, tasinabilir(a, b, U, a.ctmAt(b.topEnd)));
            int onceki = 0;
            for (int j = 0; j < a.nesneler.size(); ++j)
                if (a.nesneler[j].start < b.topEnd)
                    ++onceki;
            yeni.append(onceki + k);
            ++k;
        }
    });
    return yeni;
}

void setColors(Document &doc, int page, const QList<int> &indices, const QColor &fill, const QColor &stroke)
{
    duzenle(doc, page, "Nesne rengini değiştir", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *) {
        QByteArray renk;
        if (fill.isValid())
            renk += sayi(fill.redF()) + " " + sayi(fill.greenF()) + " " + sayi(fill.blueF()) + " rg\n";
        if (stroke.isValid())
            renk += sayi(stroke.redF()) + " " + sayi(stroke.greenF()) + " " + sayi(stroke.blueF()) + " RG\n";
        for (int i : l) {
            const Bilgi &b = a.nesneler[i];
            if (b.kind != Kind::Path && b.kind != Kind::Text)
                continue;
            d.ekleKonum(b.start, "\nq\n" + renk);
            d.ekleKonum(b.end, "\nQ\n");
        }
    });
}

void setOpacity(Document &doc, int page, const QList<int> &indices, double opacity)
{
    duzenle(doc, page, "Nesne saydamlığı", indices, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *p) {
        fz_context *c = C();
        QByteArray ad;
        muCall([&] {
            pdf_obj *res = pdf_page_resources(c, p);
            if (!res) {
                res = pdf_new_dict(c, p->doc, 1);
                pdf_dict_put_drop(c, p->obj, PDF_NAME(Resources), res);
                res = pdf_dict_get(c, p->obj, PDF_NAME(Resources));
            }
            pdf_obj *egs = pdf_dict_get(c, res, PDF_NAME(ExtGState));
            if (!egs) {
                pdf_dict_put_dict(c, res, PDF_NAME(ExtGState), 4);
                egs = pdf_dict_get(c, res, PDF_NAME(ExtGState));
            }
            char isim[32];
            for (int n = 1;; ++n) {
                std::snprintf(isim, sizeof isim, "PAOp%d", n);
                if (!pdf_dict_gets(c, egs, isim))
                    break;
            }
            pdf_obj *g = pdf_new_dict(c, p->doc, 3);
            pdf_dict_put_real(c, g, PDF_NAME(ca), qBound(0.0, opacity, 1.0));
            pdf_dict_put_real(c, g, PDF_NAME(CA), qBound(0.0, opacity, 1.0));
            pdf_dict_puts_drop(c, egs, isim, g);
            ad = QByteArray(isim);
        });
        for (int i : l) {
            d.ekleKonum(a.nesneler[i].start, "\nq\n/" + ad + " gs\n");
            d.ekleKonum(a.nesneler[i].end, "\nQ\n");
        }
    });
}

void replaceImage(Document &doc, int page, int index, const QImage &image)
{
    if (image.isNull())
        throw MuError("Resim geçersiz.");
    duzenle(doc, page, "Resmi değiştir", {index}, [&](const Analiz &a, const QList<int> &l, Duzen &d, pdf_page *p) {
        const Bilgi &b = a.nesneler[l.first()];
        if (b.kind != Kind::Image && b.kind != Kind::InlineImage)
            throw MuError("Seçili nesne bir resim değil.");
        QByteArray png;
        {
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            image.save(&buf, "PNG");
        }
        fz_context *c = C();
        QByteArray ad;
        fz_buffer *fb = nullptr;
        fz_image *im = nullptr;
        pdf_obj *ref = nullptr;
        fz_var(fb);
        fz_var(im);
        fz_var(ref);
        muCall([&] {
            fz_try(c) {
                fb = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(png.constData()), size_t(png.size()));
                im = fz_new_image_from_buffer(c, fb);
                ref = pdf_add_image(c, p->doc, im);
                pdf_obj *res = pdf_page_resources(c, p);
                if (!res) {
                    pdf_dict_put_dict(c, p->obj, PDF_NAME(Resources), 4);
                    res = pdf_dict_get(c, p->obj, PDF_NAME(Resources));
                }
                pdf_obj *xd = pdf_dict_get(c, res, PDF_NAME(XObject));
                if (!xd) {
                    pdf_dict_put_dict(c, res, PDF_NAME(XObject), 4);
                    xd = pdf_dict_get(c, res, PDF_NAME(XObject));
                }
                char isim[32];
                for (int n = 1;; ++n) {
                    std::snprintf(isim, sizeof isim, "PAImg%d", n);
                    if (!pdf_dict_gets(c, xd, isim))
                        break;
                }
                pdf_dict_puts(c, xd, isim, ref);
                ad = QByteArray(isim);
            }
            fz_always(c) {
                pdf_drop_obj(c, ref);
                fz_drop_image(c, im);
                fz_drop_buffer(c, fb);
            }
            fz_catch(c) {
                fz_rethrow(c);
            }
        });
        d.sill(b.start, b.end);
        d.ekleKonum(b.start, "\n/" + ad + " Do\n");
    });
}

QImage extractImage(const Document &doc, int page, int index)
{
    const Analiz &a = analiz(doc, page);
    if (index < 0 || index >= a.nesneler.size())
        throw MuError("Geçersiz nesne.");
    const Bilgi &b = a.nesneler[index];
    if (b.kind == Kind::Image) {
        SayfaTut s(doc, page);
        fz_context *c = C();
        fz_image *im = nullptr;
        fz_pixmap *pix = nullptr, *rgb = nullptr;
        fz_var(im);
        fz_var(pix);
        fz_var(rgb);
        QImage sonuc;
        int w = 0, h = 0, n = 0, stride = 0;
        const unsigned char *veri = nullptr;
        muCall([&] {
            fz_try(c) {
                pdf_obj *res = pdf_page_resources(c, s.p);
                pdf_obj *x = pdf_dict_gets(c, pdf_dict_get(c, res, PDF_NAME(XObject)), b.res.constData());
                im = pdf_load_image(c, doc.pdf(), x);
                pix = fz_get_pixmap_from_image(c, im, nullptr, nullptr, nullptr, nullptr);
                rgb = fz_convert_pixmap(c, pix, fz_device_rgb(c), nullptr, nullptr, fz_default_color_params, 1);
                w = rgb->w; h = rgb->h; n = rgb->n; stride = int(rgb->stride);
                veri = rgb->samples;
                // QImage'a kopyala (yıkıcılı nesne yok: yalnızca işaretçiler)
            }
            fz_catch(c) {
                fz_drop_pixmap(c, rgb);
                fz_drop_pixmap(c, pix);
                fz_drop_image(c, im);
                fz_rethrow(c);
            }
        });
        if (veri && (n == 4 || n == 3))
            sonuc = QImage(veri, w, h, stride, n == 4 ? QImage::Format_RGBA8888 : QImage::Format_RGB888).copy();
        fz_drop_pixmap(c, rgb);
        fz_drop_pixmap(c, pix);
        fz_drop_image(c, im);
        if (!sonuc.isNull())
            return sonuc;
    }
    // diğer nesneler: sınırdaki bölgeyi 300 dpi çiz
    return doc.render(page, 300.0 / 72.0, true, false, b.bbox);
}

} // namespace pa::objects

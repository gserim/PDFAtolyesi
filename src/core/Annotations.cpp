#include "core/Annotations.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>
#include <ctime>
#include <memory>
#include <vector>

#include "core/Document.h"

namespace pa {

// ================================================================ ölçek

double MeasureScale::unitInPoints(const QString &u)
{
    if (u == QLatin1String("mm")) return 72.0 / 25.4;
    if (u == QLatin1String("cm")) return 72.0 / 2.54;
    if (u == QLatin1String("m")) return 7200.0 / 2.54;
    if (u == QLatin1String("km")) return 7200000.0 / 2.54;
    if (u == QLatin1String("in")) return 72.0;
    if (u == QLatin1String("ft")) return 864.0;
    if (u == QLatin1String("yd")) return 2592.0;
    return 1.0;   // pt
}

double MeasureScale::toReal(double points) const
{
    const double kagit = points / unitInPoints(paperUnit);
    return kagit * (paper > 0 ? real / paper : 1.0);
}

double MeasureScale::areaToReal(double sq) const
{
    const double u = unitInPoints(paperUnit);
    const double k = paper > 0 ? real / paper : 1.0;
    return sq / (u * u) * k * k;
}

QString MeasureScale::lengthText(double points) const
{
    return QLocale(QLocale::Turkish).toString(toReal(points), 'f', decimals) + QLatin1Char(' ') + realUnit;
}

QString MeasureScale::areaText(double sq) const
{
    return QLocale(QLocale::Turkish).toString(areaToReal(sq), 'f', decimals) + QLatin1Char(' ') + realUnit +
           QStringLiteral("²");
}

QString annotTypeName(const QString &t, const QString &it)
{
    if (t == QLatin1String("FreeText")) {
        if (it == QLatin1String("FreeTextTypeWriter")) return QStringLiteral("Daktilo");
        if (it == QLatin1String("FreeTextCallout")) return QStringLiteral("Çağrı");
        return QStringLiteral("Metin Kutusu");
    }
    if (t == QLatin1String("Line")) {
        if (it == QLatin1String("LineDimension")) return QStringLiteral("Mesafe");
        if (it == QLatin1String("LineArrow")) return QStringLiteral("Ok");
        return QStringLiteral("Çizgi");
    }
    if (t == QLatin1String("Polygon")) {
        if (it == QLatin1String("PolygonDimension")) return QStringLiteral("Alan Ölçümü");
        if (it == QLatin1String("PolygonCloud")) return QStringLiteral("Bulut");
        return QStringLiteral("Çokgen");
    }
    if (t == QLatin1String("PolyLine"))
        return it == QLatin1String("PolyLineDimension") ? QStringLiteral("Çevre Ölçümü") : QStringLiteral("Çoklu Çizgi");
    static const QHash<QString, QString> adlar = {
        {QStringLiteral("Text"), QStringLiteral("Yapışkan Not")},
        {QStringLiteral("Square"), QStringLiteral("Dikdörtgen")},
        {QStringLiteral("Circle"), QStringLiteral("Elips")},
        {QStringLiteral("Highlight"), QStringLiteral("Vurgu")},
        {QStringLiteral("Underline"), QStringLiteral("Altı Çizili")},
        {QStringLiteral("Squiggly"), QStringLiteral("Dalgalı Çizgi")},
        {QStringLiteral("StrikeOut"), QStringLiteral("Üstü Çizili")},
        {QStringLiteral("Stamp"), QStringLiteral("Damga")},
        {QStringLiteral("Caret"), QStringLiteral("Metin Ekleme İşareti")},
        {QStringLiteral("Ink"), QStringLiteral("Kalem")},
        {QStringLiteral("FileAttachment"), QStringLiteral("Dosya Eki")},
        {QStringLiteral("Redact"), QStringLiteral("Karartma")},
        {QStringLiteral("Sound"), QStringLiteral("Ses")},
    };
    return adlar.value(t, t);
}

namespace annots {
namespace {

inline fz_context *C() { return ctx(); }
inline fz_rect fr(const QRectF &r) { return fz_make_rect(float(r.left()), float(r.top()), float(r.right()), float(r.bottom())); }
inline QRectF qr(const fz_rect &r) { return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)); }
inline fz_point fp(const QPointF &p) { return fz_make_point(float(p.x()), float(p.y())); }
inline QPointF qp(const fz_point &p) { return QPointF(p.x, p.y); }

// pdf_page için RAII
struct Sayfa {
    pdf_page *p = nullptr;
    Sayfa(const Document &d, int n)
    {
        d.requirePdf();
        if (n < 0 || n >= d.pageCount())
            throw MuError("Geçersiz sayfa numarası.");
        muCall([&] { p = pdf_load_page(C(), d.pdf(), n); });
    }
    ~Sayfa()
    {
        if (p)
            fz_drop_page(C(), &p->super);
    }
    Sayfa(const Sayfa &) = delete;
    Sayfa &operator=(const Sayfa &) = delete;
};

int kimlik(pdf_annot *a)
{
    int n = 0;
    muCall([&] { n = pdf_to_num(C(), pdf_annot_obj(C(), a)); });
    return n;
}

pdf_annot *bul(pdf_page *p, int id)
{
    pdf_annot *sonuc = nullptr;
    muCall([&] {
        for (pdf_annot *a = pdf_first_annot(C(), p); a; a = pdf_next_annot(C(), a))
            if (pdf_to_num(C(), pdf_annot_obj(C(), a)) == id) {
                sonuc = a;
                break;
            }
    });
    return sonuc;
}

pdf_annot *bulZorunlu(pdf_page *p, int id)
{
    pdf_annot *a = bul(p, id);
    if (!a)
        throw MuError("Açıklama bulunamadı (silinmiş olabilir).");
    return a;
}

void renk(pdf_annot *a, const QColor &c, bool ic)
{
    float v[3] = {float(c.redF()), float(c.greenF()), float(c.blueF())};
    const bool gecerli = c.isValid();
    muCall([&] {
        if (ic)
            pdf_set_annot_interior_color(C(), a, gecerli ? 3 : 0, v);
        else
            pdf_set_annot_color(C(), a, gecerli ? 3 : 0, v);
    });
}

// Ortak biçim: renk, saydamlık, kalınlık, yazar, tarih
void ortak(pdf_annot *a, const AnnotStyle &st, bool renkAyarla = true, bool kalinlik = true)
{
    QByteArray yazar = utf8(st.author);
    const float op = float(qBound(0.05, st.opacity, 1.0));
    const float w = float(st.width);
    const bool kesik = st.dashed;
    if (renkAyarla && st.color.isValid())
        renk(a, st.color, false);
    muCall([&] {
        fz_context *c = C();
        if (op < 0.999f)
            pdf_set_annot_opacity(c, a, op);
        if (kalinlik && pdf_annot_has_border(c, a)) {
            pdf_set_annot_border_width(c, a, w);
            if (kesik) {
                pdf_set_annot_border_style(c, a, PDF_BORDER_STYLE_DASHED);
                pdf_clear_annot_border_dash(c, a);
                pdf_add_annot_border_dash_item(c, a, 4);
                pdf_add_annot_border_dash_item(c, a, 3);
            }
        }
        if (yazar.size())
            pdf_set_annot_author(c, a, yazar.constData());
        pdf_set_annot_modification_date(c, a, int64_t(time(nullptr)));
    });
}

void icerik(pdf_annot *a, const QString &s)
{
    QByteArray b = utf8(s);
    muCall([&] { pdf_set_annot_contents(C(), a, b.constData()); });
}

void konuAyarla(pdf_annot *a, const QString &s)
{
    QByteArray b = utf8(s);
    muCall([&] { pdf_dict_puts_drop(C(), pdf_annot_obj(C(), a), "Subj", pdf_new_text_string(C(), b.constData())); });
}

// Açık bir sayfada yeni açıklama oluşturur, kurulum işlevini çalıştırır, görünümünü üretir.
template <class F>
int olustur(pdf_page *p, enum pdf_annot_type tur, F &&kur)
{
    pdf_annot *a = nullptr;
    muCall([&] { a = pdf_create_annot(C(), p, tur); });
    int id = 0;
    try {
        kur(a);
        muCall([&] {
            pdf_update_annot(C(), a);
            id = pdf_to_num(C(), pdf_annot_obj(C(), a));
        });
    } catch (...) {
        try {
            muCall([&] {
                pdf_delete_annot(C(), p, a);
                pdf_drop_annot(C(), a);
            });
        } catch (...) {
        }
        throw;
    }
    muCall([&] { pdf_drop_annot(C(), a); });
    return id;
}

// Tek açıklamalık işlem: geri alma adımı + sayfa yükleme
template <class F>
int tekIslem(Document &doc, int page, const char *ad, F &&fn)
{
    int id = 0;
    doc.edit(ad, [&] {
        Sayfa s(doc, page);
        id = fn(s.p);
    });
    return id;
}

std::vector<fz_point> noktalar(const QList<QPointF> &l)
{
    std::vector<fz_point> v;
    v.reserve(size_t(l.size()));
    for (const QPointF &q : l)
        v.push_back(fp(q));
    return v;
}

// ---- bilgi okuma ----
AnnotInfo bilgi(pdf_annot *a, int page)
{
    AnnotInfo i;
    i.page = page;
    const char *tur = nullptr, *it = nullptr, *icerikS = nullptr, *yazarS = nullptr, *ikon = nullptr, *konu = nullptr;
    const char *dosya = nullptr;
    int64_t tarih = 0;
    float c[4] = {0, 0, 0, 0}, ic[4] = {0, 0, 0, 0};
    int cn = 0, icn = 0;
    float op = 1, w = 0, boyut = 0;
    int dolguVar = 0, kalinlikVar = 0, dosyaVar = 0;
    fz_rect r;
    int num = 0;
    pdf_filespec_params fsp{};
    muCall([&] {
        fz_context *x = C();
        pdf_obj *o = pdf_annot_obj(x, a);
        num = pdf_to_num(x, o);
        enum pdf_annot_type t = pdf_annot_type(x, a);
        tur = pdf_string_from_annot_type(x, t);
        pdf_obj *itn = pdf_dict_get(x, o, PDF_NAME(IT));
        if (pdf_is_name(x, itn))
            it = pdf_to_name(x, itn);
        r = pdf_bound_annot(x, a);
        icerikS = pdf_annot_contents(x, a);
        if (pdf_annot_has_author(x, a))
            yazarS = pdf_annot_author(x, a);
        tarih = pdf_annot_modification_date(x, a);
        konu = pdf_to_text_string(x, pdf_dict_gets(x, o, "Subj"));
        if (pdf_annot_has_icon_name(x, a))
            ikon = pdf_annot_icon_name(x, a);
        op = pdf_annot_opacity(x, a);
        if (t == PDF_ANNOT_FREE_TEXT) {
            const char *font = nullptr;
            pdf_annot_default_appearance(x, a, &font, &boyut, &cn, c);
        } else {
            pdf_annot_color(x, a, &cn, c);
        }
        dolguVar = pdf_annot_has_interior_color(x, a);
        if (dolguVar)
            pdf_annot_interior_color(x, a, &icn, ic);
        kalinlikVar = pdf_annot_has_border(x, a);
        if (kalinlikVar)
            w = pdf_annot_border_width(x, a);
        dosyaVar = pdf_annot_has_filespec(x, a);
        if (dosyaVar) {
            pdf_obj *fs = pdf_annot_filespec(x, a);
            if (fs) {
                pdf_get_filespec_params(x, fs, &fsp);
                dosya = fsp.filename;
            }
        }
    });
    auto qrenk = [](int n, const float *v) {
        if (n == 1) return QColor::fromRgbF(v[0], v[0], v[0]);
        if (n == 3) return QColor::fromRgbF(v[0], v[1], v[2]);
        if (n == 4) return QColor::fromRgbF((1 - v[0]) * (1 - v[3]), (1 - v[1]) * (1 - v[3]), (1 - v[2]) * (1 - v[3]));
        return QColor();
    };
    i.id = num;
    i.subtype = QString::fromLatin1(tur ? tur : "");
    i.intent = QString::fromLatin1(it ? it : "");
    i.rect = qr(r);
    i.contents = QString::fromUtf8(icerikS ? icerikS : "");
    i.author = QString::fromUtf8(yazarS ? yazarS : "");
    i.subject = QString::fromUtf8(konu ? konu : "");
    i.icon = QString::fromUtf8(ikon ? ikon : "");
    if (tarih > 0)
        i.modified = QDateTime::fromSecsSinceEpoch(tarih);
    i.color = qrenk(cn, c);
    i.hasFill = dolguVar;
    if (dolguVar)
        i.fill = qrenk(icn, ic);
    i.opacity = op;
    i.hasWidth = kalinlikVar;
    i.width = w;
    i.fontSize = boyut;
    i.hasFile = dosyaVar;
    i.fileName = QString::fromUtf8(dosya ? dosya : "");
    static const QSet<QString> sabit = {QStringLiteral("Text"), QStringLiteral("FileAttachment"), QStringLiteral("Caret"),
                                        QStringLiteral("Highlight"), QStringLiteral("Underline"),
                                        QStringLiteral("StrikeOut"), QStringLiteral("Squiggly"), QStringLiteral("Sound")};
    i.resizable = !sabit.contains(i.subtype);
    return i;
}

bool listelenir(pdf_annot *a)
{
    int gizli = 0;
    enum pdf_annot_type t = PDF_ANNOT_UNKNOWN;
    muCall([&] {
        t = pdf_annot_type(C(), a);
        gizli = pdf_annot_flags(C(), a) & PDF_ANNOT_IS_HIDDEN;
    });
    return !gizli && t != PDF_ANNOT_POPUP && t != PDF_ANNOT_LINK && t != PDF_ANNOT_WIDGET;
}

QList<pdf_annot *> sayfaAciklamalari(pdf_page *p)
{
    QList<pdf_annot *> l;
    pdf_annot *a = nullptr;
    muCall([&] { a = pdf_first_annot(C(), p); });
    while (a) {
        if (listelenir(a))
            l.append(a);
        muCall([&] { a = pdf_next_annot(C(), a); });
    }
    return l;
}

double parcaUzaklik(QPointF p, QPointF a, QPointF b)
{
    const QPointF ab = b - a;
    const double l2 = ab.x() * ab.x() + ab.y() * ab.y();
    double t = l2 > 0 ? ((p - a).x() * ab.x() + (p - a).y() * ab.y()) / l2 : 0;
    t = qBound(0.0, t, 1.0);
    const QPointF d = p - (a + ab * t);
    return std::sqrt(d.x() * d.x() + d.y() * d.y());
}

// Çizgi türü açıklamalarda (çizgi, kalem, çoklu çizgi) hassas isabet denetimi
bool isabet(pdf_annot *a, QPointF pos, double tol)
{
    fz_rect r;
    enum pdf_annot_type t = PDF_ANNOT_UNKNOWN;
    float w = 1;
    muCall([&] {
        r = pdf_bound_annot(C(), a);
        t = pdf_annot_type(C(), a);
        if (pdf_annot_has_border(C(), a))
            w = pdf_annot_border_width(C(), a);
    });
    if (!qr(r).adjusted(-tol, -tol, tol, tol).contains(pos))
        return false;
    const double esik = tol + w / 2;
    if (t == PDF_ANNOT_LINE) {
        fz_point p1, p2;
        muCall([&] { pdf_annot_line(C(), a, &p1, &p2); });
        return parcaUzaklik(pos, qp(p1), qp(p2)) <= esik;
    }
    if (t == PDF_ANNOT_POLY_LINE) {
        int n = 0;
        muCall([&] { n = pdf_annot_vertex_count(C(), a); });
        std::vector<fz_point> v(size_t(qMax(n, 0)));
        muCall([&] { for (int k = 0; k < n; ++k) v[size_t(k)] = pdf_annot_vertex(C(), a, k); });
        for (int k = 1; k < n; ++k)
            if (parcaUzaklik(pos, qp(v[size_t(k - 1)]), qp(v[size_t(k)])) <= esik)
                return true;
        return false;
    }
    if (t == PDF_ANNOT_INK) {
        int sn = 0;
        muCall([&] { sn = pdf_annot_ink_list_count(C(), a); });
        for (int s = 0; s < sn; ++s) {
            int n = 0;
            muCall([&] { n = pdf_annot_ink_list_stroke_count(C(), a, s); });
            std::vector<fz_point> v(size_t(qMax(n, 0)));
            muCall([&] { for (int k = 0; k < n; ++k) v[size_t(k)] = pdf_annot_ink_list_stroke_vertex(C(), a, s, k); });
            if (n == 1 && parcaUzaklik(pos, qp(v[0]), qp(v[0])) <= esik)
                return true;
            for (int k = 1; k < n; ++k)
                if (parcaUzaklik(pos, qp(v[size_t(k - 1)]), qp(v[size_t(k)])) <= esik)
                    return true;
        }
        return false;
    }
    return true;
}

// Sayfa uzayı (MuPDF) <-> PDF kullanıcı uzayı dönüşümü (XFDF için)
fz_matrix sayfaDonusumu(pdf_page *p)
{
    fz_matrix ctm = fz_identity;
    muCall([&] { pdf_page_transform(C(), p, nullptr, &ctm); });
    return ctm;
}

} // namespace

// ================================================================ okuma

QList<AnnotInfo> list(const Document &doc, int page)
{
    QList<AnnotInfo> l;
    if (!doc.isPdf())
        return l;
    Sayfa s(doc, page);
    for (pdf_annot *a : sayfaAciklamalari(s.p))
        l.append(bilgi(a, page));
    return l;
}

QList<AnnotInfo> listAll(const Document &doc)
{
    QList<AnnotInfo> l;
    if (!doc.isPdf())
        return l;
    const int n = doc.pageCount();
    for (int i = 0; i < n; ++i)
        l.append(list(doc, i));
    return l;
}

bool find(const Document &doc, int page, int id, AnnotInfo &out)
{
    if (!doc.isPdf() || page < 0 || page >= doc.pageCount())
        return false;
    Sayfa s(doc, page);
    pdf_annot *a = bul(s.p, id);
    if (!a)
        return false;
    out = bilgi(a, page);
    return true;
}

int hitTest(const Document &doc, int page, QPointF pos, double tol)
{
    if (!doc.isPdf())
        return 0;
    Sayfa s(doc, page);
    int sonuc = 0;
    for (pdf_annot *a : sayfaAciklamalari(s.p))   // en üstteki (son çizilen) kazanır
        if (isabet(a, pos, tol))
            sonuc = kimlik(a);
    return sonuc;
}

QList<int> hitTestPath(const Document &doc, int page, const QList<QPointF> &path, double tol)
{
    QList<int> sonuc;
    if (!doc.isPdf())
        return sonuc;
    Sayfa s(doc, page);
    for (pdf_annot *a : sayfaAciklamalari(s.p))
        for (const QPointF &q : path)
            if (isabet(a, q, tol)) {
                sonuc.append(kimlik(a));
                break;
            }
    return sonuc;
}

// ================================================================ oluşturma

int addNote(Document &doc, int page, QPointF pos, const QString &text, const AnnotStyle &st)
{
    return tekIslem(doc, page, "Yapışkan not", [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_TEXT, [&](pdf_annot *a) {
            const fz_rect r = fz_make_rect(float(pos.x()), float(pos.y()), float(pos.x() + 20), float(pos.y() + 20));
            muCall([&] {
                pdf_set_annot_rect(C(), a, r);
                pdf_set_annot_icon_name(C(), a, "Comment");
            });
            ortak(a, st, true, false);
            icerik(a, text);
        });
    });
}

int addFreeText(Document &doc, int page, QRectF box, const QString &text, const AnnotStyle &st, bool border,
                const QPointF *calloutTip)
{
    const char *ad = calloutTip ? "Çağrı" : border ? "Metin kutusu" : "Daktilo";
    return tekIslem(doc, page, ad, [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_FREE_TEXT, [&](pdf_annot *a) {
            const fz_rect r = fr(box);
            const QColor rc = st.color.isValid() ? st.color : QColor(Qt::black);
            float v[3] = {float(rc.redF()), float(rc.greenF()), float(rc.blueF())};
            const float boyut = float(st.fontSize > 0 ? st.fontSize : 12);
            const float w = border ? float(qMax(st.width, 0.5)) : 0.0f;
            fz_point cl[3];
            bool cagri = false;
            if (calloutTip) {
                cagri = true;
                const QPointF uc = *calloutTip;
                QPointF kenar, dirsek;
                if (uc.x() < box.left()) {
                    kenar = QPointF(box.left(), box.center().y());
                    dirsek = kenar - QPointF(qMin(18.0, (box.left() - uc.x()) / 2), 0);
                } else if (uc.x() > box.right()) {
                    kenar = QPointF(box.right(), box.center().y());
                    dirsek = kenar + QPointF(qMin(18.0, (uc.x() - box.right()) / 2), 0);
                } else if (uc.y() < box.top()) {
                    kenar = QPointF(box.center().x(), box.top());
                    dirsek = kenar - QPointF(0, qMin(18.0, (box.top() - uc.y()) / 2));
                } else {
                    kenar = QPointF(box.center().x(), box.bottom());
                    dirsek = kenar + QPointF(0, qMin(18.0, qMax(0.0, uc.y() - box.bottom()) / 2));
                }
                cl[0] = fp(uc);
                cl[1] = fp(dirsek);
                cl[2] = fp(kenar);
            }
            muCall([&] {
                fz_context *c = C();
                pdf_set_annot_rect(c, a, r);
                pdf_set_annot_default_appearance(c, a, "Helv", boyut, 3, v);
                pdf_set_annot_border_width(c, a, w);
                if (cagri) {
                    pdf_set_annot_intent(c, a, PDF_ANNOT_IT_FREETEXT_CALLOUT);
                    pdf_set_annot_callout_line(c, a, cl, 3);
                    // MuPDF 1.26: pdf_set_annot_callout_style işlemi kapatmıyor; LE doğrudan yazılır
                    pdf_dict_put(c, pdf_annot_obj(c, a), PDF_NAME(LE), pdf_name_from_line_ending(c, PDF_ANNOT_LE_OPEN_ARROW));
                    pdf_dirty_annot(c, a);
                } else if (w <= 0) {
                    pdf_set_annot_intent(c, a, PDF_ANNOT_IT_FREETEXT_TYPEWRITER);
                }
            });
            if (border && st.fill.isValid())
                renk(a, st.fill, true);
            AnnotStyle s2 = st;
            ortak(a, s2, false, false);
            icerik(a, text);
        });
    });
}

int addTextMarkup(Document &doc, int page, const char *subtype, const QList<QRectF> &quads, const AnnotStyle &st,
                  const QString &contents)
{
    if (quads.isEmpty())
        throw MuError("İşaretlenecek metin seçilmedi.");
    enum pdf_annot_type tur = PDF_ANNOT_HIGHLIGHT;
    muCall([&] { tur = pdf_annot_type_from_string(C(), subtype); });
    std::vector<fz_quad> q;
    for (const QRectF &r : quads)
        q.push_back(fz_quad_from_rect(fr(r)));
    return tekIslem(doc, page, "Metin işaretleme", [&](pdf_page *p) {
        return olustur(p, tur, [&](pdf_annot *a) {
            muCall([&] { pdf_set_annot_quad_points(C(), a, int(q.size()), q.data()); });
            ortak(a, st, true, false);
            if (!contents.isEmpty())
                icerik(a, contents);
        });
    });
}

int addShape(Document &doc, int page, bool ellipse, QRectF box, const AnnotStyle &st, bool cloudy)
{
    return tekIslem(doc, page, ellipse ? "Elips" : "Dikdörtgen", [&](pdf_page *p) {
        return olustur(p, ellipse ? PDF_ANNOT_CIRCLE : PDF_ANNOT_SQUARE, [&](pdf_annot *a) {
            const fz_rect r = fr(box);
            muCall([&] {
                pdf_set_annot_rect(C(), a, r);
                if (cloudy) {
                    pdf_set_annot_border_effect(C(), a, PDF_BORDER_EFFECT_CLOUDY);
                    pdf_set_annot_border_effect_intensity(C(), a, 1);
                }
            });
            ortak(a, st);
            if (st.fill.isValid())
                renk(a, st.fill, true);
        });
    });
}

int addLine(Document &doc, int page, QPointF pa_, QPointF pb_, const AnnotStyle &st, bool arrow, const QString &caption,
            bool dimension)
{
    return tekIslem(doc, page, dimension ? "Mesafe ölçümü" : arrow ? "Ok" : "Çizgi", [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_LINE, [&](pdf_annot *a) {
            const fz_point a1 = fp(pa_), b1 = fp(pb_);
            muCall([&] {
                fz_context *c = C();
                pdf_set_annot_line(c, a, a1, b1);
                if (dimension) {
                    pdf_set_annot_line_ending_styles(c, a, PDF_ANNOT_LE_BUTT, PDF_ANNOT_LE_BUTT);
                    pdf_set_annot_intent(c, a, PDF_ANNOT_IT_LINE_DIMENSION);
                } else if (arrow) {
                    pdf_set_annot_line_ending_styles(c, a, PDF_ANNOT_LE_NONE, PDF_ANNOT_LE_OPEN_ARROW);
                    pdf_set_annot_intent(c, a, PDF_ANNOT_IT_LINE_ARROW);
                }
            });
            ortak(a, st);
            if (!caption.isEmpty()) {
                icerik(a, caption);
                muCall([&] { pdf_set_annot_line_caption(C(), a, 1); });
            }
        });
    });
}

int addPolygon(Document &doc, int page, const QList<QPointF> &pts, bool closed, const AnnotStyle &st, bool cloudy,
               const QString &contents, const QString &intent)
{
    if (pts.size() < 2)
        throw MuError("En az iki nokta gerekli.");
    std::vector<fz_point> v = noktalar(pts);
    QByteArray it = intent.toLatin1();
    return tekIslem(doc, page, closed ? "Çokgen" : "Çoklu çizgi", [&](pdf_page *p) {
        return olustur(p, closed ? PDF_ANNOT_POLYGON : PDF_ANNOT_POLY_LINE, [&](pdf_annot *a) {
            muCall([&] {
                fz_context *c = C();
                pdf_set_annot_vertices(c, a, int(v.size()), v.data());
                if (cloudy && closed) {
                    pdf_set_annot_border_effect(c, a, PDF_BORDER_EFFECT_CLOUDY);
                    pdf_set_annot_border_effect_intensity(c, a, 1);
                    pdf_set_annot_intent(c, a, PDF_ANNOT_IT_POLYGON_CLOUD);
                }
                if (it.size())
                    pdf_set_annot_intent(c, a, pdf_intent_from_string(c, it.constData()));
            });
            ortak(a, st);
            if (closed && st.fill.isValid())
                renk(a, st.fill, true);
            if (!contents.isEmpty())
                icerik(a, contents);
        });
    });
}

int addInk(Document &doc, int page, const QList<QList<QPointF>> &strokes, const AnnotStyle &st)
{
    std::vector<int> say;
    std::vector<fz_point> v;
    for (const auto &s : strokes) {
        if (s.isEmpty())
            continue;
        say.push_back(int(s.size()));
        for (const QPointF &q : s)
            v.push_back(fp(q));
    }
    if (say.empty())
        throw MuError("Çizim boş.");
    return tekIslem(doc, page, "Kalem", [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_INK, [&](pdf_annot *a) {
            muCall([&] { pdf_set_annot_ink_list(C(), a, int(say.size()), say.data(), v.data()); });
            ortak(a, st);
        });
    });
}

int addStamp(Document &doc, int page, QRectF box, const QImage &image, const QString &name, const AnnotStyle &st)
{
    QByteArray png;
    {
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        image.save(&b, "PNG");
    }
    if (png.isEmpty())
        throw MuError("Damga resmi hazırlanamadı.");
    return tekIslem(doc, page, "Damga", [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_STAMP, [&](pdf_annot *a) {
            const fz_rect r = fr(box);
            fz_buffer *buf = nullptr;
            fz_image *img = nullptr;
            try {
                muCall([&] {
                    fz_context *c = C();
                    pdf_set_annot_rect(c, a, r);
                    buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(png.constData()),
                                                         size_t(png.size()));
                    img = fz_new_image_from_buffer(c, buf);
                    pdf_set_annot_stamp_image(c, a, img);
                });
            } catch (...) {
                fz_drop_image(C(), img);
                fz_drop_buffer(C(), buf);
                throw;
            }
            fz_drop_image(C(), img);
            fz_drop_buffer(C(), buf);
            AnnotStyle s2 = st;
            ortak(a, s2, false, false);
            icerik(a, name);
            konuAyarla(a, name);
        });
    });
}

namespace {
int caretOlustur(pdf_page *p, QPointF pos, const QString &text, const AnnotStyle &st, int irt)
{
    return olustur(p, PDF_ANNOT_CARET, [&](pdf_annot *a) {
        const fz_rect r = fz_make_rect(float(pos.x() - 6), float(pos.y() - 10), float(pos.x() + 6), float(pos.y()));
        muCall([&] {
            fz_context *c = C();
            pdf_set_annot_rect(c, a, r);
            if (irt > 0) {
                pdf_obj *o = pdf_annot_obj(c, a);
                pdf_dict_put_drop(c, o, PDF_NAME(IRT), pdf_new_indirect(c, p->doc, irt, 0));
                pdf_dict_put_name(c, o, PDF_NAME(IT), "Replace");
            }
        });
        ortak(a, st, true, false);
        icerik(a, text);
    });
}
} // namespace

int addCaret(Document &doc, int page, QPointF pos, const QString &text, const AnnotStyle &st, int inReplyTo)
{
    return tekIslem(doc, page, "Metin ekleme işareti", [&](pdf_page *p) { return caretOlustur(p, pos, text, st, inReplyTo); });
}

int addReplace(Document &doc, int page, const QList<QRectF> &quads, const QString &newText, const AnnotStyle &st)
{
    if (quads.isEmpty())
        throw MuError("Değiştirilecek metin seçilmedi.");
    std::vector<fz_quad> q;
    for (const QRectF &r : quads)
        q.push_back(fz_quad_from_rect(fr(r)));
    const QRectF son = quads.last();
    return tekIslem(doc, page, "Metni değiştir", [&](pdf_page *p) {
        int cizik = olustur(p, PDF_ANNOT_STRIKE_OUT, [&](pdf_annot *a) {
            muCall([&] { pdf_set_annot_quad_points(C(), a, int(q.size()), q.data()); });
            ortak(a, st, true, false);
            icerik(a, newText);
            konuAyarla(a, QStringLiteral("Metni Değiştir"));
        });
        caretOlustur(p, QPointF(son.right(), son.bottom()), newText, st, cizik);
        return cizik;
    });
}

int addFileAttachment(Document &doc, int page, QPointF pos, const QString &filePath, const AnnotStyle &st)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        throw MuError("Dosya okunamadı.");
    const QByteArray veri = f.readAll();
    const QString ad = QFileInfo(filePath).fileName();
    const QByteArray adB = utf8(ad);
    const int64_t degisti = QFileInfo(filePath).lastModified().toSecsSinceEpoch();
    return tekIslem(doc, page, "Dosya eki", [&](pdf_page *p) {
        return olustur(p, PDF_ANNOT_FILE_ATTACHMENT, [&](pdf_annot *a) {
            const fz_rect r = fz_make_rect(float(pos.x()), float(pos.y()), float(pos.x() + 18), float(pos.y() + 22));
            fz_buffer *buf = nullptr;
            pdf_obj *fs = nullptr;
            try {
                muCall([&] {
                    fz_context *c = C();
                    pdf_set_annot_rect(c, a, r);
                    buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(veri.constData()),
                                                         size_t(veri.size()));
                    fs = pdf_add_embedded_file(c, p->doc, adB.constData(), nullptr, buf, degisti, degisti, 1);
                    // MuPDF 1.26.10: pdf_add_embedded_file başarılı olduğunda açtığı işlemi kapatmıyor
                    pdf_end_operation(c, p->doc);
                    pdf_set_annot_filespec(c, a, fs);
                    pdf_set_annot_icon_name(c, a, "PushPin");
                });
            } catch (...) {
                pdf_drop_obj(C(), fs);
                fz_drop_buffer(C(), buf);
                throw;
            }
            pdf_drop_obj(C(), fs);
            fz_drop_buffer(C(), buf);
            ortak(a, st, true, false);
            icerik(a, ad);
        });
    });
}

// ================================================================ değiştirme

void transform(Document &doc, int page, int id, QRectF oldBox, QRectF newBox)
{
    if (oldBox.width() <= 0 || oldBox.height() <= 0)
        return;
    const double sx = newBox.width() / oldBox.width();
    const double sy = newBox.height() / oldBox.height();
    auto m = [&](fz_point p) {
        return fz_make_point(float(newBox.left() + (p.x - oldBox.left()) * sx),
                             float(newBox.top() + (p.y - oldBox.top()) * sy));
    };
    const bool tasima = qFuzzyCompare(sx, 1.0) && qFuzzyCompare(sy, 1.0);
    doc.edit(tasima ? "Açıklamayı taşı" : "Açıklamayı boyutlandır", [&] {
        Sayfa s(doc, page);
        pdf_annot *a = bulZorunlu(s.p, id);
        int dortgen = 0, kose = 0, cizgi = 0, murekkep = 0, cagri = 0, kutu = 0;
        enum pdf_annot_type t = PDF_ANNOT_UNKNOWN;
        muCall([&] {
            fz_context *c = C();
            t = pdf_annot_type(c, a);
            dortgen = pdf_annot_has_quad_points(c, a);
            kose = pdf_annot_has_vertices(c, a);
            cizgi = pdf_annot_has_line(c, a);
            murekkep = pdf_annot_has_ink_list(c, a);
            cagri = pdf_annot_has_callout(c, a);
            kutu = pdf_annot_has_rect(c, a);
        });
        if (dortgen) {
            int n = 0;
            muCall([&] { n = pdf_annot_quad_point_count(C(), a); });
            std::vector<fz_quad> q(size_t(qMax(n, 0)));
            muCall([&] {
                for (int k = 0; k < n; ++k) {
                    fz_quad x = pdf_annot_quad_point(C(), a, k);
                    q[size_t(k)] = fz_make_quad(m(x.ul).x, m(x.ul).y, m(x.ur).x, m(x.ur).y, m(x.ll).x, m(x.ll).y,
                                                m(x.lr).x, m(x.lr).y);
                }
                pdf_set_annot_quad_points(C(), a, n, q.data());
            });
        }
        if (kose) {
            int n = 0;
            muCall([&] { n = pdf_annot_vertex_count(C(), a); });
            std::vector<fz_point> v(size_t(qMax(n, 0)));
            muCall([&] {
                for (int k = 0; k < n; ++k)
                    v[size_t(k)] = m(pdf_annot_vertex(C(), a, k));
                pdf_set_annot_vertices(C(), a, n, v.data());
            });
        }
        if (cizgi) {
            muCall([&] {
                fz_point p1, p2;
                pdf_annot_line(C(), a, &p1, &p2);
                pdf_set_annot_line(C(), a, m(p1), m(p2));
            });
        }
        if (murekkep) {
            int sn = 0;
            muCall([&] { sn = pdf_annot_ink_list_count(C(), a); });
            std::vector<int> say(size_t(qMax(sn, 0)));
            muCall([&] { for (int k = 0; k < sn; ++k) say[size_t(k)] = pdf_annot_ink_list_stroke_count(C(), a, k); });
            std::vector<fz_point> v;
            for (int k = 0; k < sn; ++k) {
                const size_t bas = v.size();
                v.resize(bas + size_t(say[size_t(k)]));
                muCall([&] {
                    for (int j = 0; j < say[size_t(k)]; ++j)
                        v[bas + size_t(j)] = m(pdf_annot_ink_list_stroke_vertex(C(), a, k, j));
                });
            }
            muCall([&] { pdf_set_annot_ink_list(C(), a, sn, say.data(), v.data()); });
        }
        if (cagri) {
            muCall([&] {
                fz_point cl[3];
                int n = 0;
                pdf_annot_callout_line(C(), a, cl, &n);
                if (n > 0) {
                    for (int k = 0; k < n; ++k)
                        cl[k] = m(cl[k]);
                    pdf_set_annot_callout_line(C(), a, cl, n);
                }
            });
        }
        if (kutu && !dortgen && !kose && !cizgi && !murekkep) {
            muCall([&] {
                fz_rect r = pdf_annot_rect(C(), a);
                fz_point p0 = m(fz_make_point(r.x0, r.y0)), p1 = m(fz_make_point(r.x1, r.y1));
                if (t == PDF_ANNOT_TEXT || t == PDF_ANNOT_FILE_ATTACHMENT || t == PDF_ANNOT_CARET || t == PDF_ANNOT_SOUND) {
                    // simge türleri: yalnızca taşınır
                    p1 = fz_make_point(p0.x + (r.x1 - r.x0), p0.y + (r.y1 - r.y0));
                }
                pdf_set_annot_rect(C(), a, fz_make_rect(fz_min(p0.x, p1.x), fz_min(p0.y, p1.y), fz_max(p0.x, p1.x),
                                                         fz_max(p0.y, p1.y)));
            });
        }
        muCall([&] {
            pdf_set_annot_modification_date(C(), a, int64_t(time(nullptr)));
            pdf_update_annot(C(), a);
        });
    });
}

void setProperties(Document &doc, int page, int id, const AnnotInfo &pr)
{
    doc.edit("Açıklama özellikleri", [&] {
        Sayfa s(doc, page);
        pdf_annot *a = bulZorunlu(s.p, id);
        const QByteArray icerikB = utf8(pr.contents), yazarB = utf8(pr.author), konuB = utf8(pr.subject);
        const QColor rc = pr.color;
        float v[3] = {float(rc.redF()), float(rc.greenF()), float(rc.blueF())};
        const bool renkVar = rc.isValid();
        const float op = float(qBound(0.05, pr.opacity, 1.0));
        const float w = float(pr.width);
        const float boyut = float(pr.fontSize);
        muCall([&] {
            fz_context *c = C();
            pdf_set_annot_contents(c, a, icerikB.constData());
            pdf_set_annot_author(c, a, yazarB.constData());
            pdf_dict_puts_drop(c, pdf_annot_obj(c, a), "Subj", pdf_new_text_string(c, konuB.constData()));
            pdf_set_annot_opacity(c, a, op);
            if (pdf_annot_has_border(c, a))
                pdf_set_annot_border_width(c, a, w);
            if (pdf_annot_type(c, a) == PDF_ANNOT_FREE_TEXT) {
                const char *font = nullptr;
                float eskiBoyut = 12, eski[4];
                int n = 0;
                pdf_annot_default_appearance(c, a, &font, &eskiBoyut, &n, eski);
                pdf_set_annot_default_appearance(c, a, font ? font : "Helv", boyut > 0 ? boyut : eskiBoyut,
                                                 renkVar ? 3 : n, renkVar ? v : eski);
            } else if (renkVar) {
                pdf_set_annot_color(c, a, 3, v);
            }
            pdf_set_annot_modification_date(c, a, int64_t(time(nullptr)));
        });
        if (pr.hasFill)
            renk(a, pr.fill, true);
        muCall([&] { pdf_update_annot(C(), a); });
    });
}

void remove(Document &doc, int page, int id) { removeMany(doc, page, {id}); }

void removeMany(Document &doc, int page, const QList<int> &ids)
{
    if (ids.isEmpty())
        return;
    doc.edit(ids.size() == 1 ? "Açıklamayı sil" : "Açıklamaları sil", [&] {
        Sayfa s(doc, page);
        for (int id : ids)
            if (pdf_annot *a = bul(s.p, id))
                muCall([&] { pdf_delete_annot(C(), s.p, a); });
    });
}

int removeAll(Document &doc)
{
    int adet = 0;
    doc.edit("Tüm yorumları sil", [&] {
        const int n = doc.pageCount();
        for (int i = 0; i < n; ++i) {
            Sayfa s(doc, i);
            for (pdf_annot *a : sayfaAciklamalari(s.p)) {
                muCall([&] { pdf_delete_annot(C(), s.p, a); });
                ++adet;
            }
        }
    });
    return adet;
}

void flatten(Document &doc)
{
    doc.edit("Yorumları düzleştir", [&] { muCall([&] { pdf_bake_document(C(), doc.pdf(), 1, 0); }); });
}

QByteArray attachmentData(const Document &doc, int page, int id, QString *fileName)
{
    Sayfa s(doc, page);
    pdf_annot *a = bulZorunlu(s.p, id);
    fz_buffer *buf = nullptr;
    const char *ad = nullptr;
    pdf_filespec_params fsp{};
    muCall([&] {
        pdf_obj *fs = pdf_annot_filespec(C(), a);
        if (!fs || !pdf_is_embedded_file(C(), fs))
            fz_throw(C(), FZ_ERROR_ARGUMENT, "Bu açıklamada gömülü dosya yok.");
        pdf_get_filespec_params(C(), fs, &fsp);
        ad = fsp.filename;
        buf = pdf_load_embedded_file_contents(C(), fs);
    });
    unsigned char *veri = nullptr;
    const size_t uz = fz_buffer_storage(C(), buf, &veri);
    QByteArray sonuc(reinterpret_cast<const char *>(veri), qsizetype(uz));
    if (fileName)
        *fileName = QString::fromUtf8(ad ? ad : "ek");
    fz_drop_buffer(C(), buf);
    return sonuc;
}

// ================================================================ bağlantılar

void addLink(Document &doc, int page, QRectF box, const QString &target)
{
    const QByteArray uri = utf8(target);
    doc.edit("Bağlantı ekle", [&] {
        Sayfa s(doc, page);
        const fz_rect r = fr(box);
        fz_link *l = nullptr;
        muCall([&] { l = pdf_create_link(C(), s.p, r, uri.constData()); });
        fz_drop_link(C(), l);
    });
}

namespace {
// Koşulu sağlayan bağlantıları siler; silinen sayısını döndürür. (İşlem içinde çağrılır.)
template <class F>
int baglantiSil(pdf_page *p, F &&kosul)
{
    fz_link *liste = nullptr;
    muCall([&] { liste = fz_load_links(C(), &p->super); });
    QList<fz_link *> silinecek;
    for (fz_link *l = liste; l; l = l->next)
        if (kosul(l))
            silinecek.append(l);
    for (fz_link *l : silinecek)
        muCall([&] { pdf_delete_link(C(), p, l); });
    fz_drop_link(C(), liste);
    return int(silinecek.size());
}
} // namespace

bool removeLinkAt(Document &doc, int page, QPointF pos)
{
    int n = 0;
    doc.edit("Bağlantıyı sil", [&] {
        Sayfa s(doc, page);
        bool bulundu = false;
        n = baglantiSil(s.p, [&](fz_link *l) {
            if (bulundu || !qr(l->rect).contains(pos))
                return false;
            bulundu = true;
            return true;
        });
    });
    return n > 0;
}

int removeWebLinks(Document &doc)
{
    int n = 0;
    doc.edit("Web bağlantılarını kaldır", [&] {
        const int sayfa = doc.pageCount();
        for (int i = 0; i < sayfa; ++i) {
            Sayfa s(doc, i);
            n += baglantiSil(s.p, [&](fz_link *l) { return l->uri && fz_is_external_link(C(), l->uri); });
        }
    });
    return n;
}

int autoLinkUrls(Document &doc)
{
    static const QRegularExpression re(
        QStringLiteral(R"((?:https?://|www\.)[^\s<>"'()\[\]]+[^\s<>"'()\[\].,;:!?]|[\w.+-]+@[\w-]+(?:\.[\w-]+)+)"),
        QRegularExpression::CaseInsensitiveOption);
    int adet = 0;
    const int n = doc.pageCount();
    // Önce bul, sonra tek işlemde ekle
    struct Yeni { int page; QRectF r; QString uri; };
    QList<Yeni> eklenecek;
    for (int i = 0; i < n; ++i) {
        const QString metin = doc.pageText(i);
        QList<QRectF> mevcut;
        for (const LinkInfo &l : doc.links(i))
            mevcut.append(l.rect);
        QSet<QString> gorulen;
        auto it = re.globalMatch(metin);
        while (it.hasNext()) {
            const QString m = it.next().captured(0);
            if (gorulen.contains(m))
                continue;
            gorulen.insert(m);
            QString uri = m;
            if (m.contains(QLatin1Char('@')) && !m.contains(QLatin1String("://")))
                uri = QStringLiteral("mailto:") + m;
            else if (m.startsWith(QLatin1String("www."), Qt::CaseInsensitive))
                uri = QStringLiteral("https://") + m;
            for (const QRectF &r : doc.search(i, m)) {
                bool cakisma = false;
                for (const QRectF &x : mevcut)
                    if (x.intersects(r)) { cakisma = true; break; }
                if (!cakisma) {
                    eklenecek.append({i, r, uri});
                    mevcut.append(r);
                }
            }
        }
    }
    if (eklenecek.isEmpty())
        return 0;
    doc.edit("URL'lere bağlantı ekle", [&] {
        int sonSayfa = -1;
        std::unique_ptr<Sayfa> s;
        for (const Yeni &y : eklenecek) {
            if (y.page != sonSayfa) {
                s = std::make_unique<Sayfa>(doc, y.page);
                sonSayfa = y.page;
            }
            const QByteArray u = utf8(y.uri);
            const fz_rect r = fr(y.r);
            fz_link *l = nullptr;
            muCall([&] { l = pdf_create_link(C(), s->p, r, u.constData()); });
            fz_drop_link(C(), l);
            ++adet;
        }
    });
    return adet;
}

// ================================================================ XFDF

namespace {
QString renkHex(const QColor &c) { return c.isValid() ? c.name(QColor::HexRgb).toUpper() : QString(); }
QString sayi(double v) { return QString::number(v, 'f', 2); }
QString nokta(fz_point p) { return sayi(p.x) + QLatin1Char(',') + sayi(p.y); }

QString xfdfTarih(const QDateTime &t)
{
    return QStringLiteral("D:") + t.toUTC().toString(QStringLiteral("yyyyMMddHHmmss")) + QStringLiteral("Z");
}

QDateTime xfdfTarihOku(QString s)
{
    if (s.startsWith(QLatin1String("D:")))
        s = s.mid(2);
    QDateTime t = QDateTime::fromString(s.left(14), QStringLiteral("yyyyMMddHHmmss"));
    t.setTimeZone(QTimeZone::UTC);
    return t;
}

QList<fz_point> noktaListesi(const QString &s)
{
    // "x,y;x,y" ya da "x,y,x,y" biçimlerini kabul eder
    QList<fz_point> l;
    QString t = s;
    t.replace(QLatin1Char(';'), QLatin1Char(','));
    const QStringList p = t.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (int i = 0; i + 1 < p.size(); i += 2)
        l.append(fz_make_point(p[i].trimmed().toFloat(), p[i + 1].trimmed().toFloat()));
    return l;
}

const QHash<QString, QString> &xfdfAdlari()
{
    static const QHash<QString, QString> m = {
        {QStringLiteral("Text"), QStringLiteral("text")},           {QStringLiteral("FreeText"), QStringLiteral("freetext")},
        {QStringLiteral("Line"), QStringLiteral("line")},           {QStringLiteral("Square"), QStringLiteral("square")},
        {QStringLiteral("Circle"), QStringLiteral("circle")},       {QStringLiteral("Polygon"), QStringLiteral("polygon")},
        {QStringLiteral("PolyLine"), QStringLiteral("polyline")},   {QStringLiteral("Highlight"), QStringLiteral("highlight")},
        {QStringLiteral("Underline"), QStringLiteral("underline")}, {QStringLiteral("Squiggly"), QStringLiteral("squiggly")},
        {QStringLiteral("StrikeOut"), QStringLiteral("strikeout")}, {QStringLiteral("Caret"), QStringLiteral("caret")},
        {QStringLiteral("Ink"), QStringLiteral("ink")},             {QStringLiteral("Stamp"), QStringLiteral("stamp")},
    };
    return m;
}
} // namespace

QByteArray exportXfdf(const Document &doc, const QString &pdfFileName)
{
    QByteArray cikti;
    QXmlStreamWriter w(&cikti);
    w.setAutoFormatting(true);
    w.writeStartDocument();
    w.writeStartElement(QStringLiteral("xfdf"));
    w.writeDefaultNamespace(QStringLiteral("http://ns.adobe.com/xfdf/"));
    w.writeAttribute(QStringLiteral("xml:space"), QStringLiteral("preserve"));
    if (!pdfFileName.isEmpty()) {
        w.writeStartElement(QStringLiteral("f"));
        w.writeAttribute(QStringLiteral("href"), pdfFileName);
        w.writeEndElement();
    }
    w.writeStartElement(QStringLiteral("annots"));
    const int n = doc.isPdf() ? doc.pageCount() : 0;
    for (int i = 0; i < n; ++i) {
        Sayfa s(doc, i);
        const fz_matrix ters = fz_invert_matrix(sayfaDonusumu(s.p));
        auto T = [&](fz_point p) { return fz_transform_point(p, ters); };
        for (pdf_annot *a : sayfaAciklamalari(s.p)) {
            const AnnotInfo b = bilgi(a, i);
            const QString el = xfdfAdlari().value(b.subtype);
            if (el.isEmpty())
                continue;
            w.writeStartElement(el);
            w.writeAttribute(QStringLiteral("page"), QString::number(i));
            fz_rect pr;
            // /Rect zaten PDF kullanıcı uzayında
            muCall([&] { pr = pdf_dict_get_rect(C(), pdf_annot_obj(C(), a), PDF_NAME(Rect)); });
            w.writeAttribute(QStringLiteral("rect"), sayi(pr.x0) + QLatin1Char(',') + sayi(pr.y0) + QLatin1Char(',') +
                                                         sayi(pr.x1) + QLatin1Char(',') + sayi(pr.y1));
            w.writeAttribute(QStringLiteral("name"), QStringLiteral("pa-%1-%2").arg(i).arg(b.id));
            if (b.color.isValid())
                w.writeAttribute(QStringLiteral("color"), renkHex(b.color));
            if (b.hasFill && b.fill.isValid())
                w.writeAttribute(QStringLiteral("interior-color"), renkHex(b.fill));
            if (b.opacity < 0.999)
                w.writeAttribute(QStringLiteral("opacity"), QString::number(b.opacity, 'f', 3));
            if (b.hasWidth)
                w.writeAttribute(QStringLiteral("width"), sayi(b.width));
            if (!b.author.isEmpty())
                w.writeAttribute(QStringLiteral("title"), b.author);
            if (!b.subject.isEmpty())
                w.writeAttribute(QStringLiteral("subject"), b.subject);
            if (b.modified.isValid())
                w.writeAttribute(QStringLiteral("date"), xfdfTarih(b.modified));
            if (!b.icon.isEmpty() && (b.subtype == QLatin1String("Text") || b.subtype == QLatin1String("Stamp")))
                w.writeAttribute(QStringLiteral("icon"), b.icon);
            if (!b.intent.isEmpty())
                w.writeAttribute(QStringLiteral("intent"), b.intent);

            int dortgen = 0, kose = 0, cizgi = 0, murekkep = 0;
            muCall([&] {
                dortgen = pdf_annot_has_quad_points(C(), a);
                kose = pdf_annot_has_vertices(C(), a);
                cizgi = pdf_annot_has_line(C(), a);
                murekkep = pdf_annot_has_ink_list(C(), a);
            });
            if (dortgen) {
                int qn = 0;
                muCall([&] { qn = pdf_annot_quad_point_count(C(), a); });
                QStringList k;
                for (int q = 0; q < qn; ++q) {
                    fz_quad x;
                    muCall([&] { x = pdf_annot_quad_point(C(), a, q); });
                    k << nokta(T(x.ul)) << nokta(T(x.ur)) << nokta(T(x.ll)) << nokta(T(x.lr));
                }
                w.writeAttribute(QStringLiteral("coords"), k.join(QLatin1Char(',')));
            }
            if (cizgi) {
                fz_point p1, p2;
                enum pdf_line_ending bas = PDF_ANNOT_LE_NONE, son = PDF_ANNOT_LE_NONE;
                muCall([&] {
                    pdf_annot_line(C(), a, &p1, &p2);
                    pdf_annot_line_ending_styles(C(), a, &bas, &son);
                });
                w.writeAttribute(QStringLiteral("start"), nokta(T(p1)));
                w.writeAttribute(QStringLiteral("end"), nokta(T(p2)));
                const char *bs = nullptr, *ss = nullptr;
                muCall([&] {
                    bs = pdf_to_name(C(), pdf_name_from_line_ending(C(), bas));
                    ss = pdf_to_name(C(), pdf_name_from_line_ending(C(), son));
                });
                w.writeAttribute(QStringLiteral("head"), QString::fromLatin1(bs));
                w.writeAttribute(QStringLiteral("tail"), QString::fromLatin1(ss));
                int baslik = 0;
                muCall([&] { baslik = pdf_annot_line_caption(C(), a); });
                if (baslik)
                    w.writeAttribute(QStringLiteral("caption"), QStringLiteral("yes"));
            }
            if (b.subtype == QLatin1String("FreeText"))
                w.writeTextElement(QStringLiteral("defaultappearance"),
                                   QStringLiteral("/Helv %1 Tf %2 %3 %4 rg")
                                       .arg(b.fontSize > 0 ? b.fontSize : 12)
                                       .arg(b.color.redF(), 0, 'f', 3)
                                       .arg(b.color.greenF(), 0, 'f', 3)
                                       .arg(b.color.blueF(), 0, 'f', 3));
            if (kose) {
                int vn = 0;
                muCall([&] { vn = pdf_annot_vertex_count(C(), a); });
                QStringList k;
                for (int q = 0; q < vn; ++q) {
                    fz_point x;
                    muCall([&] { x = pdf_annot_vertex(C(), a, q); });
                    k << nokta(T(x));
                }
                w.writeTextElement(QStringLiteral("vertices"), k.join(QLatin1Char(';')));
            }
            if (murekkep) {
                int sn = 0;
                muCall([&] { sn = pdf_annot_ink_list_count(C(), a); });
                w.writeStartElement(QStringLiteral("inklist"));
                for (int st = 0; st < sn; ++st) {
                    int vn = 0;
                    muCall([&] { vn = pdf_annot_ink_list_stroke_count(C(), a, st); });
                    QStringList k;
                    for (int q = 0; q < vn; ++q) {
                        fz_point x;
                        muCall([&] { x = pdf_annot_ink_list_stroke_vertex(C(), a, st, q); });
                        k << nokta(T(x));
                    }
                    w.writeTextElement(QStringLiteral("gesture"), k.join(QLatin1Char(';')));
                }
                w.writeEndElement();
            }
            if (b.subtype == QLatin1String("Stamp")) {
                // Resimli damgalar: görünümü saydam PNG olarak taşı (diğer programlar bu öğeyi yok sayar)
                fz_pixmap *pix = nullptr;
                fz_buffer *png = nullptr;
                try {
                    muCall([&] {
                        if (pdf_annot_stamp_image_obj(C(), a)) {
                            pix = pdf_new_pixmap_from_annot(C(), a, fz_scale(3, 3), fz_device_rgb(C()), nullptr, 1);
                            png = fz_new_buffer_from_pixmap_as_png(C(), pix, fz_default_color_params);
                        }
                    });
                } catch (const MuError &) {
                }
                if (png) {
                    unsigned char *veri = nullptr;
                    const size_t uz = fz_buffer_storage(C(), png, &veri);
                    w.writeTextElement(QStringLiteral("imagedata"),
                                       QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(veri), qsizetype(uz)).toBase64()));
                }
                fz_drop_buffer(C(), png);
                fz_drop_pixmap(C(), pix);
            }
            if (!b.contents.isEmpty())
                w.writeTextElement(QStringLiteral("contents"), b.contents);
            w.writeEndElement();
        }
    }
    w.writeEndElement();   // annots
    w.writeEndElement();   // xfdf
    w.writeEndDocument();
    return cikti;
}

int importXfdf(Document &doc, const QByteArray &xfdf)
{
    struct Kayit {
        QString tur;
        QXmlStreamAttributes oz;
        QString contents, vertices, da;
        QByteArray image;
        QStringList gestures;
    };
    QList<Kayit> kayitlar;
    QXmlStreamReader r(xfdf);
    bool annots = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement() && r.name() == QLatin1String("annots")) {
            annots = true;
            continue;
        }
        if (r.isEndElement() && r.name() == QLatin1String("annots"))
            annots = false;
        if (!annots || !r.isStartElement())
            continue;
        Kayit k;
        k.tur = r.name().toString().toLower();
        k.oz = r.attributes();
        const QString el = r.name().toString();
        while (!r.atEnd()) {
            r.readNext();
            if (r.isEndElement() && r.name() == el)
                break;
            if (!r.isStartElement())
                continue;
            const QString alt = r.name().toString().toLower();
            if (alt == QLatin1String("contents"))
                k.contents = r.readElementText(QXmlStreamReader::IncludeChildElements);
            else if (alt == QLatin1String("contents-richtext"))
                r.skipCurrentElement();
            else if (alt == QLatin1String("vertices"))
                k.vertices = r.readElementText();
            else if (alt == QLatin1String("gesture"))
                k.gestures.append(r.readElementText());
            else if (alt == QLatin1String("defaultappearance"))
                k.da = r.readElementText();
            else if (alt == QLatin1String("imagedata"))
                k.image = QByteArray::fromBase64(r.readElementText().toLatin1());
        }
        kayitlar.append(k);
    }
    if (r.hasError())
        throw MuError(("XFDF dosyası okunamadı: " + r.errorString().toStdString()));

    static const QHash<QString, enum pdf_annot_type> turler = {
        {QStringLiteral("text"), PDF_ANNOT_TEXT},           {QStringLiteral("freetext"), PDF_ANNOT_FREE_TEXT},
        {QStringLiteral("line"), PDF_ANNOT_LINE},           {QStringLiteral("square"), PDF_ANNOT_SQUARE},
        {QStringLiteral("circle"), PDF_ANNOT_CIRCLE},       {QStringLiteral("polygon"), PDF_ANNOT_POLYGON},
        {QStringLiteral("polyline"), PDF_ANNOT_POLY_LINE},  {QStringLiteral("highlight"), PDF_ANNOT_HIGHLIGHT},
        {QStringLiteral("underline"), PDF_ANNOT_UNDERLINE}, {QStringLiteral("squiggly"), PDF_ANNOT_SQUIGGLY},
        {QStringLiteral("strikeout"), PDF_ANNOT_STRIKE_OUT}, {QStringLiteral("caret"), PDF_ANNOT_CARET},
        {QStringLiteral("ink"), PDF_ANNOT_INK},             {QStringLiteral("stamp"), PDF_ANNOT_STAMP},
    };
    int adet = 0;
    const int sayfaSayisi = doc.pageCount();
    doc.edit("Yorumları içe aktar", [&] {
        for (const Kayit &k : kayitlar) {
            if (!turler.contains(k.tur))
                continue;
            const int page = k.oz.value(QStringLiteral("page")).toInt();
            if (page < 0 || page >= sayfaSayisi)
                continue;
            Sayfa s(doc, page);
            const fz_matrix ctm = sayfaDonusumu(s.p);
            auto T = [&](fz_point p) { return fz_transform_point(p, ctm); };
            const QList<fz_point> rp = noktaListesi(k.oz.value(QStringLiteral("rect")).toString());
            fz_rect rect = fz_empty_rect;
            if (rp.size() == 2)
                rect = fz_transform_rect(fz_make_rect(rp[0].x, rp[0].y, rp[1].x, rp[1].y), ctm);
            AnnotStyle st;
            st.color = QColor(k.oz.value(QStringLiteral("color")).toString());
            st.fill = QColor(k.oz.value(QStringLiteral("interior-color")).toString());
            st.opacity = k.oz.hasAttribute(QStringLiteral("opacity")) ? k.oz.value(QStringLiteral("opacity")).toDouble() : 1.0;
            st.width = k.oz.hasAttribute(QStringLiteral("width")) ? k.oz.value(QStringLiteral("width")).toDouble() : 1.0;
            st.author = k.oz.value(QStringLiteral("title")).toString();
            const QString konu = k.oz.value(QStringLiteral("subject")).toString();
            const QByteArray ikon = k.oz.value(QStringLiteral("icon")).toLatin1();
            const QByteArray niyet = k.oz.value(QStringLiteral("intent")).toLatin1();
            const QDateTime tarih = xfdfTarihOku(k.oz.value(QStringLiteral("date")).toString());
            const enum pdf_annot_type tur = turler.value(k.tur);

            olustur(s.p, tur, [&](pdf_annot *a) {
                fz_context *c = C();
                switch (tur) {
                case PDF_ANNOT_HIGHLIGHT: case PDF_ANNOT_UNDERLINE: case PDF_ANNOT_SQUIGGLY: case PDF_ANNOT_STRIKE_OUT: {
                    const QList<fz_point> kp = noktaListesi(k.oz.value(QStringLiteral("coords")).toString());
                    std::vector<fz_quad> q;
                    for (int i = 0; i + 3 < kp.size(); i += 4)
                        q.push_back(fz_make_quad(T(kp[i]).x, T(kp[i]).y, T(kp[i + 1]).x, T(kp[i + 1]).y,
                                                 T(kp[i + 2]).x, T(kp[i + 2]).y, T(kp[i + 3]).x, T(kp[i + 3]).y));
                    if (q.empty())
                        q.push_back(fz_quad_from_rect(rect));
                    muCall([&] { pdf_set_annot_quad_points(c, a, int(q.size()), q.data()); });
                    break;
                }
                case PDF_ANNOT_LINE: {
                    const QList<fz_point> b1 = noktaListesi(k.oz.value(QStringLiteral("start")).toString());
                    const QList<fz_point> b2 = noktaListesi(k.oz.value(QStringLiteral("end")).toString());
                    if (b1.isEmpty() || b2.isEmpty())
                        throw MuError("Çizgi koordinatları eksik.");
                    const fz_point p1 = T(b1[0]), p2 = T(b2[0]);
                    const QByteArray bas = k.oz.value(QStringLiteral("head")).toLatin1();
                    const QByteArray son = k.oz.value(QStringLiteral("tail")).toLatin1();
                    muCall([&] {
                        pdf_set_annot_line(c, a, p1, p2);
                        pdf_set_annot_line_ending_styles(c, a, pdf_line_ending_from_string(c, bas.constData()),
                                                         pdf_line_ending_from_string(c, son.constData()));
                    });
                    if (k.oz.value(QStringLiteral("caption")) == QLatin1String("yes"))
                        muCall([&] { pdf_set_annot_line_caption(c, a, 1); });
                    break;
                }
                case PDF_ANNOT_POLYGON: case PDF_ANNOT_POLY_LINE: {
                    std::vector<fz_point> v;
                    for (fz_point p : noktaListesi(k.vertices))
                        v.push_back(T(p));
                    muCall([&] { pdf_set_annot_vertices(c, a, int(v.size()), v.data()); });
                    break;
                }
                case PDF_ANNOT_INK: {
                    std::vector<int> say;
                    std::vector<fz_point> v;
                    for (const QString &g : k.gestures) {
                        const QList<fz_point> l = noktaListesi(g);
                        if (l.isEmpty())
                            continue;
                        say.push_back(int(l.size()));
                        for (fz_point p : l)
                            v.push_back(T(p));
                    }
                    muCall([&] { pdf_set_annot_ink_list(c, a, int(say.size()), say.data(), v.data()); });
                    break;
                }
                case PDF_ANNOT_FREE_TEXT: {
                    float boyut = 12;
                    static const QRegularExpression tf(QStringLiteral(R"(([\d.]+)\s+Tf)"));
                    const auto m = tf.match(k.da);
                    if (m.hasMatch())
                        boyut = m.captured(1).toFloat();
                    const QColor rc = st.color.isValid() ? st.color : QColor(Qt::black);
                    float v[3] = {float(rc.redF()), float(rc.greenF()), float(rc.blueF())};
                    muCall([&] {
                        pdf_set_annot_rect(c, a, rect);
                        pdf_set_annot_default_appearance(c, a, "Helv", boyut, 3, v);
                    });
                    st.color = QColor();   // FreeText rengini DA belirler
                    break;
                }
                case PDF_ANNOT_STAMP:
                    muCall([&] { pdf_set_annot_rect(c, a, rect); });
                    if (!k.image.isEmpty()) {
                        fz_buffer *buf = nullptr;
                        fz_image *img = nullptr;
                        try {
                            muCall([&] {
                                buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(k.image.constData()),
                                                                     size_t(k.image.size()));
                                img = fz_new_image_from_buffer(c, buf);
                                pdf_set_annot_stamp_image(c, a, img);
                            });
                        } catch (...) {
                            fz_drop_image(c, img);
                            fz_drop_buffer(c, buf);
                            throw;
                        }
                        fz_drop_image(c, img);
                        fz_drop_buffer(c, buf);
                    } else if (ikon.size()) {
                        muCall([&] { pdf_set_annot_icon_name(c, a, ikon.constData()); });
                    }
                    break;
                default:
                    muCall([&] { pdf_set_annot_rect(c, a, rect); });
                    if (ikon.size())
                        muCall([&] { pdf_set_annot_icon_name(c, a, ikon.constData()); });
                    break;
                }
                if (niyet.size()) {
                    const bool destekli = tur == PDF_ANNOT_FREE_TEXT || tur == PDF_ANNOT_LINE || tur == PDF_ANNOT_POLYGON ||
                                          tur == PDF_ANNOT_POLY_LINE || tur == PDF_ANNOT_STAMP;
                    muCall([&] {
                        if (destekli)
                            pdf_set_annot_intent(c, a, pdf_intent_from_string(c, niyet.constData()));
                        else
                            pdf_dict_put_name(c, pdf_annot_obj(c, a), PDF_NAME(IT), niyet.constData());
                    });
                }
                ortak(a, st, st.color.isValid(), k.oz.hasAttribute(QStringLiteral("width")));
                if (st.fill.isValid())
                    muCall([&] {
                        if (pdf_annot_has_interior_color(c, a)) {
                            float v[3] = {float(st.fill.redF()), float(st.fill.greenF()), float(st.fill.blueF())};
                            pdf_set_annot_interior_color(c, a, 3, v);
                        }
                    });
                if (!k.contents.isEmpty())
                    icerik(a, k.contents);
                if (!konu.isEmpty())
                    konuAyarla(a, konu);
                if (tarih.isValid()) {
                    const int64_t sn = tarih.toSecsSinceEpoch();
                    muCall([&] { pdf_set_annot_modification_date(c, a, sn); });
                }
            });
            ++adet;
        }
    });
    return adet;
}

} // namespace annots
} // namespace pa

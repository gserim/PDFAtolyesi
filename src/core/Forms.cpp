#include "core/Forms.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cstring>

#include "core/Document.h"

namespace pa::forms {

QString typeName(FieldType t)
{
    switch (t) {
    case FieldType::Text: return QStringLiteral("Metin");
    case FieldType::PushButton: return QStringLiteral("Düğme");
    case FieldType::CheckBox: return QStringLiteral("Onay Kutusu");
    case FieldType::Radio: return QStringLiteral("Radyo Düğmesi");
    case FieldType::ListBox: return QStringLiteral("Liste");
    case FieldType::ComboBox: return QStringLiteral("Açılır Liste");
    case FieldType::Signature: return QStringLiteral("İmza");
    case FieldType::Date: return QStringLiteral("Tarih");
    default: return QStringLiteral("Bilinmeyen");
    }
}

namespace {

inline fz_context *C() { return ctx(); }
inline fz_rect fr(const QRectF &r) { return fz_make_rect(float(r.left()), float(r.top()), float(r.right()), float(r.bottom())); }
inline QRectF qr(const fz_rect &r) { return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)); }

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

QList<pdf_annot *> alanlar(pdf_page *p)
{
    QList<pdf_annot *> l;
    muCall([&] {
        for (pdf_annot *w = pdf_first_widget(C(), p); w; w = pdf_next_widget(C(), w))
            l.append(w);
    });
    return l;
}

pdf_annot *bul(pdf_page *p, int id)
{
    for (pdf_annot *w : alanlar(p)) {
        int n = 0;
        muCall([&] { n = pdf_to_num(C(), pdf_annot_obj(C(), w)); });
        if (n == id)
            return w;
    }
    throw MuError("Form alanı bulunamadı.");
}

// Değerini, adını ve türünü taşıyan alan sözlüğü (radyo düğmelerinde üst alan)
pdf_obj *alanSozlugu(pdf_obj *w)
{
    pdf_obj *s = w;
    muCall([&] {
        while (!pdf_dict_get(C(), s, PDF_NAME(T)) && pdf_dict_get(C(), s, PDF_NAME(Parent)))
            s = pdf_dict_get(C(), s, PDF_NAME(Parent));
    });
    return s;
}

pdf_obj *renkDizisi(pdf_document *doc, const QColor &c)
{
    pdf_obj *a = pdf_new_array(C(), doc, 3);
    pdf_array_push_real(C(), a, c.redF());
    pdf_array_push_real(C(), a, c.greenF());
    pdf_array_push_real(C(), a, c.blueF());
    return a;
}

QColor diziRengi(pdf_obj *a)
{
    const int n = pdf_array_len(C(), a);
    if (n == 1) {
        const float g = pdf_array_get_real(C(), a, 0);
        return QColor::fromRgbF(g, g, g);
    }
    if (n == 3)
        return QColor::fromRgbF(pdf_array_get_real(C(), a, 0), pdf_array_get_real(C(), a, 1), pdf_array_get_real(C(), a, 2));
    if (n == 4) {
        const float k = pdf_array_get_real(C(), a, 3);
        return QColor::fromRgbF((1 - pdf_array_get_real(C(), a, 0)) * (1 - k), (1 - pdf_array_get_real(C(), a, 1)) * (1 - k),
                                (1 - pdf_array_get_real(C(), a, 2)) * (1 - k));
    }
    return QColor();
}

QString tarihJs(const QString &bicim) { return bicim.toLower(); }   // Acrobat biçimi: dd.mm.yyyy

FieldInfo bilgi(pdf_annot *w, int page)
{
    FieldInfo f;
    f.page = page;
    fz_context *c = C();
    int tur = 0, bayrak = 0, uzunluk = 0, hiza = 0, bicim = 0, imzali = 0, secenekSay = 0;
    const char *deger = nullptr, *ipucu = nullptr, *varsayilan = nullptr, *acik = nullptr, *durum = nullptr, *yazi = nullptr;
    char *ad = nullptr;
    fz_rect r;
    float boyut = 0, renk[4] = {0, 0, 0, 0}, kalinlik = 1;
    int rn = 0;
    QColor kenar, dolgu;
    int num = 0;
    QStringList secenekler;
    QString tarih;
    muCall([&] {
        pdf_obj *o = pdf_annot_obj(c, w);
        num = pdf_to_num(c, o);
        tur = pdf_widget_type(c, w);
        ad = pdf_load_field_name(c, o);
        deger = pdf_field_value(c, o);
        bayrak = pdf_field_flags(c, o);
        ipucu = pdf_to_text_string(c, pdf_dict_get_inheritable(c, o, PDF_NAME(TU)));
        varsayilan = pdf_to_text_string(c, pdf_dict_get_inheritable(c, o, PDF_NAME(DV)));
        if (tur == PDF_WIDGET_TYPE_TEXT) {
            uzunluk = pdf_text_widget_max_len(c, w);
            bicim = pdf_text_widget_format(c, w);
        }
        hiza = pdf_dict_get_inheritable_int(c, o, PDF_NAME(Q));
        r = pdf_bound_annot(c, w);
        if (tur == PDF_WIDGET_TYPE_CHECKBOX || tur == PDF_WIDGET_TYPE_RADIOBUTTON) {
            acik = pdf_to_name(c, pdf_button_field_on_state(c, o));
            durum = pdf_to_name(c, pdf_dict_get(c, o, PDF_NAME(AS)));
        }
        if (tur == PDF_WIDGET_TYPE_SIGNATURE)
            imzali = pdf_widget_is_signed(c, w);
        if (tur == PDF_WIDGET_TYPE_LISTBOX || tur == PDF_WIDGET_TYPE_COMBOBOX)
            secenekSay = pdf_choice_field_option_count(c, o);
        pdf_obj *da = pdf_dict_get_inheritable(c, o, PDF_NAME(DA));
        if (da) {
            const char *font = nullptr;
            pdf_parse_default_appearance(c, pdf_to_text_string(c, da), &font, &boyut, &rn, renk);
        }
        pdf_obj *mk = pdf_dict_get(c, o, PDF_NAME(MK));
        yazi = pdf_to_text_string(c, pdf_dict_get(c, mk, PDF_NAME(CA)));
        pdf_obj *bs = pdf_dict_get(c, o, PDF_NAME(BS));
        if (pdf_is_dict(c, bs) && pdf_dict_get(c, bs, PDF_NAME(W)))
            kalinlik = pdf_dict_get_real(c, bs, PDF_NAME(W));
    });
    // Renkler ve seçenekler (Qt nesneleri muCall dışında oluşturulur)
    {
        pdf_obj *mk = nullptr, *bc = nullptr, *bg = nullptr;
        muCall([&] {
            mk = pdf_dict_get(c, pdf_annot_obj(c, w), PDF_NAME(MK));
            bc = pdf_dict_get(c, mk, PDF_NAME(BC));
            bg = pdf_dict_get(c, mk, PDF_NAME(BG));
        });
        kenar = diziRengi(bc);
        dolgu = diziRengi(bg);
    }
    for (int i = 0; i < secenekSay; ++i) {
        const char *s = nullptr;
        muCall([&] { s = pdf_choice_field_option(c, pdf_annot_obj(c, w), 0, i); });
        secenekler.append(QString::fromUtf8(s ? s : ""));
    }
    if (bicim == PDF_WIDGET_TX_FORMAT_DATE) {
        char *kod = nullptr;
        muCall([&] {
            pdf_obj *j = pdf_dict_getl(c, pdf_annot_obj(c, w), PDF_NAME(AA), PDF_NAME(F), PDF_NAME(JS), nullptr);
            if (j)
                kod = pdf_load_stream_or_string_as_utf8(c, j);
        });
        const QString k = QString::fromUtf8(kod ? kod : "");
        fz_free(c, kod);
        const int a = int(k.indexOf(QLatin1Char('"'))), b = int(k.indexOf(QLatin1Char('"'), a + 1));
        tarih = a >= 0 && b > a ? k.mid(a + 1, b - a - 1) : QStringLiteral("dd.mm.yyyy");
    }
    f.id = num;
    f.name = QString::fromUtf8(ad ? ad : "");
    fz_free(c, ad);
    switch (tur) {
    case PDF_WIDGET_TYPE_TEXT: f.type = bicim == PDF_WIDGET_TX_FORMAT_DATE ? FieldType::Date : FieldType::Text; break;
    case PDF_WIDGET_TYPE_BUTTON: f.type = FieldType::PushButton; break;
    case PDF_WIDGET_TYPE_CHECKBOX: f.type = FieldType::CheckBox; break;
    case PDF_WIDGET_TYPE_RADIOBUTTON: f.type = FieldType::Radio; break;
    case PDF_WIDGET_TYPE_LISTBOX: f.type = FieldType::ListBox; break;
    case PDF_WIDGET_TYPE_COMBOBOX: f.type = FieldType::ComboBox; break;
    case PDF_WIDGET_TYPE_SIGNATURE: f.type = FieldType::Signature; break;
    default: f.type = FieldType::Unknown; break;
    }
    f.value = QString::fromUtf8(deger ? deger : "");
    f.tooltip = QString::fromUtf8(ipucu ? ipucu : "");
    f.defaultValue = QString::fromUtf8(varsayilan ? varsayilan : "");
    f.rect = qr(r);
    f.readOnly = bayrak & PDF_FIELD_IS_READ_ONLY;
    f.required = bayrak & PDF_FIELD_IS_REQUIRED;
    f.multiline = bayrak & PDF_TX_FIELD_IS_MULTILINE;
    f.password = bayrak & PDF_TX_FIELD_IS_PASSWORD;
    f.comb = bayrak & PDF_TX_FIELD_IS_COMB;
    f.editable = bayrak & PDF_CH_FIELD_IS_EDIT;
    f.multiSelect = bayrak & PDF_CH_FIELD_IS_MULTI_SELECT;
    f.maxLength = uzunluk;
    f.alignment = hiza;
    f.options = secenekler;
    f.onState = QString::fromUtf8(acik ? acik : "");
    f.checked = durum && std::strcmp(durum, "Off") != 0;
    f.fontSize = boyut;
    f.textColor = rn == 3 ? QColor::fromRgbF(renk[0], renk[1], renk[2]) : rn == 1 ? QColor::fromRgbF(renk[0], renk[0], renk[0]) : QColor(Qt::black);
    f.borderColor = kenar;
    f.fillColor = dolgu;
    f.borderWidth = kalinlik;
    f.caption = QString::fromUtf8(yazi ? yazi : "");
    f.dateFormat = tarih;
    f.isSigned = imzali;
    return f;
}

pdf_obj *formSozlugu(pdf_document *doc)
{
    fz_context *c = C();
    pdf_obj *form = nullptr;
    muCall([&] {
        pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc), PDF_NAME(Root));
        form = pdf_dict_get(c, kok, PDF_NAME(AcroForm));
        if (!form) {
            form = pdf_new_dict(c, doc, 4);
            pdf_dict_put_drop(c, kok, PDF_NAME(AcroForm), form);
        }
        if (!pdf_dict_get(c, form, PDF_NAME(Fields)))
            pdf_dict_put_array(c, form, PDF_NAME(Fields), 4);
        if (!pdf_dict_get(c, form, PDF_NAME(DA)))
            pdf_dict_put_text_string(c, form, PDF_NAME(DA), "/Helv 0 Tf 0 g");
        if (!pdf_dict_get(c, form, PDF_NAME(DR))) {
            pdf_obj *dr = pdf_dict_put_dict(c, form, PDF_NAME(DR), 1);
            pdf_obj *fonts = pdf_dict_put_dict(c, dr, PDF_NAME(Font), 2);
            pdf_obj *helv = pdf_add_new_dict(c, doc, 4);
            pdf_dict_put(c, helv, PDF_NAME(Type), PDF_NAME(Font));
            pdf_dict_put(c, helv, PDF_NAME(Subtype), PDF_NAME(Type1));
            pdf_dict_put_name(c, helv, PDF_NAME(BaseFont), "Helvetica");
            pdf_dict_put(c, helv, PDF_NAME(Encoding), PDF_NAME(WinAnsiEncoding));
            pdf_dict_puts_drop(c, fonts, "Helv", helv);
            pdf_obj *zadb = pdf_add_new_dict(c, doc, 3);
            pdf_dict_put(c, zadb, PDF_NAME(Type), PDF_NAME(Font));
            pdf_dict_put(c, zadb, PDF_NAME(Subtype), PDF_NAME(Type1));
            pdf_dict_put_name(c, zadb, PDF_NAME(BaseFont), "ZapfDingbats");
            pdf_dict_puts_drop(c, fonts, "ZaDb", zadb);
        }
    });
    return form;
}

void diziden_sil(pdf_obj *dizi, pdf_obj *nesne)
{
    fz_context *c = C();
    const int hedef = pdf_to_num(c, nesne);
    for (int i = pdf_array_len(c, dizi) - 1; i >= 0; --i)
        if (pdf_to_num(c, pdf_array_get(c, dizi, i)) == hedef)
            pdf_array_delete(c, dizi, i);
}

QString daMetni(const QString &font, double boyut, const QColor &renk)
{
    const QColor r = renk.isValid() ? renk : QColor(Qt::black);
    return QStringLiteral("/%1 %2 Tf %3 %4 %5 rg").arg(font).arg(boyut, 0, 'f', 1)
        .arg(r.redF(), 0, 'f', 3).arg(r.greenF(), 0, 'f', 3).arg(r.blueF(), 0, 'f', 3);
}

void tarihEylemi(pdf_document *doc, pdf_obj *o, const QString &bicim)
{
    fz_context *c = C();
    const QByteArray f = QStringLiteral("AFDate_FormatEx(\"%1\");").arg(tarihJs(bicim)).toUtf8();
    const QByteArray k = QStringLiteral("AFDate_KeystrokeEx(\"%1\");").arg(tarihJs(bicim)).toUtf8();
    muCall([&] {
        pdf_obj *aa = pdf_dict_put_dict(c, o, PDF_NAME(AA), 2);
        pdf_obj *fa = pdf_dict_put_dict(c, aa, PDF_NAME(F), 2);
        pdf_dict_put(c, fa, PDF_NAME(S), PDF_NAME(JavaScript));
        pdf_dict_put_text_string(c, fa, PDF_NAME(JS), f.constData());
        pdf_obj *ka = pdf_dict_put_dict(c, aa, PDF_NAME(K), 2);
        pdf_dict_put(c, ka, PDF_NAME(S), PDF_NAME(JavaScript));
        pdf_dict_put_text_string(c, ka, PDF_NAME(JS), k.constData());
    });
    (void)doc;
}

void yenile(pdf_annot *w)
{
    muCall([&] {
        pdf_dirty_annot(C(), w);
        pdf_update_annot(C(), w);
    });
}

} // namespace

// ================================================================ okuma

QList<FieldInfo> list(const Document &doc, int page)
{
    QList<FieldInfo> l;
    if (!doc.isPdf())
        return l;
    Sayfa s(doc, page);
    for (pdf_annot *w : alanlar(s.p))
        l.append(bilgi(w, page));
    return l;
}

QList<FieldInfo> listAll(const Document &doc)
{
    QList<FieldInfo> l;
    if (!doc.isPdf())
        return l;
    for (int i = 0; i < doc.pageCount(); ++i)
        l.append(list(doc, i));
    return l;
}

bool find(const Document &doc, int page, int id, FieldInfo &out)
{
    if (!doc.isPdf() || page < 0 || page >= doc.pageCount())
        return false;
    Sayfa s(doc, page);
    for (pdf_annot *w : alanlar(s.p)) {
        int n = 0;
        muCall([&] { n = pdf_to_num(C(), pdf_annot_obj(C(), w)); });
        if (n == id) {
            out = bilgi(w, page);
            return true;
        }
    }
    return false;
}

int hitTest(const Document &doc, int page, QPointF pos)
{
    if (!doc.isPdf())
        return 0;
    Sayfa s(doc, page);
    int sonuc = 0;
    for (pdf_annot *w : alanlar(s.p)) {
        fz_rect r;
        int n = 0;
        muCall([&] {
            r = pdf_bound_annot(C(), w);
            n = pdf_to_num(C(), pdf_annot_obj(C(), w));
        });
        if (qr(r).adjusted(-1, -1, 1, 1).contains(pos))
            sonuc = n;
    }
    return sonuc;
}

QList<QRectF> widgetRects(const Document &doc, int page)
{
    QList<QRectF> l;
    if (!doc.isPdf())
        return l;
    Sayfa s(doc, page);
    for (pdf_annot *w : alanlar(s.p)) {
        fz_rect r;
        muCall([&] { r = pdf_bound_annot(C(), w); });
        l.append(qr(r));
    }
    return l;
}

int count(const Document &doc)
{
    if (!doc.isPdf())
        return 0;
    int n = 0;
    for (int i = 0; i < doc.pageCount(); ++i) {
        Sayfa s(doc, i);
        n += int(alanlar(s.p).size());
    }
    return n;
}

// ================================================================ oluşturma

int create(Document &doc, int page, QRectF rect, FieldType type, const QString &name, const QStringList &options)
{
    if (type == FieldType::Unknown)
        throw MuError("Geçersiz alan türü.");
    int id = 0;
    doc.edit("Form alanı ekle", [&] {
        fz_context *c = C();
        Sayfa s(doc, page);
        pdf_obj *form = formSozlugu(doc.pdf());
        QByteArray ad = utf8(name.trimmed());
        if (ad.isEmpty()) {
            static const QHash<int, const char *> onekler = {
                {int(FieldType::Text), "Metin"}, {int(FieldType::PushButton), "Dugme"}, {int(FieldType::CheckBox), "Onay"},
                {int(FieldType::Radio), "Radyo"}, {int(FieldType::ListBox), "Liste"}, {int(FieldType::ComboBox), "Acilir"},
                {int(FieldType::Signature), "Imza"}, {int(FieldType::Date), "Tarih"}};
            char buf[64];
            const char *onek = onekler.value(int(type), "Alan");
            muCall([&] { pdf_create_field_name(c, doc.pdf(), onek, buf, sizeof buf); });
            ad = QByteArray(buf);
        }
        QList<QByteArray> secenekler;
        for (const QString &o : options)
            secenekler.append(utf8(o));
        const fz_rect alan = fr(rect);
        pdf_annot *w = nullptr;
        muCall([&] { w = pdf_create_annot_raw(c, s.p, PDF_ANNOT_WIDGET); });
        try {
            muCall([&] {
                pdf_obj *o = pdf_annot_obj(c, w);
                pdf_obj *alanlarDizi = pdf_dict_get(c, form, PDF_NAME(Fields));
                pdf_set_annot_rect(c, w, alan);
                pdf_dict_put_int(c, o, PDF_NAME(F), PDF_ANNOT_IS_PRINT);
                pdf_obj *mk = pdf_dict_put_dict(c, o, PDF_NAME(MK), 3);
                pdf_dict_put_drop(c, mk, PDF_NAME(BC), renkDizisi(doc.pdf(), QColor(90, 90, 90)));
                pdf_obj *bs = pdf_dict_put_dict(c, o, PDF_NAME(BS), 2);
                pdf_dict_put_int(c, bs, PDF_NAME(W), 1);
                pdf_dict_put(c, bs, PDF_NAME(S), PDF_NAME(S));
                switch (type) {
                case FieldType::Text: case FieldType::Date:
                    pdf_dict_put(c, o, PDF_NAME(FT), PDF_NAME(Tx));
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/Helv 0 Tf 0 0 0 rg");
                    pdf_dict_put_text_string(c, o, PDF_NAME(V), "");
                    break;
                case FieldType::CheckBox:
                    pdf_dict_put(c, o, PDF_NAME(FT), PDF_NAME(Btn));
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/ZaDb 0 Tf 0 0 0 rg");
                    pdf_dict_put_text_string(c, mk, PDF_NAME(CA), "4");
                    pdf_dict_put(c, o, PDF_NAME(AS), PDF_NAME(Yes));   // açık durum adını tanımlar
                    break;
                case FieldType::Radio:
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/ZaDb 0 Tf 0 0 0 rg");
                    pdf_dict_put_text_string(c, mk, PDF_NAME(CA), "l");
                    break;
                case FieldType::ListBox: case FieldType::ComboBox: {
                    pdf_dict_put(c, o, PDF_NAME(FT), PDF_NAME(Ch));
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/Helv 10 Tf 0 0 0 rg");
                    if (type == FieldType::ComboBox)
                        pdf_dict_put_int(c, o, PDF_NAME(Ff), PDF_CH_FIELD_IS_COMBO);
                    pdf_obj *opt = pdf_dict_put_array(c, o, PDF_NAME(Opt), 4);
                    for (const QByteArray &x : secenekler)
                        pdf_array_push_text_string(c, opt, x.constData());
                    break;
                }
                case FieldType::Signature:
                    pdf_dict_put(c, o, PDF_NAME(FT), PDF_NAME(Sig));
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/Helv 0 Tf 0 g");
                    break;
                case FieldType::PushButton:
                    pdf_dict_put(c, o, PDF_NAME(FT), PDF_NAME(Btn));
                    pdf_dict_put_int(c, o, PDF_NAME(Ff), PDF_BTN_FIELD_IS_PUSHBUTTON);
                    pdf_dict_put_text_string(c, o, PDF_NAME(DA), "/Helv 0 Tf 0 0 0 rg");
                    pdf_dict_put_text_string(c, mk, PDF_NAME(CA), "Gönder");
                    pdf_dict_put_drop(c, mk, PDF_NAME(BG), renkDizisi(doc.pdf(), QColor(220, 223, 228)));
                    break;
                default:
                    break;
                }
                if (type == FieldType::Radio) {
                    // aynı adlı radyo grubunu üst düzey alanlarda ara
                    pdf_obj *ust = nullptr;
                    for (int i = 0, n = pdf_array_len(c, alanlarDizi); i < n && !ust; ++i) {
                        pdf_obj *x = pdf_array_get(c, alanlarDizi, i);
                        const char *t = pdf_dict_get_text_string(c, x, PDF_NAME(T));
                        if (t && std::strcmp(t, ad.constData()) == 0 && pdf_dict_get(c, x, PDF_NAME(Kids)))
                            ust = x;
                    }
                    if (!ust || !(pdf_field_flags(c, ust) & PDF_BTN_FIELD_IS_RADIO) || pdf_dict_get(c, ust, PDF_NAME(Subtype))) {
                        ust = pdf_add_new_dict(c, doc.pdf(), 5);
                        pdf_dict_put(c, ust, PDF_NAME(FT), PDF_NAME(Btn));
                        pdf_dict_put_int(c, ust, PDF_NAME(Ff), PDF_BTN_FIELD_IS_RADIO | PDF_BTN_FIELD_IS_NO_TOGGLE_TO_OFF);
                        pdf_dict_put_text_string(c, ust, PDF_NAME(T), ad.constData());
                        pdf_dict_put(c, ust, PDF_NAME(V), PDF_NAME(Off));
                        pdf_dict_put_array(c, ust, PDF_NAME(Kids), 2);
                        pdf_array_push(c, alanlarDizi, ust);
                        pdf_drop_obj(c, ust);
                    }
                    pdf_obj *cocuklar = pdf_dict_get(c, ust, PDF_NAME(Kids));
                    char durum[32];
                    fz_snprintf(durum, sizeof durum, "Secim%d", pdf_array_len(c, cocuklar) + 1);
                    pdf_dict_put(c, o, PDF_NAME(Parent), ust);
                    pdf_array_push(c, cocuklar, o);
                    pdf_dict_put_name(c, o, PDF_NAME(AS), durum);
                } else {
                    pdf_dict_put_text_string(c, o, PDF_NAME(T), ad.constData());
                    pdf_array_push(c, alanlarDizi, o);
                }
            });
            if (type == FieldType::Date)
                tarihEylemi(doc.pdf(), pdf_annot_obj(C(), w), QStringLiteral("dd.mm.yyyy"));
            yenile(w);
            muCall([&] {
                pdf_obj *o = pdf_annot_obj(c, w);
                if (type == FieldType::CheckBox || type == FieldType::Radio) {
                    pdf_dict_put(c, o, PDF_NAME(AS), PDF_NAME(Off));
                    if (type == FieldType::CheckBox)
                        pdf_dict_put(c, o, PDF_NAME(V), PDF_NAME(Off));
                }
                id = pdf_to_num(c, o);
            });
        } catch (...) {
            pdf_drop_annot(c, w);
            throw;
        }
        pdf_drop_annot(c, w);
    });
    return id;
}

void setProperties(Document &doc, int page, int id, const FieldInfo &p)
{
    doc.edit("Alan özellikleri", [&] {
        fz_context *c = C();
        Sayfa s(doc, page);
        pdf_annot *w = bul(s.p, id);
        FieldInfo eski = bilgi(w, page);
        pdf_obj *o = nullptr;
        muCall([&] { o = pdf_annot_obj(c, w); });
        pdf_obj *alan = alanSozlugu(o);
        // ad: yalnızca son parça değiştirilir
        QString yeniAd = p.name.trimmed();
        if (yeniAd.contains(QLatin1Char('.')))
            yeniAd = yeniAd.section(QLatin1Char('.'), -1);
        const QByteArray ad = utf8(yeniAd), ipucu = utf8(p.tooltip), dv = utf8(p.defaultValue), yazi = utf8(p.caption);
        const bool butonMu = p.type == FieldType::CheckBox || p.type == FieldType::Radio;
        const QByteArray da = daMetni(butonMu ? QStringLiteral("ZaDb") : QStringLiteral("Helv"), p.fontSize, p.textColor).toLatin1();
        QList<QByteArray> secenekler;
        for (const QString &x : p.options)
            secenekler.append(utf8(x));
        muCall([&] {
            if (!ad.isEmpty())
                pdf_dict_put_text_string(c, alan, PDF_NAME(T), ad.constData());
            if (ipucu.isEmpty())
                pdf_dict_del(c, alan, PDF_NAME(TU));
            else
                pdf_dict_put_text_string(c, alan, PDF_NAME(TU), ipucu.constData());
            if (p.type == FieldType::Text || p.type == FieldType::Date || p.type == FieldType::ComboBox || p.type == FieldType::ListBox) {
                if (dv.isEmpty())
                    pdf_dict_del(c, alan, PDF_NAME(DV));
                else
                    pdf_dict_put_text_string(c, alan, PDF_NAME(DV), dv.constData());
            }
            int ff = pdf_field_flags(c, alan);
            auto bit = [&](int b, bool on) { ff = on ? (ff | b) : (ff & ~b); };
            bit(PDF_FIELD_IS_READ_ONLY, p.readOnly);
            bit(PDF_FIELD_IS_REQUIRED, p.required);
            if (p.type == FieldType::Text) {
                bit(PDF_TX_FIELD_IS_MULTILINE, p.multiline);
                bit(PDF_TX_FIELD_IS_PASSWORD, p.password);
                bit(PDF_TX_FIELD_IS_COMB, p.comb && p.maxLength > 0);
            }
            if (p.type == FieldType::ComboBox)
                bit(PDF_CH_FIELD_IS_EDIT, p.editable);
            if (p.type == FieldType::ListBox)
                bit(PDF_CH_FIELD_IS_MULTI_SELECT, p.multiSelect);
            pdf_dict_put_int(c, alan, PDF_NAME(Ff), ff);
            if (p.type == FieldType::Text || p.type == FieldType::Date) {
                if (p.maxLength > 0)
                    pdf_dict_put_int(c, alan, PDF_NAME(MaxLen), p.maxLength);
                else
                    pdf_dict_del(c, alan, PDF_NAME(MaxLen));
            }
            pdf_dict_put_int(c, o, PDF_NAME(Q), qBound(0, p.alignment, 2));
            if (p.type == FieldType::ComboBox || p.type == FieldType::ListBox) {
                pdf_obj *opt = pdf_dict_put_array(c, alan, PDF_NAME(Opt), secenekler.size());
                for (const QByteArray &x : secenekler)
                    pdf_array_push_text_string(c, opt, x.constData());
            }
            pdf_dict_put_text_string(c, o, PDF_NAME(DA), da.constData());
            pdf_obj *mk = pdf_dict_get(c, o, PDF_NAME(MK));
            if (!pdf_is_dict(c, mk))
                mk = pdf_dict_put_dict(c, o, PDF_NAME(MK), 3);
            if (p.borderColor.isValid())
                pdf_dict_put_drop(c, mk, PDF_NAME(BC), renkDizisi(doc.pdf(), p.borderColor));
            else
                pdf_dict_del(c, mk, PDF_NAME(BC));
            if (p.fillColor.isValid())
                pdf_dict_put_drop(c, mk, PDF_NAME(BG), renkDizisi(doc.pdf(), p.fillColor));
            else
                pdf_dict_del(c, mk, PDF_NAME(BG));
            if (p.type == FieldType::PushButton)
                pdf_dict_put_text_string(c, mk, PDF_NAME(CA), yazi.constData());
            pdf_obj *bs = pdf_dict_get(c, o, PDF_NAME(BS));
            if (!pdf_is_dict(c, bs))
                bs = pdf_dict_put_dict(c, o, PDF_NAME(BS), 2);
            pdf_dict_put_real(c, bs, PDF_NAME(W), qMax(0.0, p.borderWidth));
        });
        if (p.type == FieldType::Date)
            tarihEylemi(doc.pdf(), o, p.dateFormat.isEmpty() ? QStringLiteral("dd.mm.yyyy") : p.dateFormat);
        yenile(w);
        (void)eski;
    });
}

void setRect(Document &doc, int page, int id, QRectF rect)
{
    doc.edit("Alanı taşı", [&] {
        Sayfa s(doc, page);
        pdf_annot *w = bul(s.p, id);
        const fz_rect r = fr(rect);
        muCall([&] { pdf_set_annot_rect(C(), w, r); });
        yenile(w);
    });
}

void remove(Document &doc, int page, int id)
{
    doc.edit("Alanı sil", [&] {
        fz_context *c = C();
        Sayfa s(doc, page);
        pdf_annot *w = bul(s.p, id);
        muCall([&] {
            pdf_obj *o = pdf_keep_obj(c, pdf_annot_obj(c, w));
            pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
            pdf_obj *dizi = pdf_dict_getl(c, kok, PDF_NAME(AcroForm), PDF_NAME(Fields), nullptr);
            pdf_obj *ust = pdf_dict_get(c, o, PDF_NAME(Parent));
            if (ust) {
                pdf_obj *cocuklar = pdf_dict_get(c, ust, PDF_NAME(Kids));
                diziden_sil(cocuklar, o);
                if (pdf_array_len(c, cocuklar) == 0)
                    diziden_sil(dizi, ust);
            } else {
                diziden_sil(dizi, o);
            }
            pdf_delete_annot(c, s.p, w);
            pdf_drop_obj(c, o);
        });
    });
}

// ================================================================ doldurma

namespace {
// Biçim/hesap betiği olan belgelerde betik motoru gerekir (yalnızca o zaman açılır)
bool betikGerekli(pdf_document *d, pdf_obj *alan)
{
    bool g = false;
    muCall([&] {
        pdf_obj *form = pdf_dict_get(C(), pdf_dict_get(C(), pdf_trailer(C(), d), PDF_NAME(Root)), PDF_NAME(AcroForm));
        pdf_obj *co = form ? pdf_dict_gets(C(), form, "CO") : nullptr;
        g = (co && pdf_array_len(C(), co) > 0) || pdf_dict_getp_inheritable(C(), alan, "AA/F/JS") != nullptr;
    });
    return g;
}
} // namespace

void setValue(Document &doc, int page, int id, const QString &value)
{
    doc.edit("Alanı doldur", [&] {
        Sayfa s(doc, page);
        pdf_annot *w = bul(s.p, id);
        const FieldInfo f = bilgi(w, page);
        const QByteArray v = utf8(value);
        const bool js = betikGerekli(doc.pdf(), alanSozlugu(pdf_annot_obj(C(), w)));
        if (js)
            muCall([&] { pdf_enable_js(C(), doc.pdf()); });
        muCall([&] {
            if (f.type == FieldType::ComboBox || f.type == FieldType::ListBox)
                pdf_set_choice_field_value(C(), w, v.constData());
            else if (f.type == FieldType::Text || f.type == FieldType::Date)
                pdf_set_text_field_value(C(), w, v.constData());
            else
                pdf_set_field_value(C(), doc.pdf(), pdf_annot_obj(C(), w), v.constData(), 1);
            pdf_update_annot(C(), w);
            if (js)
                pdf_calculate_form(C(), doc.pdf());
        });
    });
}

void setChecked(Document &doc, int page, int id, bool on)
{
    doc.edit("Alanı işaretle", [&] {
        Sayfa s(doc, page);
        pdf_annot *w = bul(s.p, id);
        const FieldInfo f = bilgi(w, page);
        const QByteArray v = on ? utf8(f.onState.isEmpty() ? QStringLiteral("Yes") : f.onState) : QByteArray("Off");
        pdf_obj *alan = alanSozlugu(pdf_annot_obj(C(), w));
        muCall([&] {
            fz_context *c = C();
            pdf_obj *o = pdf_annot_obj(c, w);
            if (f.type == FieldType::Radio) {
                // aynı gruptaki diğer düğmeleri kapat
                pdf_obj *cocuklar = pdf_dict_get(c, alan, PDF_NAME(Kids));
                for (int i = 0; i < pdf_array_len(c, cocuklar); ++i)
                    pdf_dict_put(c, pdf_array_get(c, cocuklar, i), PDF_NAME(AS), PDF_NAME(Off));
            }
            pdf_dict_put_name(c, o, PDF_NAME(AS), v.constData());
            pdf_dict_put_name(c, alan, PDF_NAME(V), v.constData());
            pdf_update_annot(c, w);
        });
    });
}

void reset(Document &doc)
{
    doc.edit("Formu sıfırla", [&] {
        QSet<int> yapilan;
        for (int i = 0; i < doc.pageCount(); ++i) {
            Sayfa s(doc, i);
            for (pdf_annot *w : alanlar(s.p)) {
                pdf_obj *alan = alanSozlugu(pdf_annot_obj(C(), w));
                int n = 0;
                muCall([&] { n = pdf_to_num(C(), alan); });
                if (yapilan.contains(n))
                    continue;
                yapilan.insert(n);
                muCall([&] { pdf_field_reset(C(), doc.pdf(), alan); });
            }
            for (pdf_annot *w : alanlar(s.p))
                yenile(w);
        }
    });
}

void flatten(Document &doc)
{
    doc.edit("Formu düzleştir", [&] { muCall([&] { pdf_bake_document(C(), doc.pdf(), 0, 1); }); });
}

// ================================================================ veri

namespace {
// Alan adı -> dışa aktarılacak değer
QList<QPair<QString, QString>> degerler(const Document &doc)
{
    QList<QPair<QString, QString>> l;
    QSet<QString> gorulen;
    for (const FieldInfo &f : listAll(doc)) {
        if (f.type == FieldType::PushButton || f.type == FieldType::Signature || f.name.isEmpty())
            continue;
        if (f.type == FieldType::Radio) {
            if (gorulen.contains(f.name) && !f.checked)
                continue;
            if (gorulen.contains(f.name)) {
                for (auto &x : l)
                    if (x.first == f.name)
                        x.second = f.onState;
                continue;
            }
            gorulen.insert(f.name);
            l.append({f.name, f.checked ? f.onState : QStringLiteral("Off")});
            continue;
        }
        if (gorulen.contains(f.name))
            continue;
        gorulen.insert(f.name);
        if (f.type == FieldType::CheckBox)
            l.append({f.name, f.checked ? f.onState : QStringLiteral("Off")});
        else
            l.append({f.name, f.value});
    }
    return l;
}
} // namespace

QByteArray exportJson(const Document &doc)
{
    QJsonObject o;
    for (const auto &d : degerler(doc))
        o.insert(d.first, d.second);
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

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
    w.writeStartElement(QStringLiteral("fields"));
    for (const auto &d : degerler(doc)) {
        w.writeStartElement(QStringLiteral("field"));
        w.writeAttribute(QStringLiteral("name"), d.first);
        w.writeTextElement(QStringLiteral("value"), d.second);
        w.writeEndElement();
    }
    w.writeEndElement();
    w.writeEndElement();
    w.writeEndDocument();
    return cikti;
}

QByteArray exportCsv(const Document &doc)
{
    const auto d = degerler(doc);
    auto kacis = [](QString s) {
        if (s.contains(QLatin1Char(';')) || s.contains(QLatin1Char('"')) || s.contains(QLatin1Char('\n')))
            s = QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
        return s;
    };
    QStringList basliklar, satir;
    for (const auto &x : d) {
        basliklar.append(kacis(x.first));
        satir.append(kacis(x.second));
    }
    // Excel'in Türkçe ayarı ';' ayırıcı ve UTF-8 BOM bekler
    return QByteArray("\xEF\xBB\xBF") + basliklar.join(QLatin1Char(';')).toUtf8() + "\r\n" + satir.join(QLatin1Char(';')).toUtf8() + "\r\n";
}

int importData(Document &doc, const QByteArray &data)
{
    QHash<QString, QString> veri;
    const QByteArray bas = data.trimmed();
    if (bas.startsWith('{')) {
        QJsonParseError hata;
        const QJsonDocument j = QJsonDocument::fromJson(data, &hata);
        if (j.isNull())
            throw MuError(("JSON okunamadı: " + hata.errorString().toStdString()));
        const QJsonObject o = j.object();
        for (auto it = o.begin(); it != o.end(); ++it)
            veri.insert(it.key(), it.value().isBool() ? (it.value().toBool() ? QStringLiteral("Yes") : QStringLiteral("Off"))
                                                       : it.value().toVariant().toString());
    } else {
        QXmlStreamReader r(data);
        QString ad;
        while (!r.atEnd()) {
            r.readNext();
            if (r.isStartElement() && r.name() == QLatin1String("field"))
                ad = r.attributes().value(QStringLiteral("name")).toString();
            else if (r.isStartElement() && r.name() == QLatin1String("value") && !ad.isEmpty())
                veri.insert(ad, r.readElementText());
        }
        if (r.hasError())
            throw MuError(("XFDF okunamadı: " + r.errorString().toStdString()));
    }
    int adet = 0;
    const QList<FieldInfo> hepsi = listAll(doc);
    doc.edit("Form verisini içe aktar", [&] {
        QSet<QString> yapilan;
        for (const FieldInfo &f : hepsi) {
            if (!veri.contains(f.name))
                continue;
            const QString v = veri.value(f.name);
            switch (f.type) {
            case FieldType::CheckBox:
                setChecked(doc, f.page, f.id, v != QLatin1String("Off") && !v.isEmpty() && v != QLatin1String("0") &&
                                                  v.compare(QLatin1String("false"), Qt::CaseInsensitive) != 0);
                break;
            case FieldType::Radio:
                if (f.onState == v)
                    setChecked(doc, f.page, f.id, true);
                break;
            case FieldType::PushButton: case FieldType::Signature: case FieldType::Unknown:
                continue;
            default:
                if (yapilan.contains(f.name))
                    continue;
                setValue(doc, f.page, f.id, v);
                break;
            }
            if (!yapilan.contains(f.name)) {
                yapilan.insert(f.name);
                ++adet;
            }
        }
    });
    return adet;
}


// ================================================================ betikler

bool FieldScript::operator==(const FieldScript &o) const
{
    return format == o.format && decimals == o.decimals && separator == o.separator && negative == o.negative &&
           currency == o.currency && currencyPrepend == o.currencyPrepend && dateFormat == o.dateFormat &&
           timeFormat == o.timeFormat && special == o.special && customFormat == o.customFormat &&
           customKeystroke == o.customKeystroke && calc == o.calc && calcFields == o.calcFields &&
           customCalc == o.customCalc && lowerLimit == o.lowerLimit && upperLimit == o.upperLimit && lower == o.lower &&
           upper == o.upper && customValidate == o.customValidate;
}

namespace {

QString jsEscape(const QString &s)
{
    QString r = s;
    r.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return r;
}

QString jsUnescape(const QString &s)
{
    QString r;
    for (int i = 0; i < s.size(); ++i) {
        if (s[i] == QLatin1Char('\\') && i + 1 < s.size())
            ++i;
        r += s[i];
    }
    return r;
}

QString eylemJs(pdf_obj *aa, const char *anahtar)
{
    fz_context *c = C();
    QString kod;
    muCall([&] {
        pdf_obj *e = pdf_dict_gets(c, aa, anahtar);
        pdf_obj *js = e ? pdf_dict_get(c, e, PDF_NAME(JS)) : nullptr;
        if (pdf_is_stream(c, js)) {
            fz_buffer *b = pdf_load_stream(c, js);
            const unsigned char *d = nullptr;
            size_t n = fz_buffer_storage(c, b, const_cast<unsigned char **>(&d));
            kod = QString::fromUtf8(reinterpret_cast<const char *>(d), qsizetype(n));
            fz_drop_buffer(c, b);
        } else if (js) {
            kod = QString::fromUtf8(pdf_to_text_string(c, js));
        }
    });
    return kod.trimmed();
}

void eylemYaz(pdf_obj *aa, const char *anahtar, const QString &kod)
{
    fz_context *c = C();
    const QByteArray k = kod.toUtf8();
    muCall([&] {
        if (kod.isEmpty()) {
            pdf_dict_dels(c, aa, anahtar);
            return;
        }
        pdf_obj *e = pdf_new_dict(c, pdf_get_bound_document(c, aa), 2);
        fz_try(c)
        {
            pdf_dict_put(c, e, PDF_NAME(S), PDF_NAME(JavaScript));
            pdf_dict_put_text_string(c, e, PDF_NAME(JS), k.constData());
            pdf_dict_puts(c, aa, anahtar, e);
        }
        fz_always(c) pdf_drop_obj(c, e);
        fz_catch(c) fz_rethrow(c);
    });
}

QString bicimJs(const FieldScript &s, bool tusVurus)
{
    using F = FieldScript::Format;
    const QString k = tusVurus ? QStringLiteral("Keystroke") : QStringLiteral("Format");
    switch (s.format) {
    case F::Number:
        return QStringLiteral("AFNumber_%1(%2, %3, %4, 0, \"%5\", %6);").arg(k).arg(s.decimals).arg(s.separator).arg(s.negative)
            .arg(jsEscape(s.currency), s.currencyPrepend ? QStringLiteral("true") : QStringLiteral("false"));
    case F::Percent:
        return QStringLiteral("AFPercent_%1(%2, %3);").arg(k).arg(s.decimals).arg(s.separator);
    case F::Date:
        return tusVurus ? QStringLiteral("AFDate_KeystrokeEx(\"%1\");").arg(jsEscape(s.dateFormat))
                        : QStringLiteral("AFDate_FormatEx(\"%1\");").arg(jsEscape(s.dateFormat));
    case F::Time:
        return tusVurus ? QStringLiteral("AFTime_Keystroke(0);") : QStringLiteral("AFTime_FormatEx(\"%1\");").arg(jsEscape(s.timeFormat));
    case F::Special:
        return QStringLiteral("AFSpecial_%1(%2);").arg(k).arg(s.special);
    case F::Custom:
        return tusVurus ? s.customKeystroke : s.customFormat;
    case F::None:
        break;
    }
    return {};
}

QString hesapJs(const FieldScript &s)
{
    using C_ = FieldScript::Calc;
    if (s.calc == C_::None)
        return {};
    if (s.calc == C_::Custom)
        return s.customCalc;
    static const char *op[] = {"", "SUM", "PRD", "AVG", "MIN", "MAX"};
    QStringList ad;
    for (const QString &a : s.calcFields)
        ad << QStringLiteral("\"%1\"").arg(jsEscape(a));
    return QStringLiteral("AFSimple_Calculate(\"%1\", new Array(%2));").arg(QString::fromLatin1(op[int(s.calc)]), ad.join(QStringLiteral(", ")));
}

pdf_obj *alanObj(const Document &doc, int page, int id, Sayfa &s)
{
    (void)doc; (void)page;
    pdf_annot *w = bul(s.p, id);
    pdf_obj *o = nullptr;
    muCall([&] { o = alanSozlugu(pdf_annot_obj(C(), w)); });
    return o;
}

pdf_obj *aaAl(pdf_obj *alan, bool olustur)
{
    fz_context *c = C();
    pdf_obj *aa = nullptr;
    muCall([&] {
        aa = pdf_dict_get(c, alan, PDF_NAME(AA));
        if (!aa && olustur) {
            pdf_dict_put_dict(c, alan, PDF_NAME(AA), 4);
            aa = pdf_dict_get(c, alan, PDF_NAME(AA));
        }
    });
    return aa;
}

// pdf_enable_js: betik motorunu açar (zaten açıksa bir şey yapmaz)
void betikAc(Document &doc)
{
    muCall([&] { pdf_enable_js(C(), doc.pdf()); });
}

} // namespace

FieldScript script(const Document &doc, int page, int id)
{
    FieldScript r;
    Sayfa s(doc, page);
    pdf_obj *alan = alanObj(doc, page, id, s);
    pdf_obj *aa = aaAl(alan, false);
    if (!aa)
        return r;
    using F = FieldScript::Format;
    const QString f = eylemJs(aa, "F"), k = eylemJs(aa, "K"), h = eylemJs(aa, "C"), v = eylemJs(aa, "V");
    static const QRegularExpression sayiRe(QStringLiteral(R"re(^AFNumber_Format\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*\d+\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*(true|false)\s*\);?$)re"));
    static const QRegularExpression yuzdeRe(QStringLiteral(R"re(^AFPercent_Format\(\s*(\d+)\s*,\s*(\d+)\s*\);?$)re"));
    static const QRegularExpression tarihRe(QStringLiteral(R"re(^AFDate_FormatEx\(\s*"((?:[^"\\]|\\.)*)"\s*\);?$)re"));
    static const QRegularExpression saatRe(QStringLiteral(R"re(^AFTime_FormatEx\(\s*"((?:[^"\\]|\\.)*)"\s*\);?$)re"));
    static const QRegularExpression ozelRe(QStringLiteral(R"re(^AFSpecial_Format\(\s*(\d+)\s*\);?$)re"));
    if (auto m = sayiRe.match(f); m.hasMatch()) {
        r.format = F::Number;
        r.decimals = m.captured(1).toInt();
        r.separator = m.captured(2).toInt();
        r.negative = m.captured(3).toInt();
        r.currency = jsUnescape(m.captured(4));
        r.currencyPrepend = m.captured(5) == QLatin1String("true");
    } else if (auto m2 = yuzdeRe.match(f); m2.hasMatch()) {
        r.format = F::Percent;
        r.decimals = m2.captured(1).toInt();
        r.separator = m2.captured(2).toInt();
    } else if (auto m3 = tarihRe.match(f); m3.hasMatch()) {
        r.format = F::Date;
        r.dateFormat = jsUnescape(m3.captured(1));
    } else if (auto m4 = saatRe.match(f); m4.hasMatch()) {
        r.format = F::Time;
        r.timeFormat = jsUnescape(m4.captured(1));
    } else if (auto m5 = ozelRe.match(f); m5.hasMatch()) {
        r.format = F::Special;
        r.special = m5.captured(1).toInt();
    } else if (!f.isEmpty() || !k.isEmpty()) {
        r.format = F::Custom;
        r.customFormat = f;
        r.customKeystroke = k;
    }
    static const QRegularExpression hesapRe(QStringLiteral(R"re(^AFSimple_Calculate\(\s*"(SUM|PRD|AVG|MIN|MAX)"\s*,\s*new Array\((.*)\)\s*\);?$)re"));
    if (auto m = hesapRe.match(h); m.hasMatch()) {
        const QString op = m.captured(1);
        r.calc = op == QLatin1String("SUM") ? FieldScript::Calc::Sum : op == QLatin1String("PRD") ? FieldScript::Calc::Product
                 : op == QLatin1String("AVG") ? FieldScript::Calc::Average : op == QLatin1String("MIN") ? FieldScript::Calc::Min
                                                                                                     : FieldScript::Calc::Max;
        static const QRegularExpression adRe(QStringLiteral(R"re("((?:[^"\\]|\\.)*)")re"));
        auto it = adRe.globalMatch(m.captured(2));
        while (it.hasNext())
            r.calcFields << jsUnescape(it.next().captured(1));
    } else if (!h.isEmpty()) {
        r.calc = FieldScript::Calc::Custom;
        r.customCalc = h;
    }
    static const QRegularExpression aralikRe(QStringLiteral(R"re(^AFRange_Validate\(\s*(true|false)\s*,\s*([-+0-9.eE]+)\s*,\s*(true|false)\s*,\s*([-+0-9.eE]+)\s*\);?$)re"));
    if (auto m = aralikRe.match(v); m.hasMatch()) {
        r.lowerLimit = m.captured(1) == QLatin1String("true");
        r.lower = m.captured(2).toDouble();
        r.upperLimit = m.captured(3) == QLatin1String("true");
        r.upper = m.captured(4).toDouble();
    } else if (!v.isEmpty()) {
        r.customValidate = v;
    }
    return r;
}

void setScript(Document &doc, int page, int id, const FieldScript &sc)
{
    doc.edit("Alan betikleri", [&] {
        Sayfa s(doc, page);
        pdf_obj *alan = alanObj(doc, page, id, s);
        fz_context *c = C();
        pdf_obj *aa = aaAl(alan, true);
        eylemYaz(aa, "F", bicimJs(sc, false));
        eylemYaz(aa, "K", bicimJs(sc, true));
        eylemYaz(aa, "C", hesapJs(sc));
        QString dogrula = sc.customValidate;
        if (dogrula.isEmpty() && (sc.lowerLimit || sc.upperLimit))
            dogrula = QStringLiteral("AFRange_Validate(%1, %2, %3, %4);").arg(sc.lowerLimit ? QStringLiteral("true") : QStringLiteral("false"))
                          .arg(sc.lower, 0, 'g', 12).arg(sc.upperLimit ? QStringLiteral("true") : QStringLiteral("false")).arg(sc.upper, 0, 'g', 12);
        eylemYaz(aa, "V", dogrula);
        muCall([&] {
            if (pdf_dict_len(c, aa) == 0)
                pdf_dict_del(c, alan, PDF_NAME(AA));
        });
        // hesaplama sırası
        pdf_obj *form = formSozlugu(doc.pdf());
        muCall([&] {
            pdf_obj *co = pdf_dict_gets(c, form, "CO");
            if (co)
                diziden_sil(co, alan);
            if (sc.calc != FieldScript::Calc::None) {
                if (!co) {
                    pdf_dict_puts_drop(c, form, "CO", pdf_new_array(c, doc.pdf(), 4));
                    co = pdf_dict_gets(c, form, "CO");
                }
                pdf_array_push(c, co, alan);
            } else if (co && pdf_array_len(c, co) == 0) {
                pdf_dict_dels(c, form, "CO");
            }
            // hesaplanan alan bayrağı: Acrobat gibi salt okunur yapma, yalnızca sırada tut
        });
        const bool bicimli = sc.format != FieldScript::Format::None;
        if (bicimli || sc.calc != FieldScript::Calc::None) {
            betikAc(doc);
            muCall([&] { pdf_calculate_form(c, doc.pdf()); });
        }
    });
}

QString formattedValue(Document &doc, int page, int id)
{
    Sayfa s(doc, page);
    pdf_obj *alan = alanObj(doc, page, id, s);
    betikAc(doc);
    char *g = nullptr;
    const char *ham = nullptr;
    muCall([&] {
        g = pdf_field_event_format(C(), doc.pdf(), alan);
        ham = pdf_field_value(C(), alan);
    });
    QString r = g ? QString::fromUtf8(g) : QString::fromUtf8(ham ? ham : "");
    if (g)
        fz_free(C(), g);
    return r;
}

bool validateValue(Document &doc, int page, int id, const QString &value)
{
    Sayfa s(doc, page);
    pdf_obj *alan = alanObj(doc, page, id, s);
    betikAc(doc);
    const QByteArray v = value.toUtf8();
    char *yeni = nullptr;
    int ok = 1;
    muCall([&] { ok = pdf_field_event_validate(C(), doc.pdf(), alan, v.constData(), &yeni); });
    if (yeni)
        fz_free(C(), yeni);
    return ok != 0;
}

void recalculate(Document &doc)
{
    if (!doc.isPdf())
        return;
    betikAc(doc);
    muCall([&] { pdf_calculate_form(C(), doc.pdf()); });
}

// ================================================================ sekme sırası

QList<int> tabOrder(const Document &doc, int page)
{
    QList<int> l;
    for (const FieldInfo &f : list(doc, page))
        l.append(f.id);
    return l;
}

void setTabOrder(Document &doc, int page, const QList<int> &ids)
{
    doc.edit("Sekme sırası", [&] {
        Sayfa s(doc, page);
        fz_context *c = C();
        QList<int> mevcut;
        for (pdf_annot *w : alanlar(s.p)) {
            int n = 0;
            muCall([&] { n = pdf_to_num(c, pdf_annot_obj(c, w)); });
            mevcut.append(n);
        }
        QList<int> sira;
        for (int i : ids)
            if (mevcut.contains(i) && !sira.contains(i))
                sira.append(i);
        for (int i : mevcut)
            if (!sira.contains(i))
                sira.append(i);
        muCall([&] {
            pdf_obj *an = pdf_dict_get(c, s.p->obj, PDF_NAME(Annots));
            const int n = pdf_array_len(c, an);
            pdf_obj *yeni = pdf_new_array(c, doc.pdf(), n);
            fz_try(c)
            {
                int k = 0;
                for (int i = 0; i < n; ++i) {
                    pdf_obj *a = pdf_array_get(c, an, i);
                    if (mevcut.contains(pdf_to_num(c, a))) {
                        // k. widget yuvasına sıradaki kimliği yerleştir
                        pdf_obj *hedef = nullptr;
                        for (int j = 0; j < n; ++j)
                            if (pdf_to_num(c, pdf_array_get(c, an, j)) == sira[k]) {
                                hedef = pdf_array_get(c, an, j);
                                break;
                            }
                        pdf_array_push(c, yeni, hedef ? hedef : a);
                        ++k;
                    } else {
                        pdf_array_push(c, yeni, a);
                    }
                }
                pdf_dict_put(c, s.p->obj, PDF_NAME(Annots), yeni);
            }
            fz_always(c) pdf_drop_obj(c, yeni);
            fz_catch(c) fz_rethrow(c);
        });
    });
}

void autoTabOrder(Document &doc, int page, TabMode mode)
{
    doc.edit("Sekme sırasını düzenle", [&] {
        QList<FieldInfo> l = list(doc, page);
        const double tol = 6;
        if (mode == TabMode::Column) {
            std::stable_sort(l.begin(), l.end(), [&](const FieldInfo &a, const FieldInfo &b) {
                if (qAbs(a.rect.left() - b.rect.left()) > tol) return a.rect.left() < b.rect.left();
                return a.rect.top() < b.rect.top();
            });
        } else {
            std::stable_sort(l.begin(), l.end(), [&](const FieldInfo &a, const FieldInfo &b) {
                const double dy = a.rect.center().y() - b.rect.center().y();
                if (qAbs(dy) > qMin(a.rect.height(), b.rect.height()) / 2) return dy < 0;
                return a.rect.left() < b.rect.left();
            });
        }
        QList<int> ids;
        for (const FieldInfo &f : l)
            ids.append(f.id);
        setTabOrder(doc, page, ids);
        Sayfa s(doc, page);
        muCall([&] {
            const char *ad = mode == TabMode::Row ? "R" : mode == TabMode::Column ? "C" : mode == TabMode::Structure ? "S" : nullptr;
            if (ad)
                pdf_dict_puts_drop(C(), s.p->obj, "Tabs", pdf_new_name(C(), ad));
            else
                pdf_dict_dels(C(), s.p->obj, "Tabs");
        });
    });
}

} // namespace pa::forms

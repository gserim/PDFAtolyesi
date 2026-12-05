#include "core/DocExtras.h"

#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <algorithm>
#include <vector>

#include "core/Document.h"

namespace pa {

namespace {

fz_context *C() { return ctx(); }

struct Cift {
    QByteArray anahtar;
    pdf_obj *deger = nullptr;     // sahipliği ağaçtadır; sakla
};

// Ad ağacındaki tüm (anahtar, değer) çiftlerini toplar
void agacTopla(fz_context *c, pdf_obj *dugum, std::vector<Cift> &cikti, int derinlik = 0)
{
    if (!dugum || derinlik > 32)
        return;
    pdf_obj *adlar = pdf_dict_get(c, dugum, PDF_NAME(Names));
    if (pdf_is_array(c, adlar)) {
        for (int i = 0; i + 1 < pdf_array_len(c, adlar); i += 2) {
            Cift k;
            k.anahtar = QByteArray(pdf_to_text_string(c, pdf_array_get(c, adlar, i)));
            k.deger = pdf_array_get(c, adlar, i + 1);
            cikti.push_back(k);
        }
    }
    pdf_obj *cocuklar = pdf_dict_get(c, dugum, PDF_NAME(Kids));
    if (pdf_is_array(c, cocuklar))
        for (int i = 0; i < pdf_array_len(c, cocuklar); ++i)
            agacTopla(c, pdf_array_get(c, cocuklar, i), cikti, derinlik + 1);
}

pdf_obj *kokAdlar(fz_context *c, pdf_document *d, bool olustur)
{
    pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, d), PDF_NAME(Root));
    pdf_obj *volatile adlar = pdf_dict_get(c, kok, PDF_NAME(Names));
    if (!adlar && olustur) {
        adlar = pdf_new_dict(c, d, 4);
        pdf_dict_put_drop(c, kok, PDF_NAME(Names), adlar);
        adlar = pdf_dict_get(c, kok, PDF_NAME(Names));
    }
    return adlar;
}

pdf_obj *agacBul(fz_context *c, pdf_document *d, const char *ad)
{
    pdf_obj *adlar = kokAdlar(c, d, false);
    return adlar ? pdf_dict_gets(c, adlar, ad) : nullptr;
}

// Ağacı tek yaprakla yeniden yazar (anahtarlar sıralı)
void agacYaz(fz_context *c, pdf_document *d, const char *ad, std::vector<std::pair<QByteArray, pdf_obj *>> &ciftler)
{
    std::sort(ciftler.begin(), ciftler.end(), [](auto &a, auto &b) { return a.first < b.first; });
    pdf_obj *adlar = kokAdlar(c, d, true);
    if (ciftler.empty()) {
        pdf_dict_dels(c, adlar, ad);
        return;
    }
    pdf_obj *dizi = pdf_new_array(c, d, int(ciftler.size()) * 2);
    fz_try(c)
    {
        for (auto &p : ciftler) {
            pdf_array_push_drop(c, dizi, pdf_new_text_string(c, p.first.constData()));
            pdf_array_push(c, dizi, p.second);
        }
        pdf_obj *agac = pdf_new_dict(c, d, 1);
        fz_try(c) pdf_dict_put(c, agac, PDF_NAME(Names), dizi);
        fz_catch(c)
        {
            pdf_drop_obj(c, agac);
            fz_rethrow(c);
        }
        pdf_dict_puts_drop(c, adlar, ad, agac);
    }
    fz_always(c) pdf_drop_obj(c, dizi);
    fz_catch(c) fz_rethrow(c);
}

} // namespace

// ================================================================== ekler
namespace attach {

namespace {

// (anahtar, filespec) çiftleri; filespec dolaylı nesne olabilir
void ciftleriAl(Document &doc, std::vector<Cift> &v)
{
    fz_context *c = C();
    muCall(c, [&] { agacTopla(c, agacBul(c, doc.pdf(), "EmbeddedFiles"), v); });
}

Attachment bilgi(fz_context *c, pdf_obj *fs, const QByteArray &anahtar)
{
    Attachment a;
    pdf_filespec_params prm{};
    muCall(c, [&] { pdf_get_filespec_params(c, fs, &prm); });
    a.name = QString::fromUtf8(prm.filename ? prm.filename : anahtar.constData());
    a.mime = QString::fromUtf8(prm.mimetype ? prm.mimetype : "");
    a.size = prm.size;
    if (prm.modified > 0)
        a.modified = QDateTime::fromSecsSinceEpoch(prm.modified);
    muCall(c, [&] { a.description = QString(); });
    const char *desc = nullptr;
    muCall(c, [&] { desc = pdf_to_text_string(c, pdf_dict_get(c, fs, PDF_NAME(Desc))); });
    if (desc)
        a.description = QString::fromUtf8(desc);
    return a;
}

} // namespace

QList<Attachment> list(const Document &doc)
{
    doc.requirePdf();
    Document &d = const_cast<Document &>(doc);
    fz_context *c = C();
    QList<Attachment> sonuc;
    std::vector<Cift> v;
    ciftleriAl(d, v);
    for (const Cift &k : v)
        if (k.deger)
            sonuc.append(bilgi(c, k.deger, k.anahtar));
    // sayfalardaki dosya eki yorumları
    const int n = doc.pageCount();
    for (int p = 0; p < n; ++p) {
        pdf_obj *sayfa = nullptr;
        muCall(c, [&] { sayfa = pdf_lookup_page_obj(c, doc.pdf(), p); });
        pdf_obj *an = nullptr;
        muCall(c, [&] { an = pdf_dict_get(c, sayfa, PDF_NAME(Annots)); });
        const int m = an ? pdf_array_len(c, an) : 0;
        for (int i = 0; i < m; ++i) {
            pdf_obj *a = pdf_array_get(c, an, i);
            bool eki = false;
            pdf_obj *fs = nullptr;
            muCall(c, [&] {
                eki = pdf_name_eq(c, pdf_dict_get(c, a, PDF_NAME(Subtype)), PDF_NAME(FileAttachment));
                fs = pdf_dict_get(c, a, PDF_NAME(FS));
            });
            if (!eki || !fs)
                continue;
            Attachment at = bilgi(c, fs, QByteArray());
            at.page = p;
            at.annotId = pdf_to_num(c, a);
            sonuc.append(at);
        }
    }
    return sonuc;
}

namespace {

pdf_obj *filespecBul(Document &doc, const Attachment &a)
{
    fz_context *c = C();
    pdf_obj *sonuc = nullptr;
    if (a.page >= 0) {
        muCall(c, [&] {
            pdf_obj *obj = pdf_load_object(c, doc.pdf(), a.annotId);
            sonuc = pdf_dict_get(c, obj, PDF_NAME(FS));
            pdf_drop_obj(c, obj);
        });
        return sonuc;
    }
    std::vector<Cift> v;
    ciftleriAl(doc, v);
    for (const Cift &k : v) {
        Attachment b = bilgi(c, k.deger, k.anahtar);
        if (b.name == a.name)
            return k.deger;
    }
    return nullptr;
}

} // namespace

QByteArray data(const Document &doc, const Attachment &a)
{
    fz_context *c = C();
    pdf_obj *fs = filespecBul(const_cast<Document &>(doc), a);
    if (!fs)
        throw MuError("Ek bulunamadı.");
    QByteArray cikti;
    fz_buffer *b = nullptr;
    muCall(c, [&] { b = pdf_load_embedded_file_contents(c, fs); });
    if (b) {
        const unsigned char *p = nullptr;
        size_t n = fz_buffer_storage(c, b, const_cast<unsigned char **>(&p));
        cikti = QByteArray(reinterpret_cast<const char *>(p), qsizetype(n));
        fz_drop_buffer(c, b);
    }
    return cikti;
}

void extract(const Document &doc, const Attachment &a, const QString &path)
{
    const QByteArray d = data(doc, a);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(d) != d.size())
        throw MuError("Dosya yazılamadı: " + path.toStdString());
}

void add(Document &doc, const QString &filePath, const QString &description)
{
    doc.requirePdf();
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        throw MuError("Dosya açılamadı: " + filePath.toStdString());
    const QByteArray icerik = f.readAll();
    const QFileInfo fi(filePath);
    const QByteArray ad = fi.fileName().toUtf8();
    const QByteArray mime = QMimeDatabase().mimeTypeForFile(fi).name().toUtf8();
    const QByteArray desc = description.toUtf8();
    doc.edit("Dosya ekle", [&] {
        fz_context *c = C();
        std::vector<Cift> eski;
        std::vector<std::pair<QByteArray, pdf_obj *>> yeni;
        muCall(c, [&] {
            fz_buffer *b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(icerik.constData()), size_t(icerik.size()));
            pdf_obj *fs = nullptr;
            fz_try(c)
            {
                fs = pdf_add_embedded_file(c, doc.pdf(), ad.constData(), mime.constData(), b,
                                           fi.birthTime().isValid() ? fi.birthTime().toSecsSinceEpoch() : -1,
                                           fi.lastModified().toSecsSinceEpoch(), 1);
                // MuPDF 1.26.10: pdf_add_embedded_file başarılı olduğunda açtığı işlemi kapatmıyor
                pdf_end_operation(c, doc.pdf());
                if (!desc.isEmpty())
                    pdf_dict_put_text_string(c, fs, PDF_NAME(Desc), desc.constData());
                // mevcut ağaçtan aynı adı çıkar, yenisini ekle
                agacTopla(c, agacBul(c, doc.pdf(), "EmbeddedFiles"), eski);
                for (const Cift &k : eski)
                    if (k.anahtar != ad)
                        yeni.emplace_back(k.anahtar, pdf_keep_obj(c, k.deger));
                yeni.emplace_back(ad, pdf_keep_obj(c, fs));
                fz_try(c) agacYaz(c, doc.pdf(), "EmbeddedFiles", yeni);
                fz_always(c)
                    for (auto &p : yeni)
                        pdf_drop_obj(c, p.second);
                fz_catch(c) fz_rethrow(c);
            }
            fz_always(c)
            {
                pdf_drop_obj(c, fs);
                fz_drop_buffer(c, b);
            }
            fz_catch(c) fz_rethrow(c);
        });
    });
}

void remove(Document &doc, const Attachment &a)
{
    doc.requirePdf();
    doc.edit("Eki sil", [&] {
        fz_context *c = C();
        if (a.page >= 0) {
            muCall(c, [&] {
                pdf_obj *sayfa = pdf_lookup_page_obj(c, doc.pdf(), a.page);
                pdf_obj *an = pdf_dict_get(c, sayfa, PDF_NAME(Annots));
                for (int i = pdf_array_len(c, an) - 1; i >= 0; --i)
                    if (pdf_to_num(c, pdf_array_get(c, an, i)) == a.annotId)
                        pdf_array_delete(c, an, i);
            });
            return;
        }
        std::vector<Cift> eski;
        muCall(c, [&] { agacTopla(c, agacBul(c, doc.pdf(), "EmbeddedFiles"), eski); });
        std::vector<std::pair<QByteArray, pdf_obj *>> yeni;
        muCall(c, [&] {
            for (const Cift &k : eski) {
                pdf_filespec_params prm{};
                pdf_get_filespec_params(c, k.deger, &prm);
                if (QString::fromUtf8(prm.filename ? prm.filename : k.anahtar.constData()) != a.name)
                    yeni.emplace_back(k.anahtar, pdf_keep_obj(c, k.deger));
            }
            fz_try(c) agacYaz(c, doc.pdf(), "EmbeddedFiles", yeni);
            fz_always(c)
                for (auto &p : yeni)
                    pdf_drop_obj(c, p.second);
            fz_catch(c) fz_rethrow(c);
        });
    });
}

} // namespace attach

// ================================================================== katmanlar
namespace layers {

int count(const Document &doc)
{
    if (!doc.isPdf())
        return 0;
    int n = 0;
    muCall(C(), [&] { n = pdf_count_layers(C(), doc.pdf()); });
    return n;
}

QList<Layer> list(const Document &doc)
{
    QList<Layer> sonuc;
    if (!doc.isPdf())
        return sonuc;
    fz_context *c = C();
    int n = 0;
    muCall(c, [&] { n = pdf_count_layer_config_ui(c, doc.pdf()); });
    for (int i = 0; i < n; ++i) {
        pdf_layer_config_ui u{};
        muCall(c, [&] { pdf_layer_config_ui_info(c, doc.pdf(), i, &u); });
        Layer l;
        l.ui = i;
        l.name = QString::fromUtf8(u.text ? u.text : "");
        l.depth = u.depth;
        l.checkable = u.type != PDF_LAYER_UI_LABEL;
        l.visible = u.selected != 0;
        l.locked = u.locked != 0;
        sonuc.append(l);
    }
    return sonuc;
}

void setVisible(Document &doc, int ui, bool visible)
{
    doc.requirePdf();
    doc.edit("Katman görünürlüğü", [&] {
        fz_context *c = C();
        muCall(c, [&] {
            if (visible)
                pdf_select_layer_config_ui(c, doc.pdf(), ui);
            else
                pdf_deselect_layer_config_ui(c, doc.pdf(), ui);
            pdf_set_layer_config_as_default(c, doc.pdf());
        });
        doc.bump();
    });
}

namespace {
void tumu(Document &doc, bool goster)
{
    doc.requirePdf();
    doc.edit(goster ? "Tüm katmanlar görünür" : "Tüm katmanlar gizli", [&] {
        fz_context *c = C();
        muCall(c, [&] {
            const int n = pdf_count_layers(c, doc.pdf());
            for (int i = 0; i < n; ++i)
                pdf_enable_layer(c, doc.pdf(), i, goster ? 1 : 0);
            pdf_set_layer_config_as_default(c, doc.pdf());
        });
        doc.bump();
    });
}
} // namespace

void showAll(Document &doc) { tumu(doc, true); }
void hideAll(Document &doc) { tumu(doc, false); }

} // namespace layers

// ================================================================== belge betikleri
namespace docjs {

QString triggerName(Script::Trigger t)
{
    switch (t) {
    case Script::Document: return QStringLiteral("Belge betiği");
    case Script::OpenAction: return QStringLiteral("Belge açılırken");
    case Script::BeforeClose: return QStringLiteral("Kapatmadan önce");
    case Script::BeforeSave: return QStringLiteral("Kaydetmeden önce");
    case Script::AfterSave: return QStringLiteral("Kaydettikten sonra");
    case Script::BeforePrint: return QStringLiteral("Yazdırmadan önce");
    case Script::AfterPrint: return QStringLiteral("Yazdırdıktan sonra");
    }
    return {};
}

namespace {

const char *aaAnahtar(Script::Trigger t)
{
    switch (t) {
    case Script::BeforeClose: return "WC";
    case Script::BeforeSave: return "WS";
    case Script::AfterSave: return "DS";
    case Script::BeforePrint: return "WP";
    case Script::AfterPrint: return "DP";
    default: return nullptr;
    }
}

QString jsOku(fz_context *c, pdf_obj *eylem)
{
    QString kod;
    muCall(c, [&] {
        pdf_obj *js = pdf_dict_get(c, eylem, PDF_NAME(JS));
        if (pdf_is_stream(c, js)) {
            fz_buffer *b = pdf_load_stream(c, js);
            const unsigned char *p = nullptr;
            size_t n = fz_buffer_storage(c, b, const_cast<unsigned char **>(&p));
            kod = QString::fromUtf8(reinterpret_cast<const char *>(p), qsizetype(n));
            fz_drop_buffer(c, b);
        } else if (js) {
            kod = QString::fromUtf8(pdf_to_text_string(c, js));
        }
    });
    return kod;
}

pdf_obj *eylemOlustur(fz_context *c, pdf_document *d, const QByteArray &kod)
{
    pdf_obj *e = pdf_new_dict(c, d, 3);
    fz_try(c)
    {
        pdf_dict_put(c, e, PDF_NAME(S), PDF_NAME(JavaScript));
        pdf_dict_put_text_string(c, e, PDF_NAME(JS), kod.constData());
    }
    fz_catch(c)
    {
        pdf_drop_obj(c, e);
        fz_rethrow(c);
    }
    return e;
}

} // namespace

QList<Script> list(const Document &doc)
{
    QList<Script> sonuc;
    if (!doc.isPdf())
        return sonuc;
    fz_context *c = C();
    pdf_obj *kok = nullptr;
    muCall(c, [&] { kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root)); });
    std::vector<Cift> v;
    muCall(c, [&] { agacTopla(c, agacBul(c, doc.pdf(), "JavaScript"), v); });
    for (const Cift &k : v) {
        Script s;
        s.trigger = Script::Document;
        s.name = QString::fromUtf8(k.anahtar);
        s.code = jsOku(c, k.deger);
        sonuc.append(s);
    }
    pdf_obj *oa = nullptr;
    muCall(c, [&] { oa = pdf_dict_gets(c, kok, "OpenAction"); });
    if (oa && pdf_is_dict(c, oa)) {
        bool js = false;
        muCall(c, [&] { js = pdf_name_eq(c, pdf_dict_get(c, oa, PDF_NAME(S)), PDF_NAME(JavaScript)); });
        if (js) {
            Script s;
            s.trigger = Script::OpenAction;
            s.code = jsOku(c, oa);
            sonuc.append(s);
        }
    }
    pdf_obj *aa = nullptr;
    muCall(c, [&] { aa = pdf_dict_get(c, kok, PDF_NAME(AA)); });
    if (aa)
        for (Script::Trigger t : {Script::BeforeClose, Script::BeforeSave, Script::AfterSave, Script::BeforePrint, Script::AfterPrint}) {
            pdf_obj *e = nullptr;
            muCall(c, [&] { e = pdf_dict_gets(c, aa, aaAnahtar(t)); });
            if (e) {
                Script s;
                s.trigger = t;
                s.code = jsOku(c, e);
                sonuc.append(s);
            }
        }
    return sonuc;
}

void set(Document &doc, const Script &s)
{
    doc.requirePdf();
    const QByteArray kod = s.code.toUtf8(), ad = s.name.toUtf8();
    if (s.trigger == Script::Document && ad.isEmpty())
        throw MuError("Betik adı boş olamaz.");
    doc.edit("Belge betiği", [&] {
        fz_context *c = C();
        std::vector<Cift> eski;
        std::vector<std::pair<QByteArray, pdf_obj *>> yeni;
        muCall(c, [&] {
            pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
            pdf_obj *e = eylemOlustur(c, doc.pdf(), kod);
            fz_try(c)
            {
                if (s.trigger == Script::Document) {
                    agacTopla(c, agacBul(c, doc.pdf(), "JavaScript"), eski);
                    for (const Cift &k : eski)
                        if (k.anahtar != ad)
                            yeni.emplace_back(k.anahtar, pdf_keep_obj(c, k.deger));
                    yeni.emplace_back(ad, pdf_keep_obj(c, e));
                    fz_try(c) agacYaz(c, doc.pdf(), "JavaScript", yeni);
                    fz_always(c)
                        for (auto &p : yeni)
                            pdf_drop_obj(c, p.second);
                    fz_catch(c) fz_rethrow(c);
                } else if (s.trigger == Script::OpenAction) {
                    pdf_dict_puts(c, kok, "OpenAction", e);
                } else {
                    pdf_obj *aa = pdf_dict_get(c, kok, PDF_NAME(AA));
                    if (!aa) {
                        pdf_dict_put_dict(c, kok, PDF_NAME(AA), 4);
                        aa = pdf_dict_get(c, kok, PDF_NAME(AA));
                    }
                    pdf_dict_puts(c, aa, aaAnahtar(s.trigger), e);
                }
            }
            fz_always(c) pdf_drop_obj(c, e);
            fz_catch(c) fz_rethrow(c);
        });
    });
}

void remove(Document &doc, const Script &s)
{
    doc.requirePdf();
    const QByteArray ad = s.name.toUtf8();
    doc.edit("Betiği sil", [&] {
        fz_context *c = C();
        std::vector<Cift> eski;
        std::vector<std::pair<QByteArray, pdf_obj *>> yeni;
        muCall(c, [&] {
            pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
            if (s.trigger == Script::Document) {
                agacTopla(c, agacBul(c, doc.pdf(), "JavaScript"), eski);
                for (const Cift &k : eski)
                    if (k.anahtar != ad)
                        yeni.emplace_back(k.anahtar, pdf_keep_obj(c, k.deger));
                fz_try(c) agacYaz(c, doc.pdf(), "JavaScript", yeni);
                fz_always(c)
                    for (auto &p : yeni)
                        pdf_drop_obj(c, p.second);
                fz_catch(c) fz_rethrow(c);
            } else if (s.trigger == Script::OpenAction) {
                pdf_dict_dels(c, kok, "OpenAction");
            } else {
                pdf_obj *aa = pdf_dict_get(c, kok, PDF_NAME(AA));
                if (aa)
                    pdf_dict_dels(c, aa, aaAnahtar(s.trigger));
            }
        });
    });
}

} // namespace docjs
} // namespace pa

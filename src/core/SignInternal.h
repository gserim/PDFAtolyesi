#pragma once
// İmza modülünün iç yardımcıları (Signatures.cpp ve SignLtv.cpp paylaşır).
#include <QFileInfo>

#include "core/Document.h"
#include "core/MuContext.h"
#include "core/Signatures.h"

namespace pa::sig::detail {

inline fz_context *C() { return ctx(); }

// MuPDF değişiklik işlemi içinde çalıştırır (günlük açıkken nesne değiştirmek için gerekli)
template <class F> inline void islemIcinde(pdf_document *pdf, const char *ad, F &&f)
{
    fz_context *c = C();
    muCall([&] {
        pdf_begin_operation(c, pdf, ad);
        fz_try(c)
        {
            f();
            pdf_end_operation(c, pdf);
        }
        fz_catch(c)
        {
            pdf_abandon_operation(c, pdf);
            fz_rethrow(c);
        }
    });
}

// İmza alanının V sözlüğü Type /DocTimeStamp ise belge zaman damgasıdır (MuPDF bunu 'imzasız' sayar)
inline bool belgeZamanDamgasi(pdf_annot *w)
{
    fz_context *c = C();
    bool r = false;
    muCall([&] {
        pdf_obj *v = pdf_dict_get_inheritable(c, pdf_annot_obj(c, w), PDF_NAME(V));
        if (pdf_is_dict(c, v)) {
            const char *t = pdf_to_name(c, pdf_dict_get(c, v, PDF_NAME(Type)));
            r = t && strcmp(t, "DocTimeStamp") == 0;
        }
    });
    return r;
}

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

inline pdf_annot *alanBul(pdf_page *p, int id)
{
    pdf_annot *sonuc = nullptr;
    muCall([&] {
        for (pdf_annot *w = pdf_first_widget(C(), p); w; w = pdf_next_widget(C(), w))
            if (pdf_to_num(C(), pdf_annot_obj(C(), w)) == id)
                sonuc = w;
    });
    if (!sonuc)
        throw MuError("İmza alanı bulunamadı.");
    return sonuc;
}

// İmzalanmış belgeyi yazar: mümkünse artımlı (önceki imzaları korur)
inline void imzaliKaydet(Document &doc, const QString &outPath)
{
    fz_context *c = C();
    pdf_document *pdf = doc.pdf();
    int artimli = 0;
    muCall([&] { artimli = pdf_can_be_saved_incrementally(c, pdf); });
    const bool dosyaVar = !doc.path().isEmpty() && QFileInfo::exists(doc.path());
    pdf_write_options o = pdf_default_write_options;
    if (artimli && dosyaVar) {
        o.do_incremental = 1;
    } else {
        o.do_incremental = 0;
        o.do_garbage = 0;
        o.do_compress = 1;
    }
    const QByteArray yol = QFileInfo(outPath).absoluteFilePath().toUtf8();
    muCall([&] { pdf_save_document(c, pdf, yol.constData(), &o); });
}


} // namespace pa::sig::detail

#include <QCryptographicHash>
#include "core/Der.h"

namespace pa::sig::detail {

struct Dss {
    QList<QByteArray> certs, ocsps, crls;
};

// Belgenin DSS sözlüğündeki doğrulama bilgilerini okur
Dss readDss(const Document &doc);
// CMS imzasını çözüp rapor alanlarını doldurur (imzacı sertifika, algoritma, zaman damgası, LTV)
void analyzeSignature(const QByteArray &cmsDer, const Dss &dss, SigStatus &st);
// Belge zaman damgası alanını doğrular; signedBytes: ByteRange'in kapsadığı baytlar
void analyzeDocTimestamp(const QByteArray &cmsDer, const QByteArray &signedBytes, SigStatus &st);
QString certifyText(int level);

} // namespace pa::sig::detail

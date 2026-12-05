#include "core/Signatures.h"

#include <QBuffer>
#include <QFileInfo>

#include "core/Document.h"
#include "core/SignPlatform.h"

namespace pa::sig {

QString CertInfo::displayName() const
{
    QString s = subject;
    if (validTo.isValid())
        s += QStringLiteral("  (son geçerlilik: %1)").arg(validTo.toLocalTime().toString(QStringLiteral("dd.MM.yyyy")));
    if (smartCard)
        s += QStringLiteral("  [akıllı kart]");
    return s;
}

namespace platform {

size_t derLength(const unsigned char *p, size_t n)
{
    if (n < 2 || p[0] != 0x30)
        return n;
    size_t uz = 0, bas = 2;
    if (p[1] < 0x80) {
        uz = p[1];
    } else {
        const int k = p[1] & 0x7f;
        if (k < 1 || k > 4 || size_t(2 + k) > n)
            return n;
        for (int i = 0; i < k; ++i)
            uz = (uz << 8) | p[2 + i];
        bas = size_t(2 + k);
    }
    return qMin(n, bas + uz);
}

pdf_pkcs7_distinguished_name *makeDn(fz_context *c, const QString &cn, const QString &o, const QString &ou,
                                     const QString &email, const QString &cc)
{
    const QByteArray a = cn.toUtf8(), b = o.toUtf8(), d = ou.toUtf8(), e = email.toUtf8(), f = cc.toUtf8();
    pdf_pkcs7_distinguished_name *dn = nullptr;
    fz_try(c)
    {
        dn = static_cast<pdf_pkcs7_distinguished_name *>(fz_malloc(c, sizeof *dn));
        memset(dn, 0, sizeof *dn);
        dn->cn = fz_strdup(c, a.constData());
        dn->o = fz_strdup(c, b.constData());
        dn->ou = fz_strdup(c, d.constData());
        dn->email = fz_strdup(c, e.constData());
        dn->c = fz_strdup(c, f.constData());
    }
    fz_catch(c)
    {
        if (dn)
            pdf_signature_drop_distinguished_name(c, dn);
        return nullptr;
    }
    return dn;
}

QByteArray readAll(fz_context *c, fz_stream *in)
{
    fz_buffer *buf = nullptr;
    muCall(c, [&] { buf = fz_read_all(c, in, 65536); });
    unsigned char *veri = nullptr;
    const size_t n = fz_buffer_storage(c, buf, &veri);
    QByteArray b(reinterpret_cast<const char *>(veri), qsizetype(n));
    fz_drop_buffer(c, buf);
    return b;
}

} // namespace platform

bool supported() { return platform::supported(); }
QList<CertInfo> storeCertificates() { return platform::storeCertificates(); }
CertInfo pfxInfo(const QString &path, const QString &password) { return platform::pfxInfo(path, password); }

void createSelfSigned(const QString &pfxPath, const QString &password, const QString &commonName, const QString &organization,
                      const QString &email, int years)
{
    if (commonName.trimmed().isEmpty())
        throw MuError("Sertifika için ad gerekli.");
    platform::createSelfSigned(pfxPath, password, commonName.trimmed(), organization.trimmed(), email.trimmed(), qMax(1, years));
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

pdf_annot *alanBul(pdf_page *p, int id)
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
void imzaliKaydet(Document &doc, const QString &outPath)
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

QString hataMetni(pdf_signature_error e, bool sertifika)
{
    switch (e) {
    case PDF_SIGNATURE_ERROR_OKAY: return sertifika ? QStringLiteral("Sertifika geçerli ve güvenilir.") : QStringLiteral("İmzadan sonra belge değiştirilmemiş.");
    case PDF_SIGNATURE_ERROR_NO_SIGNATURES: return QStringLiteral("İmza bulunamadı.");
    case PDF_SIGNATURE_ERROR_NO_CERTIFICATE: return QStringLiteral("İmzada sertifika yok.");
    case PDF_SIGNATURE_ERROR_DIGEST_FAILURE: return QStringLiteral("Belge imzadan sonra DEĞİŞTİRİLMİŞ ya da imza bozuk.");
    case PDF_SIGNATURE_ERROR_SELF_SIGNED: return QStringLiteral("Kendinden imzalı sertifika (kimlik doğrulanamaz).");
    case PDF_SIGNATURE_ERROR_SELF_SIGNED_IN_CHAIN: return QStringLiteral("Sertifika zincirinde kendinden imzalı sertifika var.");
    case PDF_SIGNATURE_ERROR_NOT_TRUSTED: return QStringLiteral("Sertifika güvenilir bir kök sertifikaya bağlanamadı.");
    case PDF_SIGNATURE_ERROR_NOT_SIGNED: return QStringLiteral("Alan imzalanmamış.");
    default: return QStringLiteral("Bilinmeyen doğrulama hatası.");
    }
}

QDateTime pdfTarihi(const char *s)
{
    if (!s || !*s)
        return {};
    int64_t t = 0;
    fz_try(C()) { t = pdf_parse_date(C(), s); }
    fz_catch(C()) { t = 0; }
    return t > 0 ? QDateTime::fromSecsSinceEpoch(t) : QDateTime();
}

} // namespace

void signField(Document &doc, int page, int widgetId, const SignerSource &src, const SignOptions &opt, const QString &outPath)
{
    doc.requirePdf();
    if (!platform::supported())
        throw MuError("Bu derlemede dijital imza desteklenmiyor.");
    pdf_pkcs7_signer *imzalayici = platform::makeSigner(src, opt);
    fz_context *c = C();
    fz_image *resim = nullptr;
    try {
        if (!opt.graphic.isNull()) {
            QByteArray png;
            QBuffer b(&png);
            b.open(QIODevice::WriteOnly);
            opt.graphic.save(&b, "PNG");
            fz_buffer *buf = nullptr;
            try {
                muCall([&] {
                    buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(png.constData()), size_t(png.size()));
                    resim = fz_new_image_from_buffer(c, buf);
                });
            } catch (...) {
                fz_drop_buffer(c, buf);
                throw;
            }
            fz_drop_buffer(c, buf);
        }
        int bayrak = 0;
        if (opt.showLabels) bayrak |= PDF_SIGNATURE_SHOW_LABELS;
        if (opt.showDn) bayrak |= PDF_SIGNATURE_SHOW_DN;
        if (opt.showDate) bayrak |= PDF_SIGNATURE_SHOW_DATE;
        if (opt.showName) bayrak |= PDF_SIGNATURE_SHOW_TEXT_NAME;
        if (resim)
            bayrak &= ~PDF_SIGNATURE_SHOW_GRAPHIC_NAME;
        else if (opt.showName)
            bayrak |= PDF_SIGNATURE_SHOW_GRAPHIC_NAME;
        const QByteArray neden = opt.reason.toUtf8(), yer = opt.location.toUtf8();
        {
            Sayfa s(doc, page);
            pdf_annot *w = alanBul(s.p, widgetId);
            int imzali = 0;
            muCall([&] { imzali = pdf_widget_is_signed(c, w); });
            if (imzali)
                throw MuError("Bu alan zaten imzalanmış.");
            muCall([&] {
                pdf_sign_signature(c, w, imzalayici, bayrak, resim, neden.isEmpty() ? nullptr : neden.constData(),
                                   yer.isEmpty() ? nullptr : yer.constData());
                // Not: neden ve yer imza görünümüne yazılır. MuPDF 1.26, imza sözlüğü (V) imzalamadan
                // sonra değiştirilirse imzayı tamamlamadığı için /Reason ve /Location eklenmez.
            });
        }
        imzaliKaydet(doc, outPath);
    } catch (...) {
        fz_drop_image(c, resim);
        pdf_drop_signer(c, imzalayici);
        throw;
    }
    fz_drop_image(c, resim);
    pdf_drop_signer(c, imzalayici);
    doc.setModified(false);
    doc.bump();
}

void signNew(Document &doc, int page, QRectF rect, const SignerSource &src, const SignOptions &opt, const QString &outPath)
{
    doc.requirePdf();
    int id = 0;
    {
        Sayfa s(doc, page);
        fz_context *c = C();
        char ad[64];
        muCall([&] { pdf_create_field_name(c, doc.pdf(), "Imza", ad, sizeof ad); });
        const fz_rect r = fz_make_rect(float(rect.left()), float(rect.top()), float(rect.right()), float(rect.bottom()));
        pdf_annot *w = nullptr;
        muCall([&] {
            w = pdf_create_signature_widget(c, s.p, ad);
            pdf_set_annot_rect(c, w, r);
            pdf_update_annot(c, w);
            id = pdf_to_num(c, pdf_annot_obj(c, w));
            pdf_drop_annot(c, w);
        });
    }
    doc.bump();
    signField(doc, page, id, src, opt, outPath);
}

QList<SigStatus> verifyAll(const Document &doc)
{
    QList<SigStatus> l;
    if (!doc.isPdf())
        return l;
    fz_context *c = C();
    pdf_pkcs7_verifier *v = nullptr;
    if (platform::supported()) {
        try {
            v = platform::makeVerifier();
        } catch (const std::exception &) {
            v = nullptr;
        }
    }
    for (int i = 0; i < doc.pageCount(); ++i) {
        Sayfa s(doc, i);
        QList<pdf_annot *> imzalar;
        muCall([&] {
            for (pdf_annot *w = pdf_first_widget(c, s.p); w; w = pdf_next_widget(c, w))
                if (pdf_widget_type(c, w) == PDF_WIDGET_TYPE_SIGNATURE)
                    imzalar.append(w);
        });
        for (pdf_annot *w : imzalar) {
            SigStatus st;
            st.page = i;
            char *ad = nullptr;
            int imzali = 0, degisti = 0;
            const char *tarih = nullptr, *neden = nullptr, *yer = nullptr;
            pdf_signature_error de = PDF_SIGNATURE_ERROR_UNKNOWN, ce = PDF_SIGNATURE_ERROR_UNKNOWN;
            char *dnMetni = nullptr;
            pdf_pkcs7_distinguished_name *dn = nullptr;
            bool damga = false;
            muCall([&] {
                pdf_obj *o = pdf_annot_obj(c, w);
                st.id = pdf_to_num(c, o);
                ad = pdf_load_field_name(c, o);
                imzali = pdf_widget_is_signed(c, w);
                if (!imzali)
                    return;
                pdf_obj *deger = pdf_dict_get_inheritable(c, o, PDF_NAME(V));
                tarih = pdf_dict_get_text_string(c, deger, PDF_NAME(M));
                neden = pdf_dict_get_text_string(c, deger, PDF_NAME(Reason));
                yer = pdf_dict_get_text_string(c, deger, PDF_NAME(Location));
                degisti = pdf_signature_incremental_change_since_signing(c, doc.pdf(), o);
                // zaman damgası belirteci OID'si (1.2.840.113549.1.9.16.2.14)
                pdf_obj *icerik = pdf_dict_get(c, deger, PDF_NAME(Contents));
                const unsigned char oid[] = {0x06, 0x0B, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x10, 0x02, 0x0E};
                const char *bayt = pdf_to_str_buf(c, icerik);
                const size_t uz = pdf_to_str_len(c, icerik);
                for (size_t k = 0; k + sizeof oid <= uz && !damga; ++k)
                    if (memcmp(bayt + k, oid, sizeof oid) == 0)
                        damga = true;
                if (v) {
                    de = pdf_check_widget_digest(c, v, w);
                    ce = pdf_check_widget_certificate(c, v, w);
                    dn = pdf_signature_get_widget_signatory(c, v, w);
                    if (dn)
                        dnMetni = pdf_signature_format_distinguished_name(c, dn);
                }
            });
            st.field = QString::fromUtf8(ad ? ad : "");
            fz_free(c, ad);
            st.isSigned = imzali;
            if (imzali) {
                st.date = pdfTarihi(tarih);
                st.reason = QString::fromUtf8(neden ? neden : "");
                st.location = QString::fromUtf8(yer ? yer : "");
                st.changedAfter = degisti;
                st.hasTimestamp = damga;
                if (dn && dn->cn)
                    st.signer = QString::fromUtf8(dn->cn);
                else if (dnMetni)
                    st.signer = QString::fromUtf8(dnMetni);
                st.digestOk = de == PDF_SIGNATURE_ERROR_OKAY;
                st.certOk = ce == PDF_SIGNATURE_ERROR_OKAY;
                st.digestText = v ? hataMetni(de, false) : QStringLiteral("Doğrulama bu derlemede yok.");
                st.certText = v ? hataMetni(ce, true) : QString();
                if (st.changedAfter && st.digestOk)
                    st.digestText = QStringLiteral("İmzalanan sürüm bozulmamış; ancak imzadan sonra belgeye ekleme yapılmış.");
            } else {
                st.digestText = QStringLiteral("İmzalanmamış alan.");
            }
            fz_free(c, dnMetni);
            if (dn)
                pdf_signature_drop_distinguished_name(c, dn);
            l.append(st);
        }
    }
    if (v)
        pdf_drop_verifier(c, v);
    return l;
}

void clearSignature(Document &doc, int page, int widgetId)
{
    doc.edit("İmzayı temizle", [&] {
        Sayfa s(doc, page);
        pdf_annot *w = alanBul(s.p, widgetId);
        muCall([&] {
            // imzalanan alanlar salt okunur işaretlenir; temizlemek için kaldır
            pdf_obj *o = pdf_annot_obj(C(), w);
            pdf_dict_put_int(C(), o, PDF_NAME(Ff), pdf_field_flags(C(), o) & ~PDF_FIELD_IS_READ_ONLY);
            pdf_dict_del(C(), o, PDF_NAME(Lock));
            pdf_clear_signature(C(), w);
        });
    });
}

int clearAll(Document &doc)
{
    int adet = 0;
    doc.edit("Tüm imzaları temizle", [&] {
        for (const SigStatus &st : verifyAll(doc))
            if (st.isSigned) {
                Sayfa s(doc, st.page);
                pdf_annot *w = alanBul(s.p, st.id);
                muCall([&] {
                    pdf_obj *o = pdf_annot_obj(C(), w);
                    pdf_dict_put_int(C(), o, PDF_NAME(Ff), pdf_field_flags(C(), o) & ~PDF_FIELD_IS_READ_ONLY);
                    pdf_dict_del(C(), o, PDF_NAME(Lock));
                    pdf_clear_signature(C(), w);
                });
                ++adet;
            }
    });
    return adet;
}

} // namespace pa::sig

#include "core/Signatures.h"

#include <QBuffer>
#include <QFileInfo>

#include "core/Document.h"
#include "core/SignInternal.h"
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

using namespace detail;

int imzaSayisi(const Document &doc)
{
    int n = 0;
    fz_context *c = C();
    for (int i = 0; i < doc.pageCount(); ++i) {
        Sayfa s(doc, i);
        muCall([&] {
            for (pdf_annot *w = pdf_first_widget(c, s.p); w; w = pdf_next_widget(c, w))
                if (pdf_widget_type(c, w) == PDF_WIDGET_TYPE_SIGNATURE && pdf_widget_is_signed(c, w))
                    ++n;
        });
    }
    return n;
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
        const int sertifikala = opt.certify >= 1 && opt.certify <= 3 ? opt.certify : 0;
        if (sertifikala && imzaSayisi(doc) > 0)
            throw MuError("Sertifikalama imzası belgedeki ilk imza olmalı; bu belgede zaten imza var.");
        {
            Sayfa s(doc, page);
            pdf_annot *w = alanBul(s.p, widgetId);
            int imzali = 0;
            muCall([&] { imzali = pdf_widget_is_signed(c, w); });
            if (imzali)
                throw MuError("Bu alan zaten imzalanmış.");
            if (sertifikala) // form doldurmaya izin veren düzeylerde alanlar kilitlenmemeli
                islemIcinde(doc.pdf(), "Kilidi kaldır", [&] { pdf_dict_del(c, pdf_annot_obj(c, w), PDF_NAME(Lock)); });
            muCall([&] {
                pdf_begin_operation(c, doc.pdf(), "İmzala");
                fz_try(c)
                {
                pdf_sign_signature(c, w, imzalayici, bayrak, resim, neden.isEmpty() ? nullptr : neden.constData(),
                                   yer.isEmpty() ? nullptr : yer.constData());
                pdf_obj *wo = pdf_annot_obj(c, w);
                pdf_obj *v = pdf_dict_get(c, wo, PDF_NAME(V));
                // MuPDF imzadan sonraki her değişiklik için yeni artım bölümü açar; bu değişiklikler imzayla
                // aynı bölümde kalmalı (aksi hâlde ByteRange bozulur). Anahtarlar Contents/Filter sırasını
                // bozmamak için sona eklenir; silme işlemi sırayı değiştirdiğinden Reference yerinde değiştirilir.
                doc.pdf()->disallow_new_increments = 1;
                if (neden.size())
                    pdf_dict_put_text_string(c, v, PDF_NAME(Reason), neden.constData());
                if (yer.size())
                    pdf_dict_put_text_string(c, v, PDF_NAME(Location), yer.constData());
                if (sertifikala) {
                    pdf_obj *dizi = pdf_new_array(c, doc.pdf(), 1);
                    pdf_dict_put_drop(c, v, PDF_NAME(Reference), dizi); // yerinde değiştirir
                    pdf_obj *r = pdf_array_push_dict(c, dizi, 5);
                    pdf_dict_put(c, r, PDF_NAME(Type), PDF_NAME(SigRef));
                    pdf_dict_put(c, r, PDF_NAME(TransformMethod), PDF_NAME(DocMDP));
                    pdf_dict_put(c, r, PDF_NAME(Data), pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root)));
                    pdf_obj *tp = pdf_dict_put_dict(c, r, PDF_NAME(TransformParams), 3);
                    pdf_dict_put(c, tp, PDF_NAME(Type), PDF_NAME(TransformParams));
                    pdf_dict_put_int(c, tp, PDF_NAME(P), sertifikala);
                    pdf_dict_put(c, tp, PDF_NAME(V), PDF_NAME(1_2));
                    pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
                    pdf_obj *perms = pdf_dict_get(c, kok, PDF_NAME(Perms));
                    if (!pdf_is_dict(c, perms))
                        perms = pdf_dict_put_dict(c, kok, PDF_NAME(Perms), 1);
                    pdf_dict_put(c, perms, PDF_NAME(DocMDP), pdf_dict_get(c, wo, PDF_NAME(V)));
                }
                doc.pdf()->disallow_new_increments = 0;
                pdf_end_operation(c, doc.pdf());
                }
                fz_catch(c)
                {
                    doc.pdf()->disallow_new_increments = 0;
                    pdf_abandon_operation(c, doc.pdf());
                    fz_rethrow(c);
                }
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
    if (opt.certify >= 1 && opt.certify <= 3 && imzaSayisi(doc) > 0)
        throw MuError("Sertifikalama imzası belgedeki ilk imza olmalı; bu belgede zaten imza var.");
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
    const Dss dss = readDss(doc);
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
            int sertifikaDuzeyi = 0;
            bool zamanDamgasiAlani = false;
            const char *icerikBayt = nullptr;
            size_t icerikUz = 0;
            fz_buffer *imzaliBaytlar = nullptr;
            char altBicim[64] = {0};
            muCall([&] {
                pdf_obj *o = pdf_annot_obj(c, w);
                st.id = pdf_to_num(c, o);
                ad = pdf_load_field_name(c, o);
                imzali = pdf_widget_is_signed(c, w);
                if (!imzali && belgeZamanDamgasi(w))
                    imzali = 1;
                if (!imzali)
                    return;
                pdf_obj *deger = pdf_dict_get_inheritable(c, o, PDF_NAME(V));
                tarih = pdf_dict_get_text_string(c, deger, PDF_NAME(M));
                neden = pdf_dict_get_text_string(c, deger, PDF_NAME(Reason));
                yer = pdf_dict_get_text_string(c, deger, PDF_NAME(Location));
                degisti = pdf_signature_incremental_change_since_signing(c, doc.pdf(), o);
                if (!degisti && belgeZamanDamgasi(w)) {
                    // MuPDF bu alanı 'imzasız' saydığından aralık sonunu kendimiz karşılaştırırız
                    int64_t son = 0;
                    pdf_obj *br = pdf_dict_getl(c, o, PDF_NAME(V), PDF_NAME(ByteRange), NULL);
                    const int n = pdf_array_len(c, br);
                    if (n >= 2)
                        son = pdf_array_get_int(c, br, n - 2) + pdf_array_get_int(c, br, n - 1);
                    degisti = doc.pdf()->file_size > son || doc.pdf()->num_incremental_sections > 0;
                }
                // zaman damgası belirteci OID'si (1.2.840.113549.1.9.16.2.14)
                pdf_obj *icerik = pdf_dict_get(c, deger, PDF_NAME(Contents));
                const unsigned char oid[] = {0x06, 0x0B, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x10, 0x02, 0x0E};
                const char *bayt = pdf_to_str_buf(c, icerik);
                const size_t uz = pdf_to_str_len(c, icerik);
                icerikBayt = bayt;
                icerikUz = uz;
                const char *tur = pdf_to_name(c, pdf_dict_get(c, deger, PDF_NAME(Type)));
                zamanDamgasiAlani = tur && strcmp(tur, "DocTimeStamp") == 0;
                const char *alt = pdf_to_name(c, pdf_dict_get(c, deger, PDF_NAME(SubFilter)));
                if (alt)
                    fz_strlcpy(altBicim, alt, sizeof altBicim);
                pdf_obj *basvurular = pdf_dict_get(c, deger, PDF_NAME(Reference));
                for (int r = 0; r < pdf_array_len(c, basvurular); ++r) {
                    pdf_obj *b = pdf_array_get(c, basvurular, r);
                    if (pdf_dict_get(c, b, PDF_NAME(TransformMethod)) == PDF_NAME(DocMDP)) {
                        pdf_obj *pp = pdf_dict_getl(c, b, PDF_NAME(TransformParams), PDF_NAME(P), NULL);
                        sertifikaDuzeyi = pp ? pdf_to_int(c, pp) : 2;
                        if (sertifikaDuzeyi < 1 || sertifikaDuzeyi > 3)
                            sertifikaDuzeyi = 2;
                    }
                }
                if (zamanDamgasiAlani) {
                    fz_stream *hs = pdf_signature_hash_bytes(c, doc.pdf(), o);
                    fz_try(c) imzaliBaytlar = fz_read_all(c, hs, 65536);
                    fz_always(c) fz_drop_stream(c, hs);
                    fz_catch(c) fz_rethrow(c);
                }
                for (size_t k = 0; k + sizeof oid <= uz && !damga; ++k)
                    if (memcmp(bayt + k, oid, sizeof oid) == 0)
                        damga = true;
                if (v && !zamanDamgasiAlani) {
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
            } else {
                st.digestText = QStringLiteral("İmzalanmamış alan.");
            }
            if (imzali) {
                st.subFilter = QString::fromLatin1(altBicim);
                st.certifyLevel = sertifikaDuzeyi;
                const QByteArray cms(icerikBayt, qsizetype(icerikUz));
                if (zamanDamgasiAlani) {
                    unsigned char *veri = nullptr;
                    const size_t n = imzaliBaytlar ? fz_buffer_storage(c, imzaliBaytlar, &veri) : 0;
                    analyzeDocTimestamp(cms, QByteArray(reinterpret_cast<const char *>(veri), qsizetype(n)), st);
                    st.date = st.timestampTime;
                } else {
                    analyzeSignature(cms, dss, st);
                    if (st.certifyLevel && st.changedAfter && st.digestOk && st.certifyLevel == 1)
                        st.digestText = QStringLiteral("İmzalanan sürüm bozulmamış; ancak sertifikalı belgeye (izin düzeyi 1) imzadan sonra ekleme yapılmış. "
                                                       "Eklenen yalnızca doğrulama bilgisi ya da zaman damgası olabilir; aksi hâlde izne aykırı değişikliktir.");
                    else if (st.changedAfter && st.digestOk)
                        st.digestText = QStringLiteral("İmzalanan sürüm bozulmamış; ancak imzadan sonra belgeye ekleme yapılmış (başka imza, "
                                                       "form doldurma, açıklama, doğrulama bilgisi ya da zaman damgası olabilir).");
                }
            }
            if (imzaliBaytlar)
                fz_drop_buffer(c, imzaliBaytlar);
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

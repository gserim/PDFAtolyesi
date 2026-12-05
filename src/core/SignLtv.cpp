// İmza: LTV (DSS/VRI), belge zaman damgası, imza analizi ve doğrulama raporu.
// Platformdan bağımsızdır; yalnızca CMS imza doğrulaması platform katmanına gider.
#include <QDateTime>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSet>
#include <vector>

#include "core/SignInternal.h"
#include "core/SignPlatform.h"

namespace pa::sig {

using namespace detail;

namespace detail {

QString certifyText(int level)
{
    switch (level) {
    case 1: return QStringLiteral("Sertifikalı belge: hiçbir değişikliğe izin verilmez.");
    case 2: return QStringLiteral("Sertifikalı belge: yalnızca form doldurma ve imzalamaya izin verilir.");
    case 3: return QStringLiteral("Sertifikalı belge: form doldurma, imzalama ve açıklama eklemeye izin verilir.");
    default: return {};
    }
}

namespace {

CertInfo certBilgisi(const der::Cert &c)
{
    CertInfo i;
    i.subject = c.subjectCn;
    i.issuer = c.issuerCn;
    i.serial = QString::fromLatin1(c.serialValue.toHex().toUpper());
    i.thumbprint = QString::fromLatin1(c.sha1().toHex().toUpper());
    i.validFrom = c.from;
    i.validTo = c.to;
    return i;
}

QList<der::Cert> sertifikalar(const QList<QByteArray> &l)
{
    QList<der::Cert> r;
    for (const QByteArray &b : l) {
        der::Cert c;
        if (der::parseCert(b, c))
            r << c;
    }
    return r;
}

bool imzaciBul(const der::Cms &cms, const QList<der::Cert> &pool, der::Cert &out)
{
    for (const der::Cert &c : pool)
        if (c.issuerRaw == cms.signerIssuer && c.serialValue == cms.signerSerial) {
            out = c;
            return true;
        }
    return false;
}

const der::Cert *vericiBul(const der::Cert &c, const QList<der::Cert> &pool)
{
    for (const der::Cert &p : pool)
        if (p.subjectRaw == c.issuerRaw && p.der != c.der)
            return &p;
    return nullptr;
}

QList<der::Cert> yerelZincir(const der::Cert &yaprak, const QList<der::Cert> &pool, bool *tamam)
{
    QList<der::Cert> z{yaprak};
    der::Cert cur = yaprak;
    bool bitti = cur.selfSigned();
    for (int d = 0; d < 10 && !bitti; ++d) {
        const der::Cert *v = vericiBul(cur, pool);
        if (!v)
            break;
        z << *v;
        cur = *v;
        bitti = cur.selfSigned();
    }
    if (tamam)
        *tamam = bitti;
    return z;
}

QString hex(const QByteArray &b) { return QString::fromLatin1(b.toHex().toUpper()); }

} // namespace

Dss readDss(const Document &doc)
{
    Dss r;
    if (!doc.isPdf())
        return r;
    fz_context *c = C();
    pdf_obj *dss = nullptr;
    muCall([&] {
        pdf_obj *root = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
        dss = pdf_dict_gets(c, root, "DSS");
    });
    if (!dss)
        return r;
    const char *anahtar[3] = {"Certs", "OCSPs", "CRLs"};
    QList<QByteArray> *hedef[3] = {&r.certs, &r.ocsps, &r.crls};
    for (int k = 0; k < 3; ++k) {
        pdf_obj *dizi = nullptr;
        int n = 0;
        muCall([&] {
            dizi = pdf_dict_gets(c, dss, anahtar[k]);
            n = pdf_is_array(c, dizi) ? pdf_array_len(c, dizi) : 0;
        });
        for (int i = 0; i < n; ++i) {
            fz_buffer *b = nullptr;
            unsigned char *veri = nullptr;
            size_t uz = 0;
            try {
                muCall([&] {
                    pdf_obj *e = pdf_array_get(c, dizi, i);
                    if (pdf_is_stream(c, e)) {
                        b = pdf_load_stream(c, e);
                        uz = fz_buffer_storage(c, b, &veri);
                    }
                });
            } catch (const std::exception &) {
                b = nullptr;
            }
            if (b) {
                hedef[k]->append(QByteArray(reinterpret_cast<const char *>(veri), qsizetype(uz)));
                fz_drop_buffer(c, b);
            }
        }
    }
    return r;
}

void analyzeSignature(const QByteArray &cmsDer, const Dss &dss, SigStatus &st)
{
    const size_t uz = platform::derLength(reinterpret_cast<const unsigned char *>(cmsDer.constData()), size_t(cmsDer.size()));
    const QByteArray der = cmsDer.left(qsizetype(uz));
    const der::Cms cms = der::parseCms(der);
    if (!cms.ok)
        return;
    QList<der::Cert> pool = sertifikalar(cms.certs);
    st.hashAlgorithm = der::hashName(cms.digestOid);
    der::Cert imzaci;
    const bool buldu = imzaciBul(cms, pool, imzaci);
    if (buldu) {
        st.signerCert = certBilgisi(imzaci);
        if (st.signer.isEmpty())
            st.signer = imzaci.subjectCn;
    }
    if (!cms.signingTime.isValid()) {
        // imzalayanın saati M girdisinden gelir; burada ek bilgi yok
    }
    // imza zaman damgası
    if (!cms.timestampToken.isEmpty()) {
        st.hasTimestamp = true;
        const der::Cms tc = der::parseCms(cms.timestampToken);
        const der::Tst t = tc.ok ? der::parseTst(tc.content) : der::Tst();
        if (t.ok) {
            st.timestampTime = t.time;
            bool algOk = false;
            const auto alg = der::hashFromOid(t.hashOid, &algOk);
            const bool imprintOk = algOk && QCryptographicHash::hash(cms.signature, alg) == t.hash;
            const bool imzaOk = platform::verifyAttachedCms(cms.timestampToken);
            st.timestampOk = imprintOk && imzaOk;
            st.timestampText = st.timestampOk
                                   ? QStringLiteral("Zaman damgası geçerli: imza bu tarihte zaten vardı.")
                                   : (!imprintOk ? QStringLiteral("Zaman damgası bu imzayla eşleşmiyor.")
                                                 : QStringLiteral("Zaman damgası belirtecinin imzası doğrulanamadı."));
        } else {
            st.timestampText = QStringLiteral("Zaman damgası belirteci çözülemedi.");
        }
    }
    // LTV: gömülü iptal bilgisi
    if (!buldu)
        return;
    for (const der::Cert &c : sertifikalar(dss.certs))
        pool << c;
    bool zincirTam = false;
    const QList<der::Cert> zincir = yerelZincir(imzaci, pool, &zincirTam);
    if (zincir.size() == 1 && imzaci.selfSigned()) {
        st.ltvText = QStringLiteral("Kendinden imzalı sertifika: iptal bilgisi gömülemez.");
        return;
    }
    QList<der::OcspInfo> ocsp;
    for (const QByteArray &o : dss.ocsps)
        ocsp << der::parseOcsp(o);
    QList<der::CrlInfo> crl;
    for (const QByteArray &o : dss.crls)
        crl << der::parseCrl(o);
    int eksik = zincirTam ? 0 : 1;
    for (int k = 0; k < zincir.size(); ++k) {
        const der::Cert &c = zincir[k];
        if (c.selfSigned())
            continue;
        bool var = false;
        for (const der::OcspInfo &o : ocsp)
            if (o.status >= 0 && o.serial == c.serialValue) {
                var = true;
                if (o.status == 1)
                    st.revoked = true;
            }
        for (const der::CrlInfo &r : crl)
            if (r.ok && r.issuerRaw == c.issuerRaw) {
                var = true;
                if (r.revoked.contains(c.serialValue))
                    st.revoked = true;
            }
        if (!var)
            ++eksik;
    }
    st.ltvMissing = eksik;
    st.ltv = eksik == 0;
    if (st.revoked)
        st.ltvText = QStringLiteral("DİKKAT: gömülü iptal bilgisi imzacı sertifikasının iptal edildiğini gösteriyor.");
    else if (st.ltv)
        st.ltvText = QStringLiteral("Uzun süreli doğrulama (LTV) bilgisi belgede gömülü: sertifika zinciri ve iptal yanıtları var.");
    else
        st.ltvText = QStringLiteral("LTV bilgisi eksik (%1 sertifika için iptal/ara sertifika bilgisi yok).").arg(eksik);
}

void analyzeDocTimestamp(const QByteArray &cmsDer, const QByteArray &signedBytes, SigStatus &st)
{
    st.isDocTimestamp = true;
    const size_t uz = platform::derLength(reinterpret_cast<const unsigned char *>(cmsDer.constData()), size_t(cmsDer.size()));
    const QByteArray der = cmsDer.left(qsizetype(uz));
    const der::Cms cms = der::parseCms(der);
    const der::Tst t = cms.ok ? der::parseTst(cms.content) : der::Tst();
    if (!t.ok) {
        st.timestampText = QStringLiteral("Belge zaman damgası belirteci çözülemedi.");
        return;
    }
    st.timestampTime = t.time;
    st.hashAlgorithm = der::hashName(t.hashOid);
    bool algOk = false;
    const auto alg = der::hashFromOid(t.hashOid, &algOk);
    const bool ozetOk = algOk && QCryptographicHash::hash(signedBytes, alg) == t.hash;
    const bool imzaOk = platform::verifyAttachedCms(der);
    st.digestOk = ozetOk;
    st.timestampOk = ozetOk && imzaOk;
    QList<der::Cert> pool = sertifikalar(cms.certs);
    der::Cert tsa;
    if (imzaciBul(cms, pool, tsa)) {
        st.signerCert = certBilgisi(tsa);
        st.signer = tsa.subjectCn;
    }
    st.digestText = ozetOk ? QStringLiteral("Zaman damgasından sonra belge değiştirilmemiş.")
                           : QStringLiteral("Belge zaman damgasından sonra DEĞİŞTİRİLMİŞ ya da damga bozuk.");
    st.timestampText = !ozetOk ? st.digestText
                       : !imzaOk ? QStringLiteral("Zaman damgası sunucusunun imzası doğrulanamadı.")
                                 : QStringLiteral("Belge bu tarihte var olduğu zaman damgasıyla kanıtlanmış.");
    st.certOk = imzaOk;
    st.certText = imzaOk ? QStringLiteral("Zaman damgası imzası geçerli.") : QStringLiteral("Zaman damgası imzası doğrulanamadı.");
}

} // namespace detail

// ===================================================================== zaman damgası imzalayıcısı

namespace {

struct ZdImzalayici {
    pdf_pkcs7_signer base;
    int refs = 1;
    QString url;
    HttpFn http;
};

pdf_pkcs7_signer *zdTut(fz_context *, pdf_pkcs7_signer *s)
{
    ++reinterpret_cast<ZdImzalayici *>(s)->refs;
    return s;
}
void zdBirak(fz_context *, pdf_pkcs7_signer *s)
{
    auto *z = reinterpret_cast<ZdImzalayici *>(s);
    if (--z->refs == 0)
        delete z;
}
pdf_pkcs7_distinguished_name *zdAd(fz_context *, pdf_pkcs7_signer *) { return nullptr; }
size_t zdBoyut(fz_context *, pdf_pkcs7_signer *) { return 12288; }

int zdUygula(fz_context *c, ZdImzalayici *z, fz_stream *in, unsigned char *digest, size_t len, char *hataBuf, size_t hataUz)
{
    QString hata;
    int sonuc = -1;
    try {
        const QByteArray veri = platform::readAll(c, in);
        const QByteArray ozet = QCryptographicHash::hash(veri, QCryptographicHash::Sha256);
        QByteArray nonce(8, '\0');
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(nonce.data()), 2);
        const QByteArray istek = der::timestampRequest(ozet, nonce);
        const QByteArray yanit = z->http ? z->http(z->url, istek, QStringLiteral("application/timestamp-query")) : QByteArray();
        if (yanit.isEmpty()) {
            hata = QStringLiteral("Zaman damgası sunucusundan yanıt alınamadı: %1").arg(z->url);
        } else {
            int durum = -1;
            const QByteArray belirtec = der::timestampToken(yanit, &durum);
            const der::Cms tc = der::parseCms(belirtec);
            const der::Tst t = tc.ok ? der::parseTst(tc.content) : der::Tst();
            if (belirtec.isEmpty())
                hata = QStringLiteral("Zaman damgası sunucusu isteği reddetti (durum %1).").arg(durum);
            else if (!t.ok || t.hash != ozet)
                hata = QStringLiteral("Zaman damgası yanıtı bu belgeyle eşleşmiyor.");
            else if (size_t(belirtec.size()) > len)
                hata = QStringLiteral("Zaman damgası ayrılan alana sığmadı (%1 bayt).").arg(belirtec.size());
            else {
                memcpy(digest, belirtec.constData(), size_t(belirtec.size()));
                sonuc = int(belirtec.size());
            }
        }
    } catch (const std::exception &e) {
        hata = QString::fromUtf8(e.what());
    }
    if (sonuc < 0)
        qstrncpy(hataBuf, hata.toUtf8().constData(), uint(hataUz));
    return sonuc;
}

int zdOzet(fz_context *c, pdf_pkcs7_signer *s, fz_stream *in, unsigned char *digest, size_t len)
{
    char hata[512] = {0};
    const int n = zdUygula(c, reinterpret_cast<ZdImzalayici *>(s), in, digest, len, hata, sizeof hata);
    if (n < 0)
        fz_throw(c, FZ_ERROR_GENERIC, "%s", hata);
    return n;
}

pdf_pkcs7_signer *zdYarat(const QString &url, const HttpFn &http)
{
    auto *z = new ZdImzalayici;
    z->url = url;
    z->http = http;
    z->base.keep = zdTut;
    z->base.drop = zdBirak;
    z->base.get_signing_name = zdAd;
    z->base.max_digest_size = zdBoyut;
    z->base.create_digest = zdOzet;
    return &z->base;
}

// Görünmez belge zaman damgası alanı ekler ve imzalar (kaydetmez)
void zamanDamgasiAlaniImzala(Document &doc, const QString &tsaUrl, const HttpFn &http)
{
    fz_context *c = C();
    pdf_pkcs7_signer *sg = zdYarat(tsaUrl, http);
    try {
        Sayfa s(doc, 0);
        char ad[64];
        muCall([&] { pdf_create_field_name(c, doc.pdf(), "DocTimeStamp", ad, sizeof ad); });
        pdf_annot *w = nullptr;
        muCall([&] { w = pdf_create_signature_widget(c, s.p, ad); });
        islemIcinde(doc.pdf(), "Zaman damgası alanı", [&] {
            pdf_obj *o = pdf_annot_obj(c, w);
            pdf_set_annot_rect(c, w, fz_make_rect(0, 0, 0, 0));
            pdf_dict_put_int(c, o, PDF_NAME(F), 132); // yazdırılır + kilitli
            pdf_dict_del(c, o, PDF_NAME(Lock));
            pdf_update_annot(c, w);
        });
        try {
            muCall([&] {
                pdf_begin_operation(c, doc.pdf(), "Belge zaman damgası");
                fz_try(c)
                {
                    pdf_sign_signature_with_appearance(c, w, sg, int64_t(QDateTime::currentSecsSinceEpoch()), nullptr);
                    pdf_obj *v = pdf_dict_get(c, pdf_annot_obj(c, w), PDF_NAME(V));
                    doc.pdf()->disallow_new_increments = 1; // değişiklikler imzayla aynı artım bölümünde kalsın
                    // silme sırayı değiştirdiğinden önce sondaki Reference, sonra M silinir (ByteRange/Contents/Filter yerinde)
                    pdf_dict_del(c, v, PDF_NAME(Reference));
                    pdf_dict_del(c, v, PDF_NAME(M));
                    pdf_dict_put_drop(c, v, PDF_NAME(Type), pdf_new_name(c, "DocTimeStamp"));
                    pdf_dict_put_drop(c, v, PDF_NAME(SubFilter), pdf_new_name(c, "ETSI.RFC3161"));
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
        } catch (...) {
            muCall([&] { pdf_drop_annot(c, w); });
            throw;
        }
        muCall([&] { pdf_drop_annot(c, w); });
    } catch (...) {
        pdf_drop_signer(c, sg);
        throw;
    }
    pdf_drop_signer(c, sg);
}

} // namespace

void addDocumentTimestamp(Document &doc, const QString &tsaUrl, const HttpFn &http, const QString &outPath)
{
    doc.requirePdf();
    if (tsaUrl.trimmed().isEmpty())
        throw MuError("Zaman damgası sunucusu adresi gerekli.");
    if (!http)
        throw MuError("Ağ erişimi yok: zaman damgası alınamaz.");
    zamanDamgasiAlaniImzala(doc, tsaUrl.trimmed(), http);
    imzaliKaydet(doc, outPath);
    doc.setModified(false);
    doc.bump();
}

// ===================================================================== LTV

namespace {

struct ImzaVeri {
    QByteArray der;                  // CMS (dolgusuz)
    QList<QByteArray> certs, ocsps, crls;   // bu imzanın VRI listeleri (DER)
};

void blobdanSertifika(const QByteArray &veri, QList<der::Cert> &pool)
{
    der::Cert c;
    QList<QByteArray> adaylar;
    if (der::parseCert(veri, c)) {
        adaylar << veri;
    } else {
        const der::Cms cms = der::parseCms(veri);
        if (cms.ok)
            adaylar = cms.certs;
        else if (veri.contains("-----BEGIN CERTIFICATE-----")) {
            QByteArray b = veri;
            const int a = int(b.indexOf("-----BEGIN CERTIFICATE-----")) + 27;
            const int z = int(b.indexOf("-----END CERTIFICATE-----"));
            if (z > a)
                adaylar << QByteArray::fromBase64(b.mid(a, z - a));
        }
    }
    for (const QByteArray &d : adaylar) {
        der::Cert k;
        if (!der::parseCert(d, k))
            continue;
        bool var = false;
        for (const der::Cert &p : pool)
            if (p.der == k.der)
                var = true;
        if (!var)
            pool << k;
    }
}

QList<der::Cert> aglaZincir(const der::Cert &yaprak, QList<der::Cert> &pool, const HttpFn &http, QStringList &uyari)
{
    QList<der::Cert> z{yaprak};
    der::Cert cur = yaprak;
    for (int d = 0; d < 10 && !cur.selfSigned(); ++d) {
        const der::Cert *v = vericiBul(cur, pool);
        if (!v && !cur.caIssuersUrl.isEmpty()) {
            const QByteArray veri = http(cur.caIssuersUrl, QByteArray(), QString());
            if (!veri.isEmpty())
                blobdanSertifika(veri, pool);
            v = vericiBul(cur, pool);
        }
        if (!v) {
            uyari << QStringLiteral("«%1» sertifikasının vereni (%2) bulunamadı; zincir eksik kalabilir.").arg(cur.subjectCn, cur.issuerCn);
            break;
        }
        z << *v;
        cur = *v;
    }
    return z;
}

void ekle(QList<QByteArray> &l, const QByteArray &b)
{
    if (!l.contains(b))
        l << b;
}

// Zincirdeki her sertifika için OCSP (yoksa CRL) alır
void iptalBilgisiAl(const QList<der::Cert> &zincir, const HttpFn &http, ImzaVeri &sonuc, QStringList &uyari)
{
    for (int k = 0; k < zincir.size(); ++k) {
        const der::Cert &c = zincir[k];
        ekle(sonuc.certs, c.der);
        if (c.selfSigned())
            continue;
        if (k + 1 >= zincir.size())
            continue; // veren yok: uyarı zincir aşamasında verildi
        const der::Cert &veren = zincir[k + 1];
        bool aldi = false;
        if (!c.ocspUrl.isEmpty()) {
            const QByteArray yanit = http(c.ocspUrl, der::ocspRequest(c, veren), QStringLiteral("application/ocsp-request"));
            const der::OcspInfo oi = der::parseOcsp(yanit);
            if (oi.status >= 0 && oi.serial == c.serialValue) {
                ekle(sonuc.ocsps, yanit);
                for (const QByteArray &rc : oi.responderCerts)
                    ekle(sonuc.certs, rc);
                aldi = true;
                if (oi.status == 1)
                    uyari << QStringLiteral("«%1» sertifikası İPTAL EDİLMİŞ (OCSP).").arg(c.subjectCn);
                else if (oi.status == 2)
                    uyari << QStringLiteral("«%1» için OCSP yanıtı 'bilinmiyor' dedi.").arg(c.subjectCn);
            }
        }
        if (!aldi) {
            for (const QString &u : c.crlUrls) {
                const QByteArray yanit = http(u, QByteArray(), QString());
                const der::CrlInfo ci = der::parseCrl(yanit);
                if (ci.ok && ci.issuerRaw == c.issuerRaw) {
                    ekle(sonuc.crls, yanit);
                    aldi = true;
                    if (ci.revoked.contains(c.serialValue))
                        uyari << QStringLiteral("«%1» sertifikası İPTAL EDİLMİŞ (CRL).").arg(c.subjectCn);
                    break;
                }
            }
        }
        if (!aldi)
            uyari << QStringLiteral("«%1» için iptal bilgisi (OCSP/CRL) alınamadı.").arg(c.subjectCn);
    }
}

} // namespace

LtvReport addValidationInfo(Document &doc, const LtvOptions &opt, const QString &outPath)
{
    doc.requirePdf();
    if (!opt.http)
        throw MuError("Ağ erişimi yok: doğrulama bilgisi alınamaz.");
    if (opt.timestamp && opt.tsaUrl.trimmed().isEmpty())
        throw MuError("Belge zaman damgası için sunucu adresi gerekli.");
    fz_context *c = C();
    LtvReport rap;

    // 1) imzaları topla
    QList<ImzaVeri> imzalar;
    for (int i = 0; i < doc.pageCount(); ++i) {
        Sayfa s(doc, i);
        QList<pdf_annot *> alanlar;
        muCall([&] {
            for (pdf_annot *w = pdf_first_widget(c, s.p); w; w = pdf_next_widget(c, w))
                if (pdf_widget_type(c, w) == PDF_WIDGET_TYPE_SIGNATURE && (pdf_widget_is_signed(c, w) || belgeZamanDamgasi(w)))
                    alanlar.append(w);
        });
        for (pdf_annot *w : alanlar) {
            char *icerik = nullptr;
            size_t uz = 0;
            muCall([&] { uz = pdf_signature_contents(c, doc.pdf(), pdf_annot_obj(c, w), &icerik); });
            ImzaVeri iv;
            iv.der = QByteArray(icerik, qsizetype(uz)); // VRI anahtarı için ham değer (dolgu dahil)
            fz_free(c, icerik);
            imzalar << iv;
        }
    }
    if (imzalar.isEmpty())
        throw MuError("Belgede imza yok; önce imzalayın.");

    // 2) her imza için zincir + iptal bilgisi
    QList<der::Cert> havuz;
    for (ImzaVeri &iv : imzalar) {
        const size_t dl = platform::derLength(reinterpret_cast<const unsigned char *>(iv.der.constData()), size_t(iv.der.size()));
        const der::Cms cms = der::parseCms(iv.der.left(qsizetype(dl)));
        if (!cms.ok) {
            rap.warnings << QStringLiteral("Bir imza çözülemedi; atlandı.");
            continue;
        }
        QList<der::Cert> yerel = sertifikalar(cms.certs);
        for (const der::Cert &k : yerel) {
            bool var = false;
            for (const der::Cert &p : havuz)
                if (p.der == k.der)
                    var = true;
            if (!var)
                havuz << k;
        }
        QList<der::Cert> hedefler;
        der::Cert imzaci;
        if (imzaciBul(cms, yerel, imzaci))
            hedefler << imzaci;
        else
            rap.warnings << QStringLiteral("İmzacı sertifikası imza içinde bulunamadı.");
        if (!cms.timestampToken.isEmpty()) {
            const der::Cms tc = der::parseCms(cms.timestampToken);
            const QList<der::Cert> tsaCerts = sertifikalar(tc.certs);
            for (const der::Cert &k : tsaCerts) {
                bool var = false;
                for (const der::Cert &p : havuz)
                    if (p.der == k.der)
                        var = true;
                if (!var)
                    havuz << k;
            }
            der::Cert tsa;
            if (imzaciBul(tc, tsaCerts, tsa))
                hedefler << tsa;
        }
        for (const der::Cert &h : hedefler) {
            const QList<der::Cert> z = aglaZincir(h, havuz, opt.http, rap.warnings);
            iptalBilgisiAl(z, opt.http, iv, rap.warnings);
        }
        ++rap.signatures;
    }

    // 3) DSS yaz (4: zaman damgası + kayıt) — tek işlem olarak, hata olursa geri alınır
    doc.edit("Doğrulama bilgisi ekle", [&] {
    QList<QByteArray> tumSert, tumOcsp, tumCrl;
    for (const ImzaVeri &iv : imzalar) {
        for (const QByteArray &b : iv.certs) ekle(tumSert, b);
        for (const QByteArray &b : iv.ocsps) ekle(tumOcsp, b);
        for (const QByteArray &b : iv.crls) ekle(tumCrl, b);
    }
    rap.certs = tumSert.size();
    rap.ocsps = tumOcsp.size();
    rap.crls = tumCrl.size();
    if (tumSert.isEmpty() && tumOcsp.isEmpty() && tumCrl.isEmpty())
        throw MuError("Doğrulama bilgisi toplanamadı (sertifika zinciri alınamadı).");

    std::vector<pdf_obj *> sS(size_t(tumSert.size()), nullptr), sO(size_t(tumOcsp.size()), nullptr), sR(size_t(tumCrl.size()), nullptr);
    QList<QByteArray> vriAnahtar;
    for (const ImzaVeri &iv : imzalar)
        vriAnahtar << QCryptographicHash::hash(iv.der, QCryptographicHash::Sha1).toHex().toUpper();
    const int now = int(QDateTime::currentSecsSinceEpoch());

    auto akisEkle = [&](const QByteArray &veri) -> pdf_obj * {
        fz_buffer *b = nullptr;
        pdf_obj *o = nullptr;
        muCall([&] {
            b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(veri.constData()), size_t(veri.size()));
            o = pdf_add_stream(c, doc.pdf(), b, nullptr, 0);
            fz_drop_buffer(c, b);
        });
        return o;
    };
    for (int i = 0; i < tumSert.size(); ++i) sS[size_t(i)] = akisEkle(tumSert[i]);
    for (int i = 0; i < tumOcsp.size(); ++i) sO[size_t(i)] = akisEkle(tumOcsp[i]);
    for (int i = 0; i < tumCrl.size(); ++i) sR[size_t(i)] = akisEkle(tumCrl[i]);

    auto diziAl = [&](pdf_obj *sozluk, const char *ad) -> pdf_obj * {
        pdf_obj *a = nullptr;
        muCall([&] {
            a = pdf_dict_gets(c, sozluk, ad);
            if (!pdf_is_array(c, a)) {
                pdf_dict_puts_drop(c, sozluk, ad, pdf_new_array(c, doc.pdf(), 4));
                a = pdf_dict_gets(c, sozluk, ad);
            }
        });
        return a;
    };
    pdf_obj *dss = nullptr, *vri = nullptr;
    muCall([&] {
        pdf_obj *root = pdf_dict_get(c, pdf_trailer(c, doc.pdf()), PDF_NAME(Root));
        dss = pdf_dict_gets(c, root, "DSS");
        if (!pdf_is_dict(c, dss)) {
            pdf_dict_puts_drop(c, root, "DSS", pdf_new_dict(c, doc.pdf(), 4));
            dss = pdf_dict_gets(c, root, "DSS");
        }
        vri = pdf_dict_gets(c, dss, "VRI");
        if (!pdf_is_dict(c, vri)) {
            pdf_dict_puts_drop(c, dss, "VRI", pdf_new_dict(c, doc.pdf(), 4));
            vri = pdf_dict_gets(c, dss, "VRI");
        }
    });
    pdf_obj *aS = diziAl(dss, "Certs"), *aO = diziAl(dss, "OCSPs"), *aR = diziAl(dss, "CRLs");
    muCall([&] {
        for (pdf_obj *o : sS) pdf_array_push(c, aS, o);
        for (pdf_obj *o : sO) pdf_array_push(c, aO, o);
        for (pdf_obj *o : sR) pdf_array_push(c, aR, o);
    });
    for (int k = 0; k < imzalar.size(); ++k) {
        const ImzaVeri &iv = imzalar[k];
        pdf_obj *kayit = nullptr;
        const QByteArray anahtar = vriAnahtar[k];
        muCall([&] {
            pdf_dict_puts_drop(c, vri, anahtar.constData(), pdf_new_dict(c, doc.pdf(), 4));
            kayit = pdf_dict_gets(c, vri, anahtar.constData());
            pdf_dict_puts_drop(c, kayit, "TU", pdf_new_date(c, doc.pdf(), now));
        });
        pdf_obj *dizi[3] = {nullptr, nullptr, nullptr};
        const char *ad[3] = {"Cert", "OCSP", "CRL"};
        const QList<QByteArray> *kaynak[3] = {&iv.certs, &iv.ocsps, &iv.crls};
        const QList<QByteArray> *tum[3] = {&tumSert, &tumOcsp, &tumCrl};
        std::vector<pdf_obj *> *akislar[3] = {&sS, &sO, &sR};
        for (int t = 0; t < 3; ++t) {
            if (kaynak[t]->isEmpty())
                continue;
            dizi[t] = diziAl(kayit, ad[t]);
            muCall([&] {
                for (const QByteArray &b : *kaynak[t])
                    pdf_array_push(c, dizi[t], (*akislar[t])[size_t(tum[t]->indexOf(b))]);
            });
        }
    }
    muCall([&] {
        for (pdf_obj *o : sS) pdf_drop_obj(c, o);
        for (pdf_obj *o : sO) pdf_drop_obj(c, o);
        for (pdf_obj *o : sR) pdf_drop_obj(c, o);
    });

    // 4) belge zaman damgası + kayıt
    if (opt.timestamp) {
        zamanDamgasiAlaniImzala(doc, opt.tsaUrl.trimmed(), opt.http);
        rap.timestamped = true;
    }
    imzaliKaydet(doc, outPath);
    });
    doc.setModified(false);
    doc.bump();
    return rap;
}

// ===================================================================== rapor

QString verificationReportHtml(const Document &doc, const QList<SigStatus> &list)
{
    const QLocale tr(QLocale::Turkish);
    auto e = [](const QString &s) { return s.toHtmlEscaped(); };
    auto tarih = [&](const QDateTime &d) { return d.isValid() ? tr.toString(d.toLocalTime(), QLocale::LongFormat) : QStringLiteral("—"); };
    int imza = 0, gecerli = 0, uyari = 0, damga = 0;
    for (const SigStatus &s : list) {
        if (!s.isSigned)
            continue;
        if (s.isDocTimestamp) {
            ++damga;
            continue;
        }
        ++imza;
        if (s.digestOk && s.certOk && !s.changedAfter)
            ++gecerli;
        else
            ++uyari;
    }
    QString h = QStringLiteral(
        "<!DOCTYPE html><html lang='tr'><head><meta charset='utf-8'><title>İmza Doğrulama Raporu</title><style>"
        "body{font-family:Segoe UI,Arial,sans-serif;margin:24px;color:#222}h1{font-size:22px;margin:0 0 4px}"
        ".alt{color:#666;margin-bottom:16px}.k{border:1px solid #ccc;border-left:6px solid #777;border-radius:4px;padding:10px 14px;margin:12px 0;page-break-inside:avoid}"
        ".ok{border-left-color:#2e7d32}.uy{border-left-color:#ef6c00}.hata{border-left-color:#c62828}.zd{border-left-color:#1565c0}"
        "table{border-collapse:collapse;width:100%}td{padding:3px 8px;vertical-align:top;font-size:13px}td:first-child{width:190px;color:#555}"
        "h2{font-size:15px;margin:0 0 6px}.ozet{background:#f4f6f8;padding:10px 14px;border-radius:4px}</style></head><body>");
    h += QStringLiteral("<h1>İmza Doğrulama Raporu</h1><div class='alt'>Belge: %1<br>Rapor tarihi: %2<br>Üretici: PDF Atölyesi</div>")
             .arg(e(QFileInfo(doc.path()).fileName()), e(tr.toString(QDateTime::currentDateTime(), QLocale::LongFormat)));
    h += QStringLiteral("<div class='ozet'><b>Özet:</b> %1 imza, %2 tanesi sorunsuz, %3 tanesi dikkat gerektiriyor; %4 belge zaman damgası.</div>")
             .arg(imza).arg(gecerli).arg(uyari).arg(damga);
    for (const SigStatus &s : list) {
        const bool tamam = s.isSigned && s.digestOk && s.certOk && !s.changedAfter && !s.revoked;
        QString sinif = !s.isSigned ? QStringLiteral("k") : s.isDocTimestamp ? QStringLiteral("k zd")
                        : (!s.digestOk || s.revoked) ? QStringLiteral("k hata") : tamam ? QStringLiteral("k ok") : QStringLiteral("k uy");
        h += QStringLiteral("<div class='%1'><h2>%2 — sayfa %3 — %4</h2><table>").arg(sinif, e(s.field), QString::number(s.page + 1),
                                                                                    !s.isSigned ? QStringLiteral("imzalanmamış alan")
                                                                                    : s.isDocTimestamp ? QStringLiteral("belge zaman damgası")
                                                                                                       : QStringLiteral("dijital imza"));
        auto satir = [&](const QString &a, const QString &b) {
            if (!b.isEmpty())
                h += QStringLiteral("<tr><td>%1</td><td>%2</td></tr>").arg(e(a), e(b));
        };
        if (!s.isSigned) {
            satir(QStringLiteral("Durum"), s.digestText);
        } else {
            satir(s.isDocTimestamp ? QStringLiteral("Zaman damgası otoritesi") : QStringLiteral("İmzalayan"), s.signer);
            if (!s.isDocTimestamp)
                satir(QStringLiteral("İmza tarihi"), tarih(s.date) + (s.hasTimestamp ? QStringLiteral(" (imzalayanın bildirdiği)") : QStringLiteral(" (imzalayanın bilgisayar saati)")));
            if (s.timestampTime.isValid())
                satir(QStringLiteral("Güvenilir zaman"), tarih(s.timestampTime));
            satir(QStringLiteral("Neden"), s.reason);
            satir(QStringLiteral("Yer"), s.location);
            satir(QStringLiteral("Belge bütünlüğü"), s.digestText);
            if (s.certifyLevel)
                satir(QStringLiteral("Sertifikalama"), certifyText(s.certifyLevel));
            satir(QStringLiteral("Sertifika durumu"), s.certText);
            if (!s.signerCert.subject.isEmpty()) {
                satir(QStringLiteral("Sertifika sahibi"), s.signerCert.subject);
                satir(QStringLiteral("Veren"), s.signerCert.issuer);
                satir(QStringLiteral("Seri no"), s.signerCert.serial);
                satir(QStringLiteral("Parmak izi (SHA-1)"), s.signerCert.thumbprint);
                satir(QStringLiteral("Geçerlilik"), QStringLiteral("%1 – %2").arg(tarih(s.signerCert.validFrom), tarih(s.signerCert.validTo)));
            }
            satir(QStringLiteral("Özet algoritması"), s.hashAlgorithm);
            satir(QStringLiteral("Biçim"), s.subFilter);
            satir(QStringLiteral("Zaman damgası"), s.timestampText);
            satir(QStringLiteral("Uzun süreli doğrulama"), s.ltvText);
        }
        h += QStringLiteral("</table></div>");
    }
    h += QStringLiteral("<p class='alt'>Bu rapor, belgede gömülü bilgilere ve bu bilgisayarın sertifika güven ayarlarına göre üretilmiştir. "
                        "Kendinden imzalı ya da bilinmeyen kökten gelen sertifikalar 'güvenilir değil' görünür; imzanın bütünlüğü bundan bağımsız doğrulanır.</p></body></html>");
    return h;
}

} // namespace pa::sig

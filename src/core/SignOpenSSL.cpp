// İmza platform katmanı: OpenSSL (Linux / macOS).
#include <QFile>
#include <QString>
#include <QTimeZone>
#include <memory>

#include <openssl/bio.h>
#include <openssl/cms.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pkcs12.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/ts.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "core/SignPlatform.h"

namespace pa::sig::platform {

namespace {

QString hataYigini()
{
    char buf[256];
    unsigned long e = ERR_get_error();
    if (!e)
        return QStringLiteral("bilinmeyen OpenSSL hatası");
    ERR_error_string_n(e, buf, sizeof buf);
    ERR_clear_error();
    return QString::fromLatin1(buf);
}

QString adAlani(X509_NAME *n, int nid)
{
    char buf[512] = {0};
    if (X509_NAME_get_text_by_NID(n, nid, buf, sizeof buf) < 0)
        return {};
    return QString::fromUtf8(buf);
}

QDateTime asn1Zaman(const ASN1_TIME *t)
{
    struct tm tmv {};
    if (!t || ASN1_TIME_to_tm(t, &tmv) != 1)
        return {};
    return QDateTime(QDate(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday), QTime(tmv.tm_hour, tmv.tm_min, tmv.tm_sec), QTimeZone::UTC);
}

CertInfo sertifikaBilgisi(X509 *x)
{
    CertInfo i;
    X509_NAME *ozne = X509_get_subject_name(x);
    i.subject = adAlani(ozne, NID_commonName);
    if (i.subject.isEmpty())
        i.subject = adAlani(ozne, NID_organizationName);
    i.email = adAlani(ozne, NID_pkcs9_emailAddress);
    i.issuer = adAlani(X509_get_issuer_name(x), NID_commonName);
    i.validFrom = asn1Zaman(X509_get0_notBefore(x));
    i.validTo = asn1Zaman(X509_get0_notAfter(x));
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    if (X509_digest(x, EVP_sha1(), md, &n))
        i.thumbprint = QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(md), int(n)).toHex().toUpper());
    BIGNUM *bn = ASN1_INTEGER_to_BN(X509_get_serialNumber(x), nullptr);
    if (bn) {
        char *hex = BN_bn2hex(bn);
        i.serial = QString::fromLatin1(hex);
        OPENSSL_free(hex);
        BN_free(bn);
    }
    i.hasPrivateKey = true;
    return i;
}

struct Pfx {
    EVP_PKEY *key = nullptr;
    X509 *cert = nullptr;
    STACK_OF(X509) *chain = nullptr;
    ~Pfx()
    {
        EVP_PKEY_free(key);
        X509_free(cert);
        sk_X509_pop_free(chain, X509_free);
    }
};

std::unique_ptr<Pfx> pfxOku(const QString &path, const QString &password)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw MuError("Sertifika dosyası açılamadı.");
    const QByteArray veri = f.readAll();
    const unsigned char *p = reinterpret_cast<const unsigned char *>(veri.constData());
    PKCS12 *p12 = d2i_PKCS12(nullptr, &p, long(veri.size()));
    if (!p12)
        throw MuError("Geçerli bir PFX/P12 dosyası değil.");
    auto s = std::make_unique<Pfx>();
    const QByteArray pw = password.toUtf8();
    const int ok = PKCS12_parse(p12, pw.constData(), &s->key, &s->cert, &s->chain);
    PKCS12_free(p12);
    if (!ok || !s->key || !s->cert) {
        ERR_clear_error();
        throw MuError("Sertifika parolası yanlış ya da dosya özel anahtar içermiyor.");
    }
    return s;
}

// ---------------------------------------------------------------- imzalayıcı

struct Imzalayici {
    pdf_pkcs7_signer base;
    int refs = 1;
    std::unique_ptr<Pfx> pfx;
    QString tsaUrl;
    std::function<QByteArray(const QString &, const QByteArray &)> tsaPost;
};

pdf_pkcs7_signer *tut(fz_context *, pdf_pkcs7_signer *s)
{
    ++reinterpret_cast<Imzalayici *>(s)->refs;
    return s;
}

void birak(fz_context *, pdf_pkcs7_signer *s)
{
    auto *i = reinterpret_cast<Imzalayici *>(s);
    if (--i->refs == 0)
        delete i;
}

pdf_pkcs7_distinguished_name *imzaAdi(fz_context *ctx, pdf_pkcs7_signer *s)
{
    X509_NAME *n = X509_get_subject_name(reinterpret_cast<Imzalayici *>(s)->pfx->cert);
    return makeDn(ctx, adAlani(n, NID_commonName), adAlani(n, NID_organizationName), adAlani(n, NID_organizationalUnitName),
                  adAlani(n, NID_pkcs9_emailAddress), adAlani(n, NID_countryName));
}

size_t enBuyuk(fz_context *, pdf_pkcs7_signer *s)
{
    return reinterpret_cast<Imzalayici *>(s)->tsaUrl.isEmpty() ? 12288 : 24576;
}

// RFC 3161 zaman damgasını imzalayan bilgisine imzasız öznitelik olarak ekler
bool zamanDamgasiEkle(Imzalayici *im, CMS_ContentInfo *cms, QString &hata)
{
    CMS_SignerInfo *si = sk_CMS_SignerInfo_value(CMS_get0_SignerInfos(cms), 0);
    ASN1_OCTET_STRING *imza = CMS_SignerInfo_get0_signature(si);
    unsigned char ozet[SHA256_DIGEST_LENGTH];
    SHA256(ASN1_STRING_get0_data(imza), size_t(ASN1_STRING_length(imza)), ozet);

    TS_REQ *istek = TS_REQ_new();
    TS_MSG_IMPRINT *iz = TS_MSG_IMPRINT_new();
    X509_ALGOR *alg = X509_ALGOR_new();
    X509_ALGOR_set0(alg, OBJ_nid2obj(NID_sha256), V_ASN1_NULL, nullptr);
    TS_MSG_IMPRINT_set_algo(iz, alg);
    TS_MSG_IMPRINT_set_msg(iz, ozet, SHA256_DIGEST_LENGTH);
    TS_REQ_set_version(istek, 1);
    TS_REQ_set_msg_imprint(istek, iz);
    TS_REQ_set_cert_req(istek, 1);
    ASN1_INTEGER *nonce = ASN1_INTEGER_new();
    unsigned char rb[8];
    RAND_bytes(rb, sizeof rb);
    rb[0] &= 0x7f;
    BIGNUM *bn = BN_bin2bn(rb, sizeof rb, nullptr);
    BN_to_ASN1_INTEGER(bn, nonce);
    BN_free(bn);
    TS_REQ_set_nonce(istek, nonce);
    unsigned char *der = nullptr;
    const int derUz = i2d_TS_REQ(istek, &der);
    const QByteArray talep(reinterpret_cast<const char *>(der), derUz);
    OPENSSL_free(der);
    ASN1_INTEGER_free(nonce);
    X509_ALGOR_free(alg);
    TS_MSG_IMPRINT_free(iz);
    TS_REQ_free(istek);

    if (!im->tsaPost) {
        hata = QStringLiteral("Zaman damgası sunucusuna bağlanılamıyor (ağ desteği yok).");
        return false;
    }
    const QByteArray yanit = im->tsaPost(im->tsaUrl, talep);
    if (yanit.isEmpty()) {
        hata = QStringLiteral("Zaman damgası sunucusundan yanıt alınamadı: %1").arg(im->tsaUrl);
        return false;
    }
    const unsigned char *p = reinterpret_cast<const unsigned char *>(yanit.constData());
    TS_RESP *cevap = d2i_TS_RESP(nullptr, &p, long(yanit.size()));
    if (!cevap) {
        hata = QStringLiteral("Zaman damgası yanıtı çözülemedi.");
        return false;
    }
    const long durum = ASN1_INTEGER_get(TS_STATUS_INFO_get0_status(TS_RESP_get_status_info(cevap)));
    PKCS7 *belirtec = TS_RESP_get_token(cevap);
    if ((durum != 0 && durum != 1) || !belirtec) {
        TS_RESP_free(cevap);
        hata = QStringLiteral("Zaman damgası sunucusu isteği reddetti (durum %1).").arg(durum);
        return false;
    }
    unsigned char *tder = nullptr;
    const int tuz = i2d_PKCS7(belirtec, &tder);
    const int ok = CMS_unsigned_add1_attr_by_NID(si, NID_id_smime_aa_timeStampToken, V_ASN1_SEQUENCE, tder, tuz);
    OPENSSL_free(tder);
    TS_RESP_free(cevap);
    if (!ok) {
        hata = QStringLiteral("Zaman damgası imzaya eklenemedi: %1").arg(hataYigini());
        return false;
    }
    return true;
}

int imzalaUygula(fz_context *ctx, Imzalayici *im, fz_stream *in, unsigned char *digest, size_t len, char *hataBuf, size_t hataUz)
{
    QString hata;
    int sonuc = -1;
    try {
        const QByteArray veri = readAll(ctx, in);
        BIO *bio = BIO_new_mem_buf(veri.constData(), int(veri.size()));
        CMS_ContentInfo *cms = CMS_sign(im->pfx->cert, im->pfx->key, im->pfx->chain, bio,
                                        CMS_DETACHED | CMS_BINARY | CMS_NOSMIMECAP);
        BIO_free(bio);
        if (!cms) {
            hata = QStringLiteral("İmza oluşturulamadı: %1").arg(hataYigini());
        } else {
            bool ok = true;
            if (!im->tsaUrl.isEmpty())
                ok = zamanDamgasiEkle(im, cms, hata);
            if (ok) {
                unsigned char *der = nullptr;
                const int n = i2d_CMS_ContentInfo(cms, &der);
                if (n <= 0) {
                    hata = QStringLiteral("İmza kodlanamadı.");
                } else if (size_t(n) > len) {
                    hata = QStringLiteral("İmza ayrılan alana sığmadı (%1 bayt).").arg(n);
                } else {
                    memcpy(digest, der, size_t(n));
                    sonuc = n;
                }
                OPENSSL_free(der);
            }
            CMS_ContentInfo_free(cms);
        }
    } catch (const std::exception &e) {
        hata = QString::fromUtf8(e.what());
    }
    if (sonuc < 0)
        qstrncpy(hataBuf, hata.toUtf8().constData(), uint(hataUz));
    return sonuc;
}

int ozetOlustur(fz_context *ctx, pdf_pkcs7_signer *s, fz_stream *in, unsigned char *digest, size_t len)
{
    char hata[512] = {0};
    const int n = imzalaUygula(ctx, reinterpret_cast<Imzalayici *>(s), in, digest, len, hata, sizeof hata);
    if (n < 0)
        fz_throw(ctx, FZ_ERROR_GENERIC, "%s", hata);
    return n;
}

// ---------------------------------------------------------------- doğrulayıcı

struct Dogrulayici {
    pdf_pkcs7_verifier base;
};

CMS_ContentInfo *cmsOku(unsigned char *sig, size_t len)
{
    const unsigned char *p = sig;
    return d2i_CMS_ContentInfo(nullptr, &p, long(derLength(sig, len)));
}

void dBirak(fz_context *, pdf_pkcs7_verifier *v) { delete reinterpret_cast<Dogrulayici *>(v); }

// İletideki imzacı sertifikası (başvuru sayısı artırılmış; çağıran X509_free ile bırakır)
X509 *imzaciSertifikasi(CMS_ContentInfo *cms)
{
    STACK_OF(CMS_SignerInfo) *bilgiler = CMS_get0_SignerInfos(cms);
    STACK_OF(X509) *sertler = CMS_get1_certs(cms);
    X509 *bulunan = nullptr;
    if (bilgiler && sk_CMS_SignerInfo_num(bilgiler) > 0 && sertler) {
        CMS_SignerInfo *si = sk_CMS_SignerInfo_value(bilgiler, 0);
        for (int i = 0; i < sk_X509_num(sertler) && !bulunan; ++i)
            if (CMS_SignerInfo_cert_cmp(si, sk_X509_value(sertler, i)) == 0) {
                bulunan = sk_X509_value(sertler, i);
                X509_up_ref(bulunan);
            }
    }
    sk_X509_pop_free(sertler, X509_free);
    return bulunan;
}

pdf_signature_error ozetDenetle(fz_context *ctx, pdf_pkcs7_verifier *, fz_stream *in, unsigned char *sig, size_t len)
{
    CMS_ContentInfo *cms = cmsOku(sig, len);
    if (!cms)
        return PDF_SIGNATURE_ERROR_NO_SIGNATURES;
    pdf_signature_error e = PDF_SIGNATURE_ERROR_DIGEST_FAILURE;
    try {
        const QByteArray veri = readAll(ctx, in);
        BIO *bio = BIO_new_mem_buf(veri.constData(), int(veri.size()));
        if (CMS_verify(cms, nullptr, nullptr, bio, nullptr, CMS_BINARY | CMS_NO_SIGNER_CERT_VERIFY) == 1)
            e = PDF_SIGNATURE_ERROR_OKAY;
        BIO_free(bio);
    } catch (...) {
    }
    ERR_clear_error();
    CMS_ContentInfo_free(cms);
    return e;
}

pdf_signature_error sertifikaDenetle(fz_context *, pdf_pkcs7_verifier *, unsigned char *sig, size_t len)
{
    CMS_ContentInfo *cms = cmsOku(sig, len);
    if (!cms)
        return PDF_SIGNATURE_ERROR_NO_SIGNATURES;
    pdf_signature_error e = PDF_SIGNATURE_ERROR_NO_CERTIFICATE;
    X509 *x = imzaciSertifikasi(cms);
    if (x) {
        X509_STORE *depo = X509_STORE_new();
        X509_STORE_set_default_paths(depo);
        X509_STORE_CTX *xc = X509_STORE_CTX_new();
        STACK_OF(X509) *ekler = CMS_get1_certs(cms);
        X509_STORE_CTX_init(xc, depo, x, ekler);
        if (X509_verify_cert(xc) == 1) {
            e = PDF_SIGNATURE_ERROR_OKAY;
        } else {
            const int err = X509_STORE_CTX_get_error(xc);
            if (err == X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT)
                e = PDF_SIGNATURE_ERROR_SELF_SIGNED;
            else if (err == X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN)
                e = PDF_SIGNATURE_ERROR_SELF_SIGNED_IN_CHAIN;
            else
                e = PDF_SIGNATURE_ERROR_NOT_TRUSTED;
        }
        sk_X509_pop_free(ekler, X509_free);
        X509_STORE_CTX_free(xc);
        X509_STORE_free(depo);
    }
    X509_free(x);
    ERR_clear_error();
    CMS_ContentInfo_free(cms);
    return e;
}

pdf_pkcs7_distinguished_name *imzaciAdi(fz_context *ctx, pdf_pkcs7_verifier *, unsigned char *sig, size_t len)
{
    CMS_ContentInfo *cms = cmsOku(sig, len);
    if (!cms)
        return nullptr;
    X509 *x = imzaciSertifikasi(cms);
    pdf_pkcs7_distinguished_name *dn = nullptr;
    if (x) {
        X509_NAME *n = X509_get_subject_name(x);
        dn = makeDn(ctx, adAlani(n, NID_commonName), adAlani(n, NID_organizationName), adAlani(n, NID_organizationalUnitName),
                    adAlani(n, NID_pkcs9_emailAddress), adAlani(n, NID_countryName));
        X509_free(x);
    }
    ERR_clear_error();
    CMS_ContentInfo_free(cms);
    return dn;
}

} // namespace

bool supported() { return true; }

bool verifyAttachedCms(const QByteArray &der)
{
    const unsigned char *p = reinterpret_cast<const unsigned char *>(der.constData());
    CMS_ContentInfo *cms = d2i_CMS_ContentInfo(nullptr, &p, long(der.size()));
    if (!cms)
        return false;
    const bool ok = CMS_verify(cms, nullptr, nullptr, nullptr, nullptr, CMS_NO_SIGNER_CERT_VERIFY | CMS_BINARY) == 1;
    ERR_clear_error();
    CMS_ContentInfo_free(cms);
    return ok;
}

QList<CertInfo> storeCertificates() { return {}; }

CertInfo pfxInfo(const QString &path, const QString &password)
{
    auto p = pfxOku(path, password);
    return sertifikaBilgisi(p->cert);
}

pdf_pkcs7_signer *makeSigner(const SignerSource &src, const SignOptions &opt)
{
    if (src.kind != SignerSource::Kind::PfxFile)
        throw MuError("Sertifika deposu yalnızca Windows'ta kullanılabilir; bir PFX dosyası seçin.");
    auto *im = new Imzalayici;
    try {
        im->pfx = pfxOku(src.pfxPath, src.password);
    } catch (...) {
        delete im;
        throw;
    }
    im->tsaUrl = opt.tsaUrl.trimmed();
    im->tsaPost = opt.tsaPost;
    im->base.keep = tut;
    im->base.drop = birak;
    im->base.get_signing_name = imzaAdi;
    im->base.max_digest_size = enBuyuk;
    im->base.create_digest = ozetOlustur;
    return &im->base;
}

pdf_pkcs7_verifier *makeVerifier()
{
    auto *v = new Dogrulayici;
    v->base.drop = dBirak;
    v->base.check_certificate = sertifikaDenetle;
    v->base.check_digest = ozetDenetle;
    v->base.get_signatory = imzaciAdi;
    return &v->base;
}

void createSelfSigned(const QString &pfxPath, const QString &password, const QString &cn, const QString &org, const QString &email,
                      int years)
{
    EVP_PKEY *key = EVP_RSA_gen(2048);
    if (!key)
        throw MuError(("Anahtar oluşturulamadı: " + hataYigini()).toStdString());
    X509 *x = X509_new();
    X509_set_version(x, 2);
    unsigned char rb[16];
    RAND_bytes(rb, sizeof rb);
    rb[0] &= 0x7f;
    BIGNUM *bn = BN_bin2bn(rb, sizeof rb, nullptr);
    BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(x));
    BN_free(bn);
    X509_gmtime_adj(X509_getm_notBefore(x), 0);
    X509_gmtime_adj(X509_getm_notAfter(x), long(years) * 365 * 24 * 3600);
    X509_set_pubkey(x, key);
    X509_NAME *n = X509_get_subject_name(x);
    const QByteArray a = cn.toUtf8(), o = org.toUtf8(), e = email.toUtf8();
    X509_NAME_add_entry_by_txt(n, "CN", MBSTRING_UTF8, reinterpret_cast<const unsigned char *>(a.constData()), -1, -1, 0);
    if (!o.isEmpty())
        X509_NAME_add_entry_by_txt(n, "O", MBSTRING_UTF8, reinterpret_cast<const unsigned char *>(o.constData()), -1, -1, 0);
    if (!e.isEmpty())
        X509_NAME_add_entry_by_NID(n, NID_pkcs9_emailAddress, MBSTRING_ASC, reinterpret_cast<const unsigned char *>(e.constData()), -1, -1, 0);
    X509_NAME_add_entry_by_txt(n, "C", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("TR"), -1, -1, 0);
    X509_set_issuer_name(x, n);
    X509V3_CTX v3;
    X509V3_set_ctx_nodb(&v3);
    X509V3_set_ctx(&v3, x, x, nullptr, nullptr, 0);
    for (const char *ek : {"basicConstraints=critical,CA:FALSE", "keyUsage=critical,digitalSignature,nonRepudiation",
                           "extendedKeyUsage=emailProtection,1.2.840.113583.1.1.5", "subjectKeyIdentifier=hash"}) {
        const QByteArray s(ek);
        const int esit = int(s.indexOf('='));
        X509_EXTENSION *xe = X509V3_EXT_conf(nullptr, &v3, s.left(esit).constData(), s.mid(esit + 1).constData());
        if (xe) {
            X509_add_ext(x, xe, -1);
            X509_EXTENSION_free(xe);
        }
    }
    X509_sign(x, key, EVP_sha256());
    const QByteArray pw = password.toUtf8();
    PKCS12 *p12 = PKCS12_create(pw.constData(), a.constData(), key, x, nullptr, 0, 0, 0, 0, 0);
    X509_free(x);
    EVP_PKEY_free(key);
    if (!p12)
        throw MuError(("PFX oluşturulamadı: " + hataYigini()).toStdString());
    unsigned char *der = nullptr;
    const int uz = i2d_PKCS12(p12, &der);
    PKCS12_free(p12);
    QFile f(pfxPath);
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(reinterpret_cast<const char *>(der), uz) == uz;
    OPENSSL_free(der);
    if (!ok)
        throw MuError("Sertifika dosyası yazılamadı.");
}

} // namespace pa::sig::platform

// İmza platform katmanı: Windows CryptoAPI / CNG.
//
// Kişisel sertifika deposundaki (CurrentUser\MY) sertifikalar listelenir. USB token ve
// akıllı kart e-imza sertifikaları, sürücüleri kurulunca bu depoda görünür; imzalama
// sırasında Windows kartın PIN penceresini kendisi açar. PFX dosyaları da desteklenir.

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <ncrypt.h>

#include <QFile>
#include <QString>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>
#include <memory>
#include <vector>

#include "core/SignPlatform.h"

#ifndef szOID_RFC3161_counterSign
#define szOID_RFC3161_counterSign "1.3.6.1.4.1.311.3.3.1"
#endif
#define OID_ZAMAN_DAMGASI "1.2.840.113549.1.9.16.2.14"

namespace pa::sig::platform {

namespace {

const DWORD KODLAMA = X509_ASN_ENCODING | PKCS_7_ASN_ENCODING;

QString sonHata()
{
    const DWORD e = GetLastError();
    wchar_t *buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0,
                   reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    QString s = buf ? QString::fromWCharArray(buf).trimmed() : QString();
    if (buf)
        LocalFree(buf);
    return QStringLiteral("%1 (0x%2)").arg(s).arg(qulonglong(e), 8, 16, QLatin1Char('0'));
}

QString sertifikaAdi(PCCERT_CONTEXT c, DWORD tur, bool yayinci = false, const char *oid = nullptr)
{
    wchar_t buf[512] = {0};
    const DWORD n = CertGetNameStringW(c, tur, yayinci ? CERT_NAME_ISSUER_FLAG : 0, const_cast<char *>(oid), buf, 512);
    return n > 1 ? QString::fromWCharArray(buf) : QString();
}

QDateTime dosyaZamani(const FILETIME &ft)
{
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    const qint64 ms = qint64((u.QuadPart - 116444736000000000ULL) / 10000ULL);
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
}

QByteArray ozellik(PCCERT_CONTEXT c, DWORD id)
{
    DWORD n = 0;
    if (!CertGetCertificateContextProperty(c, id, nullptr, &n) || n == 0)
        return {};
    QByteArray b(int(n), 0);
    if (!CertGetCertificateContextProperty(c, id, b.data(), &n))
        return {};
    b.resize(int(n));
    return b;
}

CertInfo bilgi(PCCERT_CONTEXT c)
{
    CertInfo i;
    i.subject = sertifikaAdi(c, CERT_NAME_SIMPLE_DISPLAY_TYPE);
    i.issuer = sertifikaAdi(c, CERT_NAME_SIMPLE_DISPLAY_TYPE, true);
    i.email = sertifikaAdi(c, CERT_NAME_EMAIL_TYPE);
    i.validFrom = dosyaZamani(c->pCertInfo->NotBefore);
    i.validTo = dosyaZamani(c->pCertInfo->NotAfter);
    i.thumbprint = QString::fromLatin1(ozellik(c, CERT_HASH_PROP_ID).toHex().toUpper());
    QByteArray seri(reinterpret_cast<const char *>(c->pCertInfo->SerialNumber.pbData), int(c->pCertInfo->SerialNumber.cbData));
    std::reverse(seri.begin(), seri.end());
    i.serial = QString::fromLatin1(seri.toHex().toUpper());
    const QByteArray prov = ozellik(c, CERT_KEY_PROV_INFO_PROP_ID);
    i.hasPrivateKey = !prov.isEmpty() || !ozellik(c, CERT_KEY_CONTEXT_PROP_ID).isEmpty() ||
                      !ozellik(c, CERT_NCRYPT_KEY_HANDLE_PROP_ID).isEmpty();
    if (!prov.isEmpty()) {
        const auto *pi = reinterpret_cast<const CRYPT_KEY_PROV_INFO *>(prov.constData());
        const QString ad = pi->pwszProvName ? QString::fromWCharArray(pi->pwszProvName) : QString();
        i.smartCard = ad.contains(QLatin1String("Smart Card"), Qt::CaseInsensitive) ||
                      ad.contains(QLatin1String("Akis"), Qt::CaseInsensitive) || ad.contains(QLatin1String("Token"), Qt::CaseInsensitive) ||
                      ad.contains(QLatin1String("eToken"), Qt::CaseInsensitive) || ad.contains(QLatin1String("SafeNet"), Qt::CaseInsensitive);
    }
    return i;
}

// Sertifika zinciri (kök hariç) — imzaya gömülür
std::vector<PCCERT_CONTEXT> zincir(PCCERT_CONTEXT c, HCERTSTORE ek)
{
    std::vector<PCCERT_CONTEXT> l;
    CERT_CHAIN_PARA para{};
    para.cbSize = sizeof para;
    PCCERT_CHAIN_CONTEXT ch = nullptr;
    if (CertGetCertificateChain(nullptr, c, nullptr, ek, &para, 0, nullptr, &ch) && ch && ch->cChain > 0) {
        const CERT_SIMPLE_CHAIN *s = ch->rgpChain[0];
        for (DWORD k = 0; k < s->cElement; ++k) {
            PCCERT_CONTEXT x = s->rgpElement[k]->pCertContext;
            const bool kok = k > 0 && k + 1 == s->cElement &&
                             CertCompareCertificateName(KODLAMA, &x->pCertInfo->Subject, &x->pCertInfo->Issuer);
            if (!kok)
                l.push_back(CertDuplicateCertificateContext(x));
        }
    }
    if (ch)
        CertFreeCertificateChain(ch);
    if (l.empty())
        l.push_back(CertDuplicateCertificateContext(c));
    return l;
}

// ---------------------------------------------------------------- imzalayıcı

struct Imzalayici {
    pdf_pkcs7_signer base;
    int refs = 1;
    PCCERT_CONTEXT cert = nullptr;
    HCERTSTORE depo = nullptr;       // PFX'ten içe aktarılan geçici depo
    std::wstring tsa;
    ~Imzalayici()
    {
        if (cert)
            CertFreeCertificateContext(cert);
        if (depo)
            CertCloseStore(depo, 0);
    }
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

pdf_pkcs7_distinguished_name *dnSertifikadan(fz_context *ctx, PCCERT_CONTEXT c)
{
    return makeDn(ctx, sertifikaAdi(c, CERT_NAME_ATTR_TYPE, false, szOID_COMMON_NAME),
                  sertifikaAdi(c, CERT_NAME_ATTR_TYPE, false, szOID_ORGANIZATION_NAME),
                  sertifikaAdi(c, CERT_NAME_ATTR_TYPE, false, szOID_ORGANIZATIONAL_UNIT_NAME), sertifikaAdi(c, CERT_NAME_EMAIL_TYPE),
                  sertifikaAdi(c, CERT_NAME_ATTR_TYPE, false, szOID_COUNTRY_NAME));
}

pdf_pkcs7_distinguished_name *imzaAdi(fz_context *ctx, pdf_pkcs7_signer *s)
{
    return dnSertifikadan(ctx, reinterpret_cast<Imzalayici *>(s)->cert);
}

size_t enBuyuk(fz_context *, pdf_pkcs7_signer *s)
{
    return reinterpret_cast<Imzalayici *>(s)->tsa.empty() ? 16384 : 32768;
}

QByteArray kodla(LPCSTR yapi, const void *veri)
{
    DWORD n = 0;
    if (!CryptEncodeObject(KODLAMA, yapi, veri, nullptr, &n))
        return {};
    QByteArray b(int(n), 0);
    if (!CryptEncodeObject(KODLAMA, yapi, veri, reinterpret_cast<BYTE *>(b.data()), &n))
        return {};
    b.resize(int(n));
    return b;
}

// İmzaya RFC 3161 zaman damgası ekler
bool zamanDamgasi(Imzalayici *im, QByteArray &mesaj, QString &hata)
{
    HCRYPTMSG h = CryptMsgOpenToDecode(KODLAMA, 0, 0, 0, nullptr, nullptr);
    if (!h || !CryptMsgUpdate(h, reinterpret_cast<const BYTE *>(mesaj.constData()), DWORD(mesaj.size()), TRUE)) {
        hata = QStringLiteral("İmza çözülemedi: %1").arg(sonHata());
        if (h)
            CryptMsgClose(h);
        return false;
    }
    DWORD n = 0;
    CryptMsgGetParam(h, CMSG_ENCRYPTED_DIGEST, 0, nullptr, &n);
    QByteArray imza(int(n), 0);
    if (!CryptMsgGetParam(h, CMSG_ENCRYPTED_DIGEST, 0, imza.data(), &n)) {
        hata = QStringLiteral("İmza değeri okunamadı: %1").arg(sonHata());
        CryptMsgClose(h);
        return false;
    }
    imza.resize(int(n));
    PCRYPT_TIMESTAMP_CONTEXT ts = nullptr;
    CRYPT_TIMESTAMP_PARA tp{};
    tp.fRequestCerts = TRUE;
    if (!CryptRetrieveTimeStamp(im->tsa.c_str(), TIMESTAMP_NO_AUTH_RETRIEVAL, 30000, szOID_NIST_sha256, &tp,
                                reinterpret_cast<const BYTE *>(imza.constData()), DWORD(imza.size()), &ts, nullptr, nullptr)) {
        hata = QStringLiteral("Zaman damgası alınamadı: %1").arg(sonHata());
        CryptMsgClose(h);
        return false;
    }
    CRYPT_ATTR_BLOB deger{ts->cbEncoded, ts->pbEncoded};
    CRYPT_ATTRIBUTE oz{const_cast<LPSTR>(OID_ZAMAN_DAMGASI), 1, &deger};
    const QByteArray ozKod = kodla(PKCS_ATTRIBUTE, &oz);
    CryptMemFree(ts);
    if (ozKod.isEmpty()) {
        hata = QStringLiteral("Zaman damgası özniteliği kodlanamadı.");
        CryptMsgClose(h);
        return false;
    }
    CMSG_CTRL_ADD_SIGNER_UNAUTH_ATTR_PARA ap{};
    ap.cbSize = sizeof ap;
    ap.dwSignerIndex = 0;
    ap.blob.cbData = DWORD(ozKod.size());
    ap.blob.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(ozKod.constData()));
    if (!CryptMsgControl(h, 0, CMSG_CTRL_ADD_SIGNER_UNAUTH_ATTR, &ap)) {
        hata = QStringLiteral("Zaman damgası eklenemedi: %1").arg(sonHata());
        CryptMsgClose(h);
        return false;
    }
    n = 0;
    CryptMsgGetParam(h, CMSG_ENCODED_MESSAGE, 0, nullptr, &n);
    QByteArray yeni(int(n), 0);
    const BOOL ok = CryptMsgGetParam(h, CMSG_ENCODED_MESSAGE, 0, yeni.data(), &n);
    CryptMsgClose(h);
    if (!ok) {
        hata = QStringLiteral("İmza yeniden kodlanamadı.");
        return false;
    }
    yeni.resize(int(n));
    mesaj = yeni;
    return true;
}

int imzalaUygula(fz_context *ctx, Imzalayici *im, fz_stream *in, unsigned char *digest, size_t len, char *hataBuf, size_t hataUz)
{
    QString hata;
    int sonuc = -1;
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE anahtar = 0;
    DWORD anahtarTuru = 0;
    BOOL serbest = FALSE;
    std::vector<PCCERT_CONTEXT> sertifikalar;
    try {
        const QByteArray veri = readAll(ctx, in);
        // Özel anahtar (akıllı kartta ise Windows PIN sorar)
        if (!CryptAcquireCertificatePrivateKey(im->cert, CRYPT_ACQUIRE_ALLOW_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_CACHE_FLAG, nullptr,
                                               &anahtar, &anahtarTuru, &serbest)) {
            hata = QStringLiteral("Özel anahtara erişilemedi (token takılı mı, PIN doğru mu?): %1").arg(sonHata());
        } else {
            sertifikalar = zincir(im->cert, im->depo);
            std::vector<CERT_BLOB> bloblar;
            for (PCCERT_CONTEXT x : sertifikalar)
                bloblar.push_back(CERT_BLOB{x->cbCertEncoded, x->pbCertEncoded});

            FILETIME simdi;
            GetSystemTimeAsFileTime(&simdi);
            const QByteArray zaman = kodla(PKCS_UTC_TIME, &simdi);
            CRYPT_ATTR_BLOB zamanBlob{DWORD(zaman.size()), reinterpret_cast<BYTE *>(const_cast<char *>(zaman.constData()))};
            CRYPT_ATTRIBUTE ozler[1] = {{const_cast<LPSTR>(szOID_RSA_signingTime), 1, &zamanBlob}};

            CMSG_SIGNER_ENCODE_INFO si{};
            si.cbSize = sizeof si;
            si.pCertInfo = im->cert->pCertInfo;
            si.hCryptProv = anahtar;
            si.dwKeySpec = anahtarTuru;
            si.HashAlgorithm.pszObjId = const_cast<LPSTR>(szOID_NIST_sha256);
            si.cAuthAttr = zaman.isEmpty() ? 0 : 1;
            si.rgAuthAttr = ozler;

            CMSG_SIGNED_ENCODE_INFO sei{};
            sei.cbSize = sizeof sei;
            sei.cSigners = 1;
            sei.rgSigners = &si;
            sei.cCertEncoded = DWORD(bloblar.size());
            sei.rgCertEncoded = bloblar.data();

            HCRYPTMSG h = CryptMsgOpenToEncode(KODLAMA, CMSG_DETACHED_FLAG, CMSG_SIGNED, &sei, nullptr, nullptr);
            if (!h) {
                hata = QStringLiteral("İmza iletisi açılamadı: %1").arg(sonHata());
            } else if (!CryptMsgUpdate(h, reinterpret_cast<const BYTE *>(veri.constData()), DWORD(veri.size()), TRUE)) {
                hata = QStringLiteral("İmzalanamadı: %1").arg(sonHata());
                CryptMsgClose(h);
            } else {
                DWORD n = 0;
                CryptMsgGetParam(h, CMSG_CONTENT_PARAM, 0, nullptr, &n);
                QByteArray mesaj(int(n), 0);
                const BOOL ok = CryptMsgGetParam(h, CMSG_CONTENT_PARAM, 0, mesaj.data(), &n);
                CryptMsgClose(h);
                if (!ok) {
                    hata = QStringLiteral("İmza okunamadı: %1").arg(sonHata());
                } else {
                    mesaj.resize(int(n));
                    bool tamam = true;
                    if (!im->tsa.empty())
                        tamam = zamanDamgasi(im, mesaj, hata);
                    if (tamam) {
                        if (size_t(mesaj.size()) > len) {
                            hata = QStringLiteral("İmza ayrılan alana sığmadı (%1 bayt).").arg(mesaj.size());
                        } else {
                            memcpy(digest, mesaj.constData(), size_t(mesaj.size()));
                            sonuc = int(mesaj.size());
                        }
                    }
                }
            }
        }
    } catch (const std::exception &e) {
        hata = QString::fromUtf8(e.what());
    }
    for (PCCERT_CONTEXT x : sertifikalar)
        CertFreeCertificateContext(x);
    if (serbest && anahtar) {
        if (anahtarTuru == CERT_NCRYPT_KEY_SPEC)
            NCryptFreeObject(anahtar);
        else
            CryptReleaseContext(anahtar, 0);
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

void dBirak(fz_context *, pdf_pkcs7_verifier *v) { delete reinterpret_cast<Dogrulayici *>(v); }

// İletideki imzacı sertifikası (çağıran serbest bırakır) ve ileti deposu
PCCERT_CONTEXT imzaci(const unsigned char *sig, size_t len, HCERTSTORE *depoCikis)
{
    HCRYPTMSG h = CryptMsgOpenToDecode(KODLAMA, CMSG_DETACHED_FLAG, 0, 0, nullptr, nullptr);
    if (!h)
        return nullptr;
    PCCERT_CONTEXT c = nullptr;
    if (CryptMsgUpdate(h, sig, DWORD(derLength(sig, len)), TRUE)) {
        DWORD n = 0;
        CryptMsgGetParam(h, CMSG_SIGNER_CERT_INFO_PARAM, 0, nullptr, &n);
        std::vector<BYTE> b(n);
        if (n && CryptMsgGetParam(h, CMSG_SIGNER_CERT_INFO_PARAM, 0, b.data(), &n)) {
            HCERTSTORE depo = CertOpenStore(CERT_STORE_PROV_MSG, KODLAMA, 0, 0, h);
            if (depo) {
                c = CertGetSubjectCertificateFromStore(depo, KODLAMA, reinterpret_cast<PCERT_INFO>(b.data()));
                if (depoCikis)
                    *depoCikis = depo;
                else
                    CertCloseStore(depo, 0);
            }
        }
    }
    CryptMsgClose(h);
    return c;
}

pdf_signature_error ozetDenetle(fz_context *ctx, pdf_pkcs7_verifier *, fz_stream *in, unsigned char *sig, size_t len)
{
    pdf_signature_error e = PDF_SIGNATURE_ERROR_DIGEST_FAILURE;
    try {
        const QByteArray veri = readAll(ctx, in);
        CRYPT_VERIFY_MESSAGE_PARA vp{};
        vp.cbSize = sizeof vp;
        vp.dwMsgAndCertEncodingType = KODLAMA;
        const BYTE *parcalar[1] = {reinterpret_cast<const BYTE *>(veri.constData())};
        DWORD boylar[1] = {DWORD(veri.size())};
        if (CryptVerifyDetachedMessageSignature(&vp, 0, sig, DWORD(derLength(sig, len)), 1, parcalar, boylar, nullptr))
            e = PDF_SIGNATURE_ERROR_OKAY;
    } catch (...) {
    }
    return e;
}

pdf_signature_error sertifikaDenetle(fz_context *, pdf_pkcs7_verifier *, unsigned char *sig, size_t len)
{
    HCERTSTORE depo = nullptr;
    PCCERT_CONTEXT c = imzaci(sig, len, &depo);
    if (!c) {
        if (depo)
            CertCloseStore(depo, 0);
        return PDF_SIGNATURE_ERROR_NO_CERTIFICATE;
    }
    pdf_signature_error e = PDF_SIGNATURE_ERROR_NOT_TRUSTED;
    CERT_CHAIN_PARA para{};
    para.cbSize = sizeof para;
    PCCERT_CHAIN_CONTEXT ch = nullptr;
    if (CertGetCertificateChain(nullptr, c, nullptr, depo, &para, 0, nullptr, &ch) && ch) {
        const DWORD durum = ch->TrustStatus.dwErrorStatus;
        if (durum == CERT_TRUST_NO_ERROR)
            e = PDF_SIGNATURE_ERROR_OKAY;
        else if ((durum & CERT_TRUST_IS_UNTRUSTED_ROOT) && ch->cChain > 0 && ch->rgpChain[0]->cElement == 1)
            e = PDF_SIGNATURE_ERROR_SELF_SIGNED;
        else if (durum & CERT_TRUST_IS_UNTRUSTED_ROOT)
            e = PDF_SIGNATURE_ERROR_SELF_SIGNED_IN_CHAIN;
        else
            e = PDF_SIGNATURE_ERROR_NOT_TRUSTED;
        CertFreeCertificateChain(ch);
    }
    CertFreeCertificateContext(c);
    if (depo)
        CertCloseStore(depo, 0);
    return e;
}

pdf_pkcs7_distinguished_name *imzaciAdi(fz_context *ctx, pdf_pkcs7_verifier *, unsigned char *sig, size_t len)
{
    PCCERT_CONTEXT c = imzaci(sig, len, nullptr);
    if (!c)
        return nullptr;
    pdf_pkcs7_distinguished_name *dn = dnSertifikadan(ctx, c);
    CertFreeCertificateContext(c);
    return dn;
}

HCERTSTORE pfxDeposu(const QString &path, const QString &password)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw MuError("Sertifika dosyası açılamadı.");
    QByteArray veri = f.readAll();
    CRYPT_DATA_BLOB b{DWORD(veri.size()), reinterpret_cast<BYTE *>(veri.data())};
    const std::wstring pw = password.toStdWString();
    HCERTSTORE depo = PFXImportCertStore(&b, pw.c_str(), PKCS12_NO_PERSIST_KEY | PKCS12_ALLOW_OVERWRITE_KEY);
    if (!depo)
        depo = PFXImportCertStore(&b, pw.c_str(), CRYPT_USER_KEYSET);
    if (!depo)
        throw MuError("Sertifika parolası yanlış ya da dosya okunamadı.");
    return depo;
}

PCCERT_CONTEXT anahtarliSertifika(HCERTSTORE depo)
{
    PCCERT_CONTEXT c = nullptr, bulunan = nullptr;
    while ((c = CertEnumCertificatesInStore(depo, c)) != nullptr) {
        if (!ozellik(c, CERT_KEY_PROV_INFO_PROP_ID).isEmpty() || !ozellik(c, CERT_KEY_CONTEXT_PROP_ID).isEmpty() ||
            !ozellik(c, CERT_NCRYPT_KEY_HANDLE_PROP_ID).isEmpty()) {
            bulunan = CertDuplicateCertificateContext(c);
            CertFreeCertificateContext(c);
            break;
        }
    }
    return bulunan;
}

} // namespace

bool supported() { return true; }

bool verifyAttachedCms(const QByteArray &der)
{
    CRYPT_VERIFY_MESSAGE_PARA vp{};
    vp.cbSize = sizeof vp;
    vp.dwMsgAndCertEncodingType = KODLAMA;
    return CryptVerifyMessageSignature(&vp, 0, reinterpret_cast<const BYTE *>(der.constData()), DWORD(der.size()), nullptr, nullptr, nullptr) != FALSE;
}

QList<CertInfo> storeCertificates()
{
    QList<CertInfo> l;
    HCERTSTORE depo = CertOpenSystemStoreW(0, L"MY");
    if (!depo)
        return l;
    PCCERT_CONTEXT c = nullptr;
    while ((c = CertEnumCertificatesInStore(depo, c)) != nullptr) {
        CertInfo i = bilgi(c);
        if (i.hasPrivateKey)
            l.append(i);
    }
    CertCloseStore(depo, 0);
    return l;
}

CertInfo pfxInfo(const QString &path, const QString &password)
{
    HCERTSTORE depo = pfxDeposu(path, password);
    PCCERT_CONTEXT c = anahtarliSertifika(depo);
    if (!c) {
        CertCloseStore(depo, 0);
        throw MuError("PFX dosyasında özel anahtarlı sertifika yok.");
    }
    CertInfo i = bilgi(c);
    CertFreeCertificateContext(c);
    CertCloseStore(depo, 0);
    return i;
}

pdf_pkcs7_signer *makeSigner(const SignerSource &src, const SignOptions &opt)
{
    auto *im = new Imzalayici;
    try {
        if (src.kind == SignerSource::Kind::PfxFile) {
            im->depo = pfxDeposu(src.pfxPath, src.password);
            im->cert = anahtarliSertifika(im->depo);
            if (!im->cert)
                throw MuError("PFX dosyasında özel anahtarlı sertifika yok.");
        } else {
            HCERTSTORE depo = CertOpenSystemStoreW(0, L"MY");
            if (!depo)
                throw MuError("Windows sertifika deposu açılamadı.");
            const QByteArray parmak = QByteArray::fromHex(src.thumbprint.toLatin1());
            CRYPT_HASH_BLOB hb{DWORD(parmak.size()), reinterpret_cast<BYTE *>(const_cast<char *>(parmak.constData()))};
            im->cert = CertFindCertificateInStore(depo, KODLAMA, 0, CERT_FIND_SHA1_HASH, &hb, nullptr);
            CertCloseStore(depo, 0);
            if (!im->cert)
                throw MuError("Seçilen sertifika depoda bulunamadı (token çıkarılmış olabilir).");
        }
    } catch (...) {
        delete im;
        throw;
    }
    im->tsa = opt.tsaUrl.trimmed().toStdWString();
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
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE key = 0;
    PCCERT_CONTEXT cert = nullptr;
    HCERTSTORE bellek = nullptr;
    const std::wstring kap = (QStringLiteral("PDFAtolyesi-") + QUuid::createUuid().toString(QUuid::WithoutBraces)).toStdWString();
    QString hata;
    auto temizle = [&] {
        if (cert) CertFreeCertificateContext(cert);
        if (bellek) CertCloseStore(bellek, 0);
        if (key) NCryptDeleteKey(key, 0);   // anahtar PFX'e aktarıldıktan sonra depodan silinir
        if (prov) NCryptFreeObject(prov);
    };
    do {
        if (NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS) { hata = QStringLiteral("Anahtar sağlayıcısı açılamadı."); break; }
        if (NCryptCreatePersistedKey(prov, &key, BCRYPT_RSA_ALGORITHM, kap.c_str(), AT_SIGNATURE, 0) != ERROR_SUCCESS) { hata = QStringLiteral("Anahtar oluşturulamadı."); break; }
        DWORD uzunluk = 2048, disa = NCRYPT_ALLOW_EXPORT_FLAG | NCRYPT_ALLOW_PLAINTEXT_EXPORT_FLAG;
        NCryptSetProperty(key, NCRYPT_LENGTH_PROPERTY, reinterpret_cast<PBYTE>(&uzunluk), sizeof uzunluk, 0);
        NCryptSetProperty(key, NCRYPT_EXPORT_POLICY_PROPERTY, reinterpret_cast<PBYTE>(&disa), sizeof disa, 0);
        if (NCryptFinalizeKey(key, 0) != ERROR_SUCCESS) { hata = QStringLiteral("Anahtar tamamlanamadı."); break; }

        auto tirnak = [](QString s) { return QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"'); };
        QString ad = QStringLiteral("CN=") + tirnak(cn);
        if (!org.isEmpty()) ad += QStringLiteral(", O=") + tirnak(org);
        if (!email.isEmpty()) ad += QStringLiteral(", E=") + tirnak(email);
        ad += QStringLiteral(", C=TR");
        const std::wstring adW = ad.toStdWString();
        DWORD n = 0;
        if (!CertStrToNameW(X509_ASN_ENCODING, adW.c_str(), CERT_X500_NAME_STR | CERT_NAME_STR_COMMA_FLAG, nullptr, nullptr, &n, nullptr)) { hata = QStringLiteral("Sertifika adı oluşturulamadı: %1").arg(sonHata()); break; }
        std::vector<BYTE> adKod(n);
        CertStrToNameW(X509_ASN_ENCODING, adW.c_str(), CERT_X500_NAME_STR | CERT_NAME_STR_COMMA_FLAG, nullptr, adKod.data(), &n, nullptr);
        CERT_NAME_BLOB ozne{n, adKod.data()};

        CRYPT_KEY_PROV_INFO pi{};
        pi.pwszContainerName = const_cast<LPWSTR>(kap.c_str());
        pi.pwszProvName = const_cast<LPWSTR>(MS_KEY_STORAGE_PROVIDER);
        pi.dwProvType = 0;
        pi.dwKeySpec = 0;
        CRYPT_ALGORITHM_IDENTIFIER alg{};
        alg.pszObjId = const_cast<LPSTR>(szOID_RSA_SHA256RSA);
        SYSTEMTIME bas, son;
        GetSystemTime(&bas);
        son = bas;
        son.wYear = WORD(son.wYear + years);
        if (son.wMonth == 2 && son.wDay == 29)
            son.wDay = 28;
        // anahtar kullanımı: sayısal imza + inkar edilemezlik
        BYTE kullanim = CERT_DIGITAL_SIGNATURE_KEY_USAGE | CERT_NON_REPUDIATION_KEY_USAGE;
        CRYPT_BIT_BLOB kb{1, &kullanim, 0};
        const QByteArray kKod = kodla(X509_KEY_USAGE, &kb);
        CERT_EXTENSION ekler[1] = {{const_cast<LPSTR>(szOID_KEY_USAGE), TRUE,
                                    {DWORD(kKod.size()), reinterpret_cast<BYTE *>(const_cast<char *>(kKod.constData()))}}};
        CERT_EXTENSIONS ek{1, ekler};
        cert = CertCreateSelfSignCertificate(key, &ozne, 0, &pi, &alg, &bas, &son, &ek);
        if (!cert) { hata = QStringLiteral("Sertifika oluşturulamadı: %1").arg(sonHata()); break; }
        bellek = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
        if (!bellek || !CertAddCertificateContextToStore(bellek, cert, CERT_STORE_ADD_ALWAYS, nullptr)) { hata = QStringLiteral("Geçici depo hatası."); break; }
        const std::wstring pw = password.toStdWString();
        CRYPT_DATA_BLOB pfx{0, nullptr};
        const DWORD bayrak = EXPORT_PRIVATE_KEYS | REPORT_NOT_ABLE_TO_EXPORT_PRIVATE_KEY | REPORT_NO_PRIVATE_KEY;
        if (!PFXExportCertStoreEx(bellek, &pfx, pw.c_str(), nullptr, bayrak)) { hata = QStringLiteral("PFX boyutu alınamadı: %1").arg(sonHata()); break; }
        std::vector<BYTE> pfxVeri(pfx.cbData);
        pfx.pbData = pfxVeri.data();
        if (!PFXExportCertStoreEx(bellek, &pfx, pw.c_str(), nullptr, bayrak)) { hata = QStringLiteral("PFX yazılamadı: %1").arg(sonHata()); break; }
        QFile f(pfxPath);
        if (!f.open(QIODevice::WriteOnly) || f.write(reinterpret_cast<const char *>(pfx.pbData), qint64(pfx.cbData)) != qint64(pfx.cbData)) { hata = QStringLiteral("Sertifika dosyası yazılamadı."); break; }
    } while (false);
    temizle();
    if (!hata.isEmpty())
        throw MuError(hata.toStdString());
}

} // namespace pa::sig::platform

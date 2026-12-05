#pragma once
// Dijital imza: imzalama (PFX dosyası ya da Windows sertifika deposu — USB tokenlı
// e-imza dahil), zaman damgası, doğrulama, temizleme ve kendinden imzalı sertifika.
//
// Platform katmanı: Windows'ta CryptoAPI (sertifika deposundaki akıllı kart/token
// sertifikaları kendi PIN penceresini açar), diğer sistemlerde OpenSSL.

#include <QDateTime>
#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>
#include <functional>
#include <QStringList>

namespace pa {
class Document;

namespace sig {

struct CertInfo {
    QString subject, issuer, serial, thumbprint, email;
    QDateTime validFrom, validTo;
    bool hasPrivateKey = false;
    bool smartCard = false;          // donanım (akıllı kart / USB token) anahtarı
    QString displayName() const;
};

struct SignerSource {
    enum class Kind { PfxFile, Store } kind = Kind::PfxFile;
    QString pfxPath, password;
    QString thumbprint;              // Store için (SHA-1, onaltılık)
};

struct SignOptions {
    QString reason, location;
    QString tsaUrl;                  // boş = zaman damgası yok
    QImage graphic;                  // imza resmi (boş olabilir)
    bool showName = true, showDate = true, showDn = false, showLabels = true;
    // RFC 3161 isteğini gönderip yanıtı döndüren işlev (Windows dışı; arayüz sağlar)
    std::function<QByteArray(const QString &url, const QByteArray &request)> tsaPost;
    // Sertifikalama (DocMDP): 0 = normal onay imzası; 1 = hiçbir değişikliğe izin verme;
    // 2 = form doldurma ve imzalamaya izin ver; 3 = ayrıca açıklama (not) eklemeye izin ver.
    // Yalnızca belgedeki ilk imza sertifikalama imzası olabilir.
    int certify = 0;
};

// Ağ işlevi: contentType boşsa GET, doluysa POST (gövde = body). Hata/boş yanıt = boş dizi.
using HttpFn = std::function<QByteArray(const QString &url, const QByteArray &body, const QString &contentType)>;

struct LtvOptions {
    HttpFn http;                     // OCSP/CRL/ara sertifika/zaman damgası için
    bool timestamp = true;           // sonunda belge zaman damgası ekle
    QString tsaUrl;                  // zaman damgası sunucusu (timestamp=true ise gerekli)
};

struct LtvReport {
    int signatures = 0;              // işlenen imza sayısı
    int certs = 0, ocsps = 0, crls = 0;
    bool timestamped = false;
    QStringList warnings;            // eksik kalan iptal bilgileri vb.
};

struct SigStatus {
    int page = -1;
    int id = 0;
    QString field;
    bool isSigned = false;
    QString signer;
    QDateTime date;
    QString reason, location;
    bool digestOk = false;           // belge imzadan sonra değişmemiş
    bool certOk = false;             // sertifika güvenilir
    QString digestText, certText;
    bool changedAfter = false;       // imzadan sonra artımlı değişiklik
    bool hasTimestamp = false;       // imzanın içinde RFC 3161 zaman damgası var
    // --- ayrıntılı rapor alanları ---
    bool isDocTimestamp = false;     // bu alan bir belge zaman damgasıdır (imza değil)
    int certifyLevel = 0;            // 0 yok, 1..3 DocMDP izin düzeyi
    QDateTime timestampTime;         // güvenilir zaman damgası zamanı (varsa)
    bool timestampOk = false;        // damganın özeti belgeyle eşleşiyor ve damga imzası geçerli
    QString timestampText;
    CertInfo signerCert;             // imzacı sertifikası (ad, veren, seri, geçerlilik)
    QString hashAlgorithm, subFilter;
    bool ltv = false;                // imzacı sertifika zinciri için iptal bilgisi belgede gömülü
    int ltvMissing = 0;              // iptal bilgisi eksik sertifika sayısı
    QString ltvText;
    bool revoked = false;            // gömülü OCSP/CRL imzacı sertifikasını iptal edilmiş gösteriyor
};

bool supported();                    // bu derlemede imzalama var mı
QList<CertInfo> storeCertificates(); // Windows: Kişisel depodaki özel anahtarlı sertifikalar
CertInfo pfxInfo(const QString &path, const QString &password);   // parola yanlışsa MuError

// Var olan imza alanını imzalar ve belgeyi outPath'e kaydeder (mümkünse artımlı).
void signField(Document &doc, int page, int widgetId, const SignerSource &src, const SignOptions &opt,
               const QString &outPath);
// Yeni imza alanı oluşturup imzalar
void signNew(Document &doc, int page, QRectF rect, const SignerSource &src, const SignOptions &opt,
             const QString &outPath);

QList<SigStatus> verifyAll(const Document &doc);
// Doğrulama sonuçlarının yazdırılabilir HTML raporu (belge adı, imza ayrıntıları, uyarılar)
QString verificationReportHtml(const Document &doc, const QList<SigStatus> &list);

// Uzun süreli doğrulama (PAdES-LTV): imzacı ve zaman damgası zincirleri için OCSP/CRL ve ara
// sertifikaları belgenin DSS sözlüğüne (VRI ile) ekler, ardından belge zaman damgası koyar.
// Artımlı kaydeder; önceki imzalar bozulmaz. Belgede en az bir imza olmalı.
LtvReport addValidationInfo(Document &doc, const LtvOptions &opt, const QString &outPath);
// Yalnızca belge zaman damgası (RFC 3161, görünmez) ekler
void addDocumentTimestamp(Document &doc, const QString &tsaUrl, const HttpFn &http, const QString &outPath);
void clearSignature(Document &doc, int page, int widgetId);
int clearAll(Document &doc);

// Kendinden imzalı sertifika (PFX) oluşturur
void createSelfSigned(const QString &pfxPath, const QString &password, const QString &commonName,
                      const QString &organization, const QString &email, int years);

} // namespace sig
} // namespace pa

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
    bool hasTimestamp = false;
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
void clearSignature(Document &doc, int page, int widgetId);
int clearAll(Document &doc);

// Kendinden imzalı sertifika (PFX) oluşturur
void createSelfSigned(const QString &pfxPath, const QString &password, const QString &commonName,
                      const QString &organization, const QString &email, int years);

} // namespace sig
} // namespace pa

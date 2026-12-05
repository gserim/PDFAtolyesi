#pragma once
// İmza platform katmanı (iç arayüz). SignWindows.cpp ya da SignOpenSSL.cpp uygular.

#include <QByteArray>
#include <QList>
#include <QString>

#include "core/MuContext.h"
#include "core/Signatures.h"

namespace pa::sig::platform {

bool supported();
// MuPDF imzalayıcısı (başvuru sayısı 1). Hata: MuError.
pdf_pkcs7_signer *makeSigner(const SignerSource &src, const SignOptions &opt);
pdf_pkcs7_verifier *makeVerifier();
QList<CertInfo> storeCertificates();
CertInfo pfxInfo(const QString &path, const QString &password);
void createSelfSigned(const QString &pfxPath, const QString &password, const QString &cn, const QString &org,
                      const QString &email, int years);

// Gömülü içerikli (zaman damgası belirteci gibi) CMS iletisinin imzasını doğrular
bool verifyAttachedCms(const QByteArray &der);

// Ortak yardımcılar
// /Contents tamponunun sonundaki sıfır dolgusunu atarak DER uzunluğunu bulur
size_t derLength(const unsigned char *p, size_t n);
// MuPDF'in serbest bırakacağı ayırt edici ad
pdf_pkcs7_distinguished_name *makeDn(fz_context *ctx, const QString &cn, const QString &o, const QString &ou,
                                     const QString &email, const QString &c);
// Akış içeriğini (imzalanan bayt aralıkları) okur
QByteArray readAll(fz_context *ctx, fz_stream *in);

} // namespace pa::sig::platform

#pragma once
// Toplu işlem: bir dosya listesine sırayla uygulanacak adımlar. Adımlar JSON olarak kaydedilip
// yüklenebilir (işlem şablonları). Bir dosyadaki hata diğerlerini durdurmaz.

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <functional>

namespace pa {
class Document;
}

namespace pa::batch {

// Kaydetme sırasında adımların istediği ayarlar
struct SaveHints {
    bool encrypt = false;
    QString userPassword, ownerPassword;
    int permissions = -1;
    bool removeEncryption = false;
    bool linearize = false;
    bool garbage = true;
};

struct Step {
    QString kind;
    QVariantMap params;
};

struct Job {
    QStringList files;
    QList<Step> steps;
    QString outDir;                  // boşsa kaynakla aynı klasör
    QString suffix = QStringLiteral("_islendi");
    bool overwrite = false;          // true: var olan dosyanın üzerine yazar (suffix boşsa kaynak da ezilir)
    bool savePdf = true;             // false: yalnızca dışa aktarım adımlarının çıktıları
    QString password;                // parolalı girdiler için
    QString tessdata;                // OCR dil verisi klasörü
};

struct Result {
    QString file;
    QString output;                  // yazılan PDF ("" = yazılmadı)
    QStringList extra;               // dışa aktarılan diğer dosyalar
    QString error;
    bool ok = false;
};

// Desteklenen adım türleri ve Türkçe başlıkları
QStringList kinds();
QString title(const QString &kind);
// Adımın kısa özeti ("Filigran: GİZLİ")
QString summary(const Step &s);

QByteArray stepsToJson(const QList<Step> &steps);
QList<Step> stepsFromJson(const QByteArray &data);   // hatalıysa MuError

// progress(dosyaIndeksi, toplam, ileti): false döndürürse kalan dosyalar atlanır
using Progress = std::function<bool(int index, int total, const QString &message)>;
QList<Result> run(const Job &job, const Progress &progress = {});

// Tek bir belgeye adımları uygular (çıktı dosyaları outDir/baseName altında oluşur)
void applySteps(Document &doc, const QList<Step> &steps, const Job &job, const QString &baseName,
                QStringList *extraFiles, SaveHints *hints);

} // namespace pa::batch

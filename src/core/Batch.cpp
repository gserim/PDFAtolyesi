#include "core/Batch.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/Annotations.h"
#include "core/Convert.h"
#include "core/Document.h"
#include "core/Editing.h"
#include "core/PageMarks.h"
#include "core/PageOps.h"

namespace pa::batch {

namespace {

struct Tur {
    const char *kind;
    const char *baslik;
};
const Tur kTurler[] = {
    {"filigran", "Filigran ekle"},
    {"sayfa_no", "Sayfa numarası ekle"},
    {"ust_alt", "Üstbilgi / altbilgi ekle"},
    {"bates", "Bates numarası ekle"},
    {"resim_sikistir", "Resimleri sıkıştır"},
    {"gri", "Gri tonlamaya çevir"},
    {"ocr", "OCR (aranabilir yap)"},
    {"karart", "Metin bul ve karart"},
    {"temizle", "Belgeyi temizle (gizli veriler)"},
    {"yorum_duzlestir", "Yorumları düzleştir"},
    {"form_duzlestir", "Formu düzleştir"},
    {"dondur", "Sayfaları döndür"},
    {"sayfa_sil", "Sayfaları sil"},
    {"sayfa_sec", "Yalnızca bu sayfaları tut"},
    {"kirp_oto", "Boş kenarları otomatik kırp"},
    {"yer_imi_baslik", "Başlıklardan yer imi oluştur"},
    {"meta", "Belge bilgilerini ayarla"},
    {"parola", "Parola koy"},
    {"parola_kaldir", "Parolayı kaldır"},
    {"optimize", "Kaydetme ayarları (küçült, hızlı web)"},
    {"aktar", "Başka biçime aktar"},
};

QColor renk(const QVariantMap &p, const char *k, const QColor &v)
{
    const QString s = p.value(QString::fromLatin1(k)).toString();
    return s.isEmpty() ? v : QColor(s);
}

QList<int> sayfalar(const Document &d, const QVariantMap &p)
{
    return pages::parseRanges(p.value(QStringLiteral("sayfalar")).toString(), d.pageCount());
}

QString benzersiz(const QString &yol)
{
    if (!QFile::exists(yol))
        return yol;
    const QFileInfo fi(yol);
    for (int i = 2; i < 1000; ++i) {
        const QString y = fi.absoluteDir().filePath(QStringLiteral("%1 (%2).%3").arg(fi.completeBaseName()).arg(i).arg(fi.suffix()));
        if (!QFile::exists(y))
            return y;
    }
    return yol;
}

} // namespace

QStringList kinds()
{
    QStringList l;
    for (const Tur &t : kTurler)
        l << QString::fromLatin1(t.kind);
    return l;
}

QString title(const QString &kind)
{
    for (const Tur &t : kTurler)
        if (kind == QLatin1String(t.kind))
            return QString::fromUtf8(t.baslik);
    return kind;
}

QString summary(const Step &s)
{
    const QVariantMap &p = s.params;
    QString ek;
    if (s.kind == QLatin1String("filigran"))
        ek = p.value(QStringLiteral("metin")).toString();
    else if (s.kind == QLatin1String("sayfa_no"))
        ek = p.value(QStringLiteral("bicim")).toString();
    else if (s.kind == QLatin1String("resim_sikistir"))
        ek = QStringLiteral("%1 DPI, kalite %2").arg(p.value(QStringLiteral("dpi")).toInt()).arg(p.value(QStringLiteral("kalite")).toInt());
    else if (s.kind == QLatin1String("ocr"))
        ek = p.value(QStringLiteral("dil")).toString();
    else if (s.kind == QLatin1String("dondur"))
        ek = QStringLiteral("%1°").arg(p.value(QStringLiteral("aci")).toInt());
    else if (s.kind == QLatin1String("aktar"))
        ek = p.value(QStringLiteral("bicim")).toString();
    else if (s.kind == QLatin1String("sayfa_sil") || s.kind == QLatin1String("sayfa_sec"))
        ek = p.value(QStringLiteral("sayfalar")).toString();
    else if (s.kind == QLatin1String("karart"))
        ek = p.value(QStringLiteral("desenler")).toStringList().join(QStringLiteral(", "));
    return ek.isEmpty() ? title(s.kind) : QStringLiteral("%1: %2").arg(title(s.kind), ek);
}

QByteArray stepsToJson(const QList<Step> &steps)
{
    QJsonArray a;
    for (const Step &s : steps)
        a.append(QJsonObject{{QStringLiteral("tur"), s.kind}, {QStringLiteral("ayar"), QJsonObject::fromVariantMap(s.params)}});
    return QJsonDocument(QJsonObject{{QStringLiteral("surum"), 1}, {QStringLiteral("adimlar"), a}}).toJson(QJsonDocument::Indented);
}

QList<Step> stepsFromJson(const QByteArray &data)
{
    QJsonParseError e;
    const QJsonDocument j = QJsonDocument::fromJson(data, &e);
    if (j.isNull() || !j.isObject())
        throw MuError("İşlem şablonu okunamadı: " + e.errorString().toStdString());
    QList<Step> r;
    for (const QJsonValue &v : j.object().value(QStringLiteral("adimlar")).toArray()) {
        Step s;
        s.kind = v.toObject().value(QStringLiteral("tur")).toString();
        s.params = v.toObject().value(QStringLiteral("ayar")).toObject().toVariantMap();
        if (!kinds().contains(s.kind))
            throw MuError("Bilinmeyen adım türü: " + s.kind.toStdString());
        r.append(s);
    }
    return r;
}

void applySteps(Document &doc, const QList<Step> &steps, const Job &job, const QString &baseName, QStringList *extraFiles,
                SaveHints *hints)
{
    for (const Step &s : steps) {
        const QVariantMap &p = s.params;
        const QString k = s.kind;
        auto str = [&](const char *a) { return p.value(QString::fromLatin1(a)).toString(); };
        auto num = [&](const char *a, double v) { return p.contains(QString::fromLatin1(a)) ? p.value(QString::fromLatin1(a)).toDouble() : v; };
        auto bayrak = [&](const char *a, bool v) { return p.contains(QString::fromLatin1(a)) ? p.value(QString::fromLatin1(a)).toBool() : v; };

        if (k == QLatin1String("filigran")) {
            const QList<int> sf = sayfalar(doc, p);
            if (!str("resim").isEmpty()) {
                marks::ImageWatermark w;
                w.image = QImage(str("resim"));
                if (w.image.isNull())
                    throw MuError("Filigran resmi açılamadı: " + str("resim").toStdString());
                w.scale = num("olcek", 50) / 100.0;
                w.opacity = num("opaklik", 25) / 100.0;
                w.rotation = num("aci", 0);
                w.behind = bayrak("arka", false);
                marks::addImageWatermark(doc, sf, w);
            } else {
                marks::TextWatermark w;
                w.text = str("metin");
                w.fontSize = num("boyut", 72);
                w.color = renk(p, "renk", QColor(200, 30, 30));
                w.opacity = num("opaklik", 25) / 100.0;
                w.rotation = num("aci", 45);
                w.behind = bayrak("arka", false);
                marks::addTextWatermark(doc, sf, w);
            }
        } else if (k == QLatin1String("sayfa_no")) {
            marks::addPageNumbers(doc, sayfalar(doc, p), str("bicim").isEmpty() ? QStringLiteral("Sayfa <<sayfa>> / <<toplam>>") : str("bicim"),
                                  marks::Bates::Pos(int(num("konum", 1))), num("boyut", 10), int(num("bas", 1)));
        } else if (k == QLatin1String("ust_alt")) {
            marks::HeaderFooter h;
            h.topLeft = str("us"); h.topCenter = str("uo"); h.topRight = str("ug");
            h.bottomLeft = str("as"); h.bottomCenter = str("ao"); h.bottomRight = str("ag");
            h.fontSize = num("boyut", 10);
            h.color = renk(p, "renk", Qt::black);
            h.startNumber = int(num("bas", 1));
            h.fileName = baseName + QStringLiteral(".pdf");
            marks::addHeaderFooter(doc, sayfalar(doc, p), h);
        } else if (k == QLatin1String("bates")) {
            marks::Bates b;
            b.prefix = str("on"); b.suffix = str("son");
            b.start = int(num("bas", 1)); b.digits = int(num("hane", 6));
            b.pos = marks::Bates::Pos(int(num("konum", 0)));
            b.fontSize = num("boyut", 10);
            marks::addBates(doc, sayfalar(doc, p), b);
        } else if (k == QLatin1String("resim_sikistir")) {
            convert::recompressImages(doc, int(num("dpi", 150)), int(num("kalite", 75)));
        } else if (k == QLatin1String("gri")) {
            convert::toGrayscale(doc);
        } else if (k == QLatin1String("ocr")) {
            if (!convert::ocrAvailable())
                throw MuError("Bu derlemede OCR yok.");
            const QString veri = job.tessdata.isEmpty() ? str("tessdata") : job.tessdata;
            if (veri.isEmpty())
                throw MuError("OCR dil verisi klasörü bulunamadı.");
            QList<int> sf = sayfalar(doc, p);
            if (bayrak("atla", true)) {
                QList<int> bos;
                for (int n : sf)
                    if (doc.pageText(n).trimmed().size() < 20)
                        bos.append(n);
                sf = bos;
            }
            if (!sf.isEmpty())
                convert::ocrPages(doc, sf, str("dil").isEmpty() ? QStringLiteral("tur+eng") : str("dil"), veri, int(num("dpi", 300)));
        } else if (k == QLatin1String("karart")) {
            const QList<int> sf = sayfalar(doc, p);
            int n = 0;
            const auto kaliplar = edit::redactionPatterns();
            for (const QString &d : p.value(QStringLiteral("desenler")).toStringList()) {
                QString re = d;
                bool regex = bayrak("regex", false);
                for (const auto &kp : kaliplar)
                    if (kp.first == d) {
                        re = kp.second;
                        regex = true;
                    }
                if (!re.isEmpty())
                    n += edit::markSearch(doc, re, regex, sf);
            }
            if (n)
                edit::applyRedactions(doc, edit::RedactOptions());
        } else if (k == QLatin1String("temizle")) {
            edit::SanitizeOptions o;
            o.metadata = bayrak("meta", true);
            o.javascript = bayrak("js", true);
            o.embeddedFiles = bayrak("ek", true);
            o.thumbnails = bayrak("kucuk", true);
            o.privateData = bayrak("ozel", true);
            o.comments = bayrak("yorum", false);
            o.links = bayrak("bag", false);
            o.hiddenLayers = bayrak("katman", false);
            o.forms = bayrak("form", false);
            edit::sanitize(doc, o);
        } else if (k == QLatin1String("yorum_duzlestir")) {
            annots::flatten(doc);
        } else if (k == QLatin1String("form_duzlestir")) {
            edit::SanitizeOptions o;
            o.metadata = o.javascript = o.embeddedFiles = o.thumbnails = o.privateData = false;
            o.forms = true;
            edit::sanitize(doc, o);
        } else if (k == QLatin1String("dondur")) {
            pages::rotate(doc, sayfalar(doc, p), int(num("aci", 90)));
        } else if (k == QLatin1String("sayfa_sil")) {
            const QList<int> sf = sayfalar(doc, p);
            if (sf.size() >= doc.pageCount())
                throw MuError("Tüm sayfalar silinemez.");
            pages::remove(doc, sf);
        } else if (k == QLatin1String("sayfa_sec")) {
            const QList<int> tut = sayfalar(doc, p);
            QList<int> sil;
            for (int i = 0; i < doc.pageCount(); ++i)
                if (!tut.contains(i))
                    sil.append(i);
            if (tut.isEmpty())
                throw MuError("Tutulacak sayfa yok.");
            if (!sil.isEmpty())
                pages::remove(doc, sil);
        } else if (k == QLatin1String("kirp_oto")) {
            marks::autoCrop(doc, sayfalar(doc, p), num("pay", 14));
        } else if (k == QLatin1String("yer_imi_baslik")) {
            const auto bas = edit::headingsOutline(doc);
            if (!bas.empty())
                doc.setOutline(bas);
        } else if (k == QLatin1String("meta")) {
            if (!str("baslik").isEmpty()) doc.setMetadata(FZ_META_INFO_TITLE, str("baslik"));
            if (!str("yazar").isEmpty()) doc.setMetadata(FZ_META_INFO_AUTHOR, str("yazar"));
            if (!str("konu").isEmpty()) doc.setMetadata(FZ_META_INFO_SUBJECT, str("konu"));
            if (!str("anahtar").isEmpty()) doc.setMetadata(FZ_META_INFO_KEYWORDS, str("anahtar"));
        } else if (k == QLatin1String("parola")) {
            if (str("kullanici").isEmpty() && str("sahip").isEmpty())
                throw MuError("Parola boş olamaz.");
            hints->encrypt = true;
            hints->removeEncryption = false;
            hints->userPassword = str("kullanici");
            hints->ownerPassword = str("sahip").isEmpty() ? str("kullanici") : str("sahip");
            hints->permissions = p.contains(QStringLiteral("izinler")) ? p.value(QStringLiteral("izinler")).toInt() : -1;
        } else if (k == QLatin1String("parola_kaldir")) {
            hints->removeEncryption = true;
            hints->encrypt = false;
        } else if (k == QLatin1String("optimize")) {
            hints->linearize = bayrak("hizli_web", false);
            hints->garbage = bayrak("kucult", true);
        } else if (k == QLatin1String("aktar")) {
            const QString bicim = str("bicim").toLower();
            const QDir dir(job.outDir.isEmpty() ? QDir::currentPath() : job.outDir);
            QString hedef;
            auto yol = [&](const char *uz) { return benzersiz(dir.filePath(baseName + QString::fromLatin1(uz))); };
            if (bicim == QLatin1String("docx")) { hedef = yol(".docx"); convert::exportWord(doc, hedef, QStringLiteral("docx")); }
            else if (bicim == QLatin1String("odt")) { hedef = yol(".odt"); convert::exportWord(doc, hedef, QStringLiteral("odt")); }
            else if (bicim == QLatin1String("xlsx")) { hedef = yol(".xlsx"); convert::exportExcel(doc, hedef); }
            else if (bicim == QLatin1String("pptx")) { hedef = yol(".pptx"); convert::exportPowerPoint(doc, hedef, int(num("dpi", 150))); }
            else if (bicim == QLatin1String("txt")) { hedef = yol(".txt"); convert::exportText(doc, hedef); }
            else if (bicim == QLatin1String("html")) { hedef = yol(".html"); convert::exportHtml(doc, hedef); }
            else if (bicim == QLatin1String("md")) { hedef = yol(".md"); convert::exportMarkdown(doc, hedef); }
            else if (bicim == QLatin1String("pdfa")) { hedef = yol("_PDFA.pdf"); convert::exportPdfA(doc, hedef); }
            else if (bicim == QLatin1String("png") || bicim == QLatin1String("jpg") || bicim == QLatin1String("tiff")) {
                QList<int> tum;
                for (int i = 0; i < doc.pageCount(); ++i)
                    tum.append(i);
                const QStringList d = convert::exportImages(doc, tum, dir.absolutePath(), baseName, bicim.toUpper(), int(num("dpi", 150)),
                                                            int(num("kalite", 90)));
                if (extraFiles)
                    *extraFiles += d;
                continue;
            } else {
                throw MuError("Bilinmeyen aktarım biçimi: " + bicim.toStdString());
            }
            if (extraFiles)
                extraFiles->append(hedef);
        }
    }
}

QList<Result> run(const Job &job, const Progress &progress)
{
    QList<Result> sonuc;
    if (!job.outDir.isEmpty())
        QDir().mkpath(job.outDir);
    const int n = job.files.size();
    for (int i = 0; i < n; ++i) {
        const QString dosya = job.files[i];
        const QFileInfo fi(dosya);
        Result r;
        r.file = dosya;
        if (progress && !progress(i, n, fi.fileName()))
            break;
        try {
            Document d;
            d.setJournalEnabled(false);
            d.open(dosya);
            if (d.needsPassword() && !d.authenticate(job.password))
                throw MuError("Parola gerekli ya da yanlış.");
            if (!d.isPdf())
                throw MuError("PDF değil.");
            const QString taban = fi.completeBaseName();
            Job j = job;
            if (j.outDir.isEmpty())
                j.outDir = fi.absolutePath();
            SaveHints h;
            applySteps(d, job.steps, j, taban, &r.extra, &h);
            if (job.savePdf) {
                const QDir cikDir(j.outDir);
                QString hedef = cikDir.filePath(taban + job.suffix + QStringLiteral(".pdf"));
                const bool kaynakUstune = QFileInfo(hedef).absoluteFilePath() == fi.absoluteFilePath();
                if (!job.overwrite && !kaynakUstune)
                    hedef = benzersiz(hedef);
                else if (kaynakUstune && !job.overwrite)
                    throw MuError("Çıktı kaynağın üzerine yazacak; 'üzerine yaz' seçeneğini açın ya da ek / klasör belirtin.");
                SaveOptions so;
                so.garbage = h.garbage;
                so.linearize = h.linearize;
                if (h.encrypt) {
                    so.encrypt = SaveOptions::Encrypt::Aes256;
                    so.userPassword = h.userPassword;
                    so.ownerPassword = h.ownerPassword;
                    so.permissions = h.permissions;
                } else if (h.removeEncryption) {
                    so.encrypt = SaveOptions::Encrypt::None;
                }
                const QString gecici = hedef + QStringLiteral(".tmp");
                d.save(gecici, so);
                QFile::remove(hedef);
                if (!QFile::rename(gecici, hedef)) {
                    QFile::remove(gecici);
                    throw MuError("Dosya yazılamadı: " + hedef.toStdString());
                }
                r.output = hedef;
            }
            r.ok = true;
        } catch (const std::exception &e) {
            r.error = QString::fromUtf8(e.what());
        }
        sonuc.append(r);
    }
    if (progress)
        progress(n, n, QString());
    return sonuc;
}

} // namespace pa::batch

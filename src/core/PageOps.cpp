#include "core/PageOps.h"

#include <QDir>
#include <QRegularExpression>
#include <algorithm>
#include <memory>
#include <set>
#include <vector>

#include "core/Document.h"

namespace pa::pages {

QList<int> parseRanges(const QString &text, int pageCount)
{
    QString t = text.trimmed().toLower();
    QList<int> sonuc;
    if (t.isEmpty() || t == QStringLiteral("tümü") || t == QLatin1String("hepsi")) {
        for (int i = 0; i < pageCount; ++i)
            sonuc.append(i);
        return sonuc;
    }
    std::set<int> kume;
    static const QRegularExpression aralik(QStringLiteral("^(\\d*)\\s*-\\s*(\\d*)$"));
    for (QString parca : t.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts)) {
        parca = parca.trimmed();
        if (parca == QLatin1String("tek")) {
            for (int i = 0; i < pageCount; i += 2) kume.insert(i);
            continue;
        }
        if (parca == QStringLiteral("çift") || parca == QLatin1String("cift")) {
            for (int i = 1; i < pageCount; i += 2) kume.insert(i);
            continue;
        }
        int a = 0, b = 0;
        auto m = aralik.match(parca);
        bool ok = true;
        if (m.hasMatch()) {
            a = m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
            b = m.captured(2).isEmpty() ? pageCount : m.captured(2).toInt();
        } else {
            a = b = parca.toInt(&ok);
        }
        if (!ok)
            throw MuError(("Geçersiz sayfa aralığı: '" + parca + "'").toStdString());
        if (a < 1 || b > pageCount || a > b)
            throw MuError(QStringLiteral("Sayfa aralığı belge dışında: '%1' (belge %2 sayfa)")
                              .arg(parca).arg(pageCount).toStdString());
        for (int i = a - 1; i < b; ++i)
            kume.insert(i);
    }
    for (int i : kume)
        sonuc.append(i);
    return sonuc;
}

void rotate(Document &doc, const QList<int> &pages, int delta)
{
    doc.edit("Sayfa döndür", [&] {
        fz_context *c = doc.context();
        pdf_document *p = doc.pdf();
        for (int n : pages) {
            muCall(c, [&] {
                pdf_obj *o = pdf_lookup_page_obj(c, p, n);
                int r = pdf_to_int(c, pdf_dict_get_inheritable(c, o, PDF_NAME(Rotate)));
                r = (((r + delta) % 360) + 360) % 360;
                pdf_dict_put_int(c, o, PDF_NAME(Rotate), r);
            });
        }
    });
}

void remove(Document &doc, const QList<int> &pages)
{
    std::set<int> kume(pages.begin(), pages.end());
    if (int(kume.size()) >= doc.pageCount())
        throw MuError("Belgede en az bir sayfa kalmalı.");
    doc.edit("Sayfa sil", [&] {
        fz_context *c = doc.context();
        for (auto it = kume.rbegin(); it != kume.rend(); ++it) {
            int n = *it;
            muCall(c, [&] { pdf_delete_page(c, doc.pdf(), n); });
        }
    });
}

void rearrange(Document &doc, const QList<int> &order)
{
    std::vector<int> sira(order.begin(), order.end());
    doc.edit("Sayfaları sırala", [&] {
        fz_context *c = doc.context();
        muCall(c, [&] { pdf_rearrange_pages(c, doc.pdf(), int(sira.size()), sira.data(), PDF_CLEAN_STRUCTURE_KEEP); });
    });
}

void move(Document &doc, const QList<int> &pages, int before)
{
    std::set<int> secili(pages.begin(), pages.end());
    QList<int> kalan, tasinan;
    for (int i = 0; i < doc.pageCount(); ++i)
        (secili.count(i) ? tasinan : kalan).append(i);
    int konum = int(std::count_if(kalan.begin(), kalan.end(), [&](int i) { return i < before; }));
    QList<int> sira = kalan.mid(0, konum) + tasinan + kalan.mid(konum);
    rearrange(doc, sira);
}

void reverse(Document &doc)
{
    QList<int> sira;
    for (int i = doc.pageCount() - 1; i >= 0; --i)
        sira.append(i);
    rearrange(doc, sira);
}

void insertBlank(Document &doc, int at, QSizeF size)
{
    doc.edit("Boş sayfa ekle", [&] {
        fz_context *c = doc.context();
        muCall(c, [&] {
            fz_rect kutu = fz_make_rect(0, 0, float(size.width()), float(size.height()));
            pdf_obj *kaynak = pdf_new_dict(c, doc.pdf(), 1);
            fz_buffer *icerik = fz_new_buffer(c, 0);
            pdf_obj *sayfa = pdf_add_page(c, doc.pdf(), kutu, 0, kaynak, icerik);
            pdf_insert_page(c, doc.pdf(), at, sayfa);
            pdf_drop_obj(c, sayfa);
            pdf_drop_obj(c, kaynak);
            fz_drop_buffer(c, icerik);
        });
    });
}

namespace {

void aktar(Document &hedef, const Document &kaynak, const std::vector<int> &sayfalar, int at)
{
    fz_context *c = hedef.context();
    pdf_graft_map *harita = nullptr;
    try {
        muCall(c, [&] {
            harita = pdf_new_graft_map(c, hedef.pdf());
            int konum = at;
            for (int n : sayfalar) {
                pdf_graft_mapped_page(c, harita, konum, kaynak.pdf(), n);
                if (konum >= 0)
                    ++konum;
            }
        });
    } catch (...) {
        pdf_drop_graft_map(c, harita);
        throw;
    }
    pdf_drop_graft_map(c, harita);
}

} // namespace

int insertFromFile(Document &doc, const QString &path, int at, const QString &password)
{
    Document kaynak;
    kaynak.setJournalEnabled(false);
    kaynak.open(path);
    if (kaynak.needsPassword() && !kaynak.authenticate(password))
        throw MuError("Eklenecek dosya parolalı; önce kilidini açın.");
    std::vector<int> sayfalar(size_t(kaynak.pageCount()));
    for (size_t i = 0; i < sayfalar.size(); ++i)
        sayfalar[i] = int(i);
    doc.edit("Dosyadan sayfa ekle", [&] { aktar(doc, kaynak, sayfalar, at); });
    return int(sayfalar.size());
}

void duplicate(Document &doc, const QList<int> &pages)
{
    Document kopya;
    kopya.setJournalEnabled(false);
    kopya.openFromBuffer(doc.toBytes(), QStringLiteral("kopya.pdf"));
    std::vector<int> sirali(pages.begin(), pages.end());
    std::sort(sirali.begin(), sirali.end());
    doc.edit("Sayfa çoğalt", [&] {
        int kayma = 0;
        for (int n : sirali) {
            aktar(doc, kopya, {n}, n + kayma + 1);
            ++kayma;
        }
    });
}

void extract(const Document &doc, const QList<int> &pages, const QString &outPath)
{
    doc.requirePdf();
    fz_context *c = doc.context();
    Document yeni;
    yeni.setJournalEnabled(false);
    yeni.createNew(1);
    std::vector<int> sayfalar(pages.begin(), pages.end());
    aktar(yeni, doc, sayfalar, -1);
    muCall(c, [&] { pdf_delete_page(c, yeni.pdf(), 0); }); // başlangıçtaki boş sayfa
    SaveOptions o;
    o.encrypt = SaveOptions::Encrypt::None;
    yeni.save(outPath, o);
}

void replace(Document &doc, const QList<int> &pages, const QString &path, int srcStart, const QString &password)
{
    if (pages.isEmpty())
        return;
    Document kaynak;
    kaynak.setJournalEnabled(false);
    kaynak.open(path);
    if (kaynak.needsPassword() && !kaynak.authenticate(password))
        throw MuError("Kaynak dosya parolalı; önce kilidini açın.");
    std::vector<int> sirali(pages.begin(), pages.end());
    std::sort(sirali.begin(), sirali.end());
    if (srcStart < 0 || srcStart + int(sirali.size()) > kaynak.pageCount())
        throw MuError("Kaynak dosyada yeterli sayfa yok.");
    doc.edit("Sayfaları değiştir", [&] {
        fz_context *c = doc.context();
        for (size_t i = 0; i < sirali.size(); ++i) {
            const int hedef = sirali[i];
            aktar(doc, kaynak, {srcStart + int(i)}, hedef + 1);
            muCall(c, [&] { pdf_delete_page(c, doc.pdf(), hedef); });
        }
    });
}

QStringList split(const Document &doc, int everyN, const QString &ranges, const QString &outDir, const QString &baseName)
{
    const int n = doc.pageCount();
    QList<QList<int>> parcalar;
    if (everyN > 0) {
        for (int i = 0; i < n; i += everyN) {
            QList<int> p;
            for (int k = i; k < qMin(n, i + everyN); ++k)
                p.append(k);
            parcalar.append(p);
        }
    } else {
        for (const QString &r : ranges.split(QLatin1Char(';'), Qt::SkipEmptyParts))
            parcalar.append(parseRanges(r, n));
    }
    if (parcalar.isEmpty())
        throw MuError("Bölünecek parça tanımlanmadı.");
    QStringList dosyalar;
    const int basamak = int(QString::number(parcalar.size()).size());
    for (int i = 0; i < parcalar.size(); ++i) {
        const QString yol = QDir(outDir).filePath(
            QStringLiteral("%1_%2.pdf").arg(baseName).arg(i + 1, qMax(2, basamak), 10, QLatin1Char('0')));
        extract(doc, parcalar[i], yol);
        dosyalar.append(yol);
    }
    return dosyalar;
}

} // namespace pa::pages

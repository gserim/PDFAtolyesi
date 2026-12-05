#include "core/Convert.h"
#include "core/Tagging.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "core/Annotations.h"
#include "core/Document.h"
#include "core/Reflow.h"
#include "core/Editing.h"
#include "core/PageMarks.h"

namespace pa::convert {

namespace {

inline fz_context *C() { return ctx(); }
inline QRectF qr(const fz_rect &r) { return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)); }

QList<int> tumu(const Document &d, const QList<int> &p)
{
    if (!p.isEmpty())
        return p;
    QList<int> l;
    for (int i = 0; i < d.pageCount(); ++i)
        l.append(i);
    return l;
}

void dosyayaYaz(const QString &yol, const QByteArray &veri)
{
    QSaveFile f(yol);
    if (!f.open(QIODevice::WriteOnly) || f.write(veri) != veri.size() || !f.commit())
        throw MuError(("Dosya yazılamadı: " + QDir::toNativeSeparators(yol)).toStdString());
}

QString xmlKacis(QString s)
{
    s.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    s.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    s.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    s.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    // XML 1.0'da geçersiz denetim karakterlerini at
    QString t;
    t.reserve(s.size());
    for (QChar c : s)
        if (c.unicode() >= 0x20 || c == QLatin1Char('\t') || c == QLatin1Char('\n') || c == QLatin1Char('\r'))
            t.append(c);
    return t;
}

// Yapılandırılmış metin (RAII)
struct Metin {
    fz_stext_page *st = nullptr;
    Metin(const Document &d, int n, int bayrak = 0)
    {
        fz_page *p = nullptr;
        fz_stext_options o{};
        o.flags = bayrak;
        try {
            muCall([&] {
                p = fz_load_page(C(), d.fz(), n);
                st = fz_new_stext_page_from_page(C(), p, &o);
            });
        } catch (...) {
            fz_drop_page(C(), p);
            throw;
        }
        fz_drop_page(C(), p);
    }
    ~Metin() { fz_drop_stext_page(C(), st); }
    Metin(const Metin &) = delete;
    Metin &operator=(const Metin &) = delete;
};

QString karakter(int c) { return QString::fromUcs4(reinterpret_cast<const char32_t *>(&c), 1); }

// Zip arşivi (OOXML) yazıcı
class Zip {
public:
    explicit Zip(const QString &yol)
    {
        m_yol = yol + QStringLiteral(".yaziliyor");
        const QByteArray y = m_yol.toUtf8();
        muCall([&] { m_z = fz_new_zip_writer(C(), y.constData()); });
    }
    ~Zip()
    {
        if (m_z)
            fz_drop_zip_writer(C(), m_z);
    }
    void ekle(const QString &ad, const QByteArray &veri, bool sikistir = true)
    {
        const QByteArray a = ad.toUtf8();
        fz_buffer *b = nullptr;
        try {
            muCall([&] {
                b = fz_new_buffer_from_copied_data(C(), reinterpret_cast<const unsigned char *>(veri.constData()), size_t(veri.size()));
                fz_write_zip_entry(C(), m_z, a.constData(), b, sikistir ? 1 : 0);
            });
        } catch (...) {
            fz_drop_buffer(C(), b);
            throw;
        }
        fz_drop_buffer(C(), b);
    }
    void kapat(const QString &hedef)
    {
        muCall([&] { fz_close_zip_writer(C(), m_z); });
        fz_drop_zip_writer(C(), m_z);
        m_z = nullptr;
        QFile::remove(hedef);
        if (!QFile::rename(m_yol, hedef))
            throw MuError(("Dosya yazılamadı: " + QDir::toNativeSeparators(hedef)).toStdString());
    }

private:
    fz_zip_writer *m_z = nullptr;
    QString m_yol;
};

const char *XML_BAS = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";

} // namespace

// ================================================================ resim / metin / HTML

QStringList exportImages(const Document &doc, const QList<int> &pages, const QString &dir, const QString &baseName,
                         const QString &format, int dpi, int jpegQuality, const Progress &p)
{
    QStringList dosyalar;
    const QList<int> l = tumu(doc, pages);
    const QString uzanti = format.toLower() == QLatin1String("jpg") || format.toLower() == QLatin1String("jpeg") ? QStringLiteral("jpg")
                           : format.toLower() == QLatin1String("tif") || format.toLower() == QLatin1String("tiff") ? QStringLiteral("tif")
                           : format.toLower() == QLatin1String("bmp") ? QStringLiteral("bmp") : QStringLiteral("png");
    const int basamak = qMax(3, int(QString::number(doc.pageCount()).size()));
    int k = 0;
    for (int i : l) {
        if (p && !p(k, int(l.size())))
            break;
        QImage img = doc.render(i, dpi / 72.0, true);
        const QString yol = QDir(dir).filePath(QStringLiteral("%1_%2.%3").arg(baseName).arg(i + 1, basamak, 10, QLatin1Char('0')).arg(uzanti));
        img.setDotsPerMeterX(qRound(dpi / 0.0254));
        img.setDotsPerMeterY(qRound(dpi / 0.0254));
        if (!img.save(yol, nullptr, uzanti == QLatin1String("jpg") ? jpegQuality : -1))
            throw MuError(("Resim yazılamadı: " + QDir::toNativeSeparators(yol)).toStdString());
        dosyalar.append(yol);
        ++k;
    }
    if (p)
        p(int(l.size()), int(l.size()));
    return dosyalar;
}

void exportText(const Document &doc, const QString &path, const QList<int> &pages)
{
    QString metin;
    for (int i : tumu(doc, pages)) {
        if (!metin.isEmpty())
            metin += QStringLiteral("\n\n");
        metin += QStringLiteral("──────── Sayfa %1 ────────\n\n").arg(i + 1);
        metin += doc.pageText(i).trimmed();
    }
    dosyayaYaz(path, QByteArray("\xEF\xBB\xBF") + metin.toUtf8());
}

void exportHtml(const Document &doc, const QString &path, bool images)
{
    fz_context *c = C();
    fz_buffer *buf = nullptr;
    fz_output *out = nullptr;
    try {
        muCall([&] {
            buf = fz_new_buffer(c, 65536);
            out = fz_new_output_with_buffer(c, buf);
            fz_print_stext_header_as_html(c, out);
        });
        for (int i = 0; i < doc.pageCount(); ++i) {
            Metin m(doc, i, images ? FZ_STEXT_PRESERVE_IMAGES : 0);
            muCall([&] { fz_print_stext_page_as_html(c, out, m.st, i + 1); });
        }
        muCall([&] {
            fz_print_stext_trailer_as_html(c, out);
            fz_close_output(c, out);
        });
    } catch (...) {
        fz_drop_output(c, out);
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_output(c, out);
    unsigned char *veri = nullptr;
    const size_t n = fz_buffer_storage(c, buf, &veri);
    QByteArray html(reinterpret_cast<const char *>(veri), qsizetype(n));
    fz_drop_buffer(c, buf);
    // Sayısal karakter kodlarını doğrudan UTF-8 yaz (daha okunur ve küçük)
    {
        static const QRegularExpression ent(QStringLiteral("&#x([0-9a-fA-F]+);"));
        QString h = QString::fromUtf8(html);
        QString cikti;
        cikti.reserve(h.size());
        qsizetype son = 0;
        auto it = ent.globalMatch(h);
        while (it.hasNext()) {
            const auto m = it.next();
            const uint kod = m.captured(1).toUInt(nullptr, 16);
            cikti += QStringView(h).mid(son, m.capturedStart() - son);
            if (kod == '<' || kod == '>' || kod == '&' || kod == '"' || kod < 0x20)
                cikti += m.captured(0);
            else
                cikti += QString::fromUcs4(reinterpret_cast<const char32_t *>(&kod), 1);
            son = m.capturedEnd();
        }
        cikti += QStringView(h).mid(son);
        html = cikti.toUtf8();
    }
    // Türkçe başlık ve dil bilgisi
    html.replace("<html>", "<html lang=\"tr\">");
    html.replace("<head>", ("<head>\n<meta charset=\"utf-8\">\n<title>" + xmlKacis(QFileInfo(path).completeBaseName()).toUtf8() + "</title>"));
    dosyayaYaz(path, html);
}

void exportMarkdown(const Document &doc, const QString &path)
{
    // Başlık seviyeleri: gövde yazısından belirgin büyük boyutlar
    const std::vector<OutlineItem> basliklar = edit::headingsOutline(doc, 3);
    QHash<QString, int> seviye;
    for (const OutlineItem &b : basliklar)
        seviye.insert(QString::number(b.page) + QLatin1Char('|') + b.title, b.level);
    QString md;
    static const QRegularExpression madde(QStringLiteral(R"(^\s*([•●▪◦‣\-–—*]|\d+[.)])\s+)"));
    for (int i = 0; i < doc.pageCount(); ++i) {
        if (i)
            md += QStringLiteral("\n\n---\n\n");
        Metin m(doc, i);
        for (fz_stext_block *b = m.st->first_block; b; b = b->next) {
            if (b->type != FZ_STEXT_BLOCK_TEXT)
                continue;
            QStringList satirlar;
            for (fz_stext_line *l = b->u.t.first_line; l; l = l->next) {
                QString s;
                for (fz_stext_char *ch = l->first_char; ch; ch = ch->next)
                    s += karakter(ch->c);
                satirlar.append(s.trimmed());
            }
            // başlık mı?
            const QString tek = satirlar.join(QLatin1Char(' ')).simplified();
            const int sv = seviye.value(QString::number(i) + QLatin1Char('|') + tek, seviye.value(QString::number(i) + QLatin1Char('|') + satirlar.value(0)));
            if (sv > 0) {
                md += QStringLiteral("\n%1 %2\n\n").arg(QString(sv, QLatin1Char('#')), tek);
                continue;
            }
            QString paragraf;
            for (const QString &s : satirlar) {
                if (s.isEmpty())
                    continue;
                const auto mm = madde.match(s);
                if (mm.hasMatch()) {
                    if (!paragraf.isEmpty()) {
                        md += paragraf.trimmed() + QStringLiteral("\n");
                        paragraf.clear();
                    }
                    const bool sirali = mm.captured(1).at(0).isDigit();
                    md += (sirali ? mm.captured(1) + QLatin1Char(' ') : QStringLiteral("- ")) + s.mid(mm.capturedLength()) + QLatin1Char('\n');
                    continue;
                }
                if (paragraf.endsWith(QLatin1Char('-')) && !paragraf.endsWith(QStringLiteral(" -")))
                    paragraf.chop(1);
                else if (!paragraf.isEmpty())
                    paragraf += QLatin1Char(' ');
                paragraf += s;
            }
            if (!paragraf.isEmpty())
                md += paragraf.trimmed() + QStringLiteral("\n\n");
        }
    }
    dosyayaYaz(path, md.trimmed().toUtf8() + "\n");
}

void exportWord(const Document &doc, const QString &path, const QString &format, const Progress &p, WordMode mode, const QList<int> &pages)
{
    if (mode == WordMode::Editable && format.compare(QLatin1String("docx"), Qt::CaseInsensitive) == 0) {
        exportWordEditable(doc, path, p, pages);
        return;
    }
    fz_context *c = C();
    const QString gecici = path + QStringLiteral(".yaziliyor");
    const QByteArray y = gecici.toUtf8(), f = format.toLower().toLatin1();
    fz_document_writer *w = nullptr;
    try {
        muCall([&] { w = fz_new_document_writer(c, y.constData(), f.constData(), ""); });
        for (int i = 0; i < doc.pageCount(); ++i) {
            if (p && !p(i, doc.pageCount()))
                throw MuError("İptal edildi.");
            fz_page *sayfa = nullptr;
            try {
                muCall([&] {
                    sayfa = fz_load_page(c, doc.fz(), i);
                    fz_rect r = fz_bound_page(c, sayfa);
                    fz_device *dev = fz_begin_page(c, w, r);
                    fz_run_page(c, sayfa, dev, fz_identity, nullptr);
                    fz_end_page(c, w);
                });
            } catch (...) {
                fz_drop_page(c, sayfa);
                throw;
            }
            fz_drop_page(c, sayfa);
        }
        muCall([&] { fz_close_document_writer(c, w); });
    } catch (...) {
        fz_drop_document_writer(c, w);
        QFile::remove(gecici);
        throw;
    }
    fz_drop_document_writer(c, w);
    if (format.compare(QLatin1String("docx"), Qt::CaseInsensitive) == 0) {
        // MuPDF/extract 1.26 çıktısındaki şema hataları: <w:br/> <w:t> içinde ve ondalıklı yazı boyutu.
        // Word bunları "okunamayan içerik" sayabileceği için arşivi düzelterek yeniden yaz.
        fz_archive *a = nullptr;
        const QByteArray gy = gecici.toUtf8();
        QList<QPair<QString, QByteArray>> girdiler;
        try {
            muCall([&] { a = fz_open_archive(c, gy.constData()); });
            int n = 0;
            muCall([&] { n = fz_count_archive_entries(c, a); });
            for (int i = 0; i < n; ++i) {
                const char *ad = nullptr;
                fz_buffer *b = nullptr;
                muCall([&] {
                    ad = fz_list_archive_entry(c, a, i);
                    b = fz_read_archive_entry(c, a, ad);
                });
                unsigned char *v = nullptr;
                const size_t uz = fz_buffer_storage(c, b, &v);
                girdiler.append({QString::fromUtf8(ad), QByteArray(reinterpret_cast<const char *>(v), qsizetype(uz))});
                fz_drop_buffer(c, b);
            }
        } catch (...) {
            fz_drop_archive(c, a);
            throw;
        }
        fz_drop_archive(c, a);
        static const QRegularExpression br(QStringLiteral(R"((<w:t[^>]*>)([^<]*)<w:br/></w:t>)"));
        static const QRegularExpression ondalik(QStringLiteral(R"((w:val=\"\d+)\.\d+\")"));
        Zip z(path);
        for (auto &g : girdiler) {
            if (g.first == QLatin1String("word/document.xml")) {
                QString x = QString::fromUtf8(g.second);
                x.replace(br, QStringLiteral("\\1\\2</w:t><w:br/>"));
                x.replace(ondalik, QStringLiteral("\\1\""));
                g.second = x.toUtf8();
            }
            z.ekle(g.first, g.second);
        }
        z.kapat(path);
        QFile::remove(gecici);
    } else {
        QFile::remove(path);
        if (!QFile::rename(gecici, path))
            throw MuError(("Dosya yazılamadı: " + QDir::toNativeSeparators(path)).toStdString());
    }
    if (p)
        p(doc.pageCount(), doc.pageCount());
}

// ================================================================ Excel

namespace {
struct Parca {
    QString text;
    double x0, x1, y, h;
};

QList<Parca> sayfaParcalari(const Document &doc, int page)
{
    QList<Parca> l;
    Metin m(doc, page);
    for (fz_stext_block *b = m.st->first_block; b; b = b->next) {
        if (b->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *ln = b->u.t.first_line; ln; ln = ln->next) {
            Parca cur{QString(), 0, 0, 0, 0};
            double sonX = -1e9;
            for (fz_stext_char *ch = ln->first_char; ch; ch = ch->next) {
                const fz_rect r = fz_rect_from_quad(ch->quad);
                const double bosluk = r.x0 - sonX;
                // geniş boşluk = yeni hücre
                if (!cur.text.isEmpty() && bosluk > qMax(ch->size * 1.2, 6.0)) {
                    cur.text = cur.text.trimmed();
                    if (!cur.text.isEmpty())
                        l.append(cur);
                    cur = Parca{QString(), 0, 0, 0, 0};
                }
                if (cur.text.isEmpty() && ch->c == ' ')
                    continue;
                if (cur.text.isEmpty()) {
                    cur.x0 = r.x0;
                    cur.y = ch->origin.y;
                    cur.h = ch->size;
                }
                cur.text += karakter(ch->c);
                if (ch->c != ' ') {
                    cur.x1 = r.x1;
                    sonX = r.x1;
                }
            }
            cur.text = cur.text.trimmed();
            if (!cur.text.isEmpty())
                l.append(cur);
        }
    }
    return l;
}

QString hucreAdi(int sutun, int satir)
{
    QString ad;
    int s = sutun + 1;
    while (s > 0) {
        const int r = (s - 1) % 26;
        ad.prepend(QChar(u'A' + r));
        s = (s - 1) / 26;
    }
    return ad + QString::number(satir + 1);
}

// Türkçe ya da İngilizce sayı biçimini çözer
bool sayiMi(const QString &s, double &v)
{
    static const QRegularExpression trBin(QStringLiteral(R"(^-?\d{1,3}(\.\d{3})+(,\d+)?$)"));
    static const QRegularExpression enBin(QStringLiteral(R"(^-?\d{1,3}(,\d{3})+(\.\d+)?$)"));
    static const QRegularExpression duz(QStringLiteral(R"(^-?\d+([.,]\d+)?$)"));
    QString t = s.trimmed();
    bool ok = false;
    if (trBin.match(t).hasMatch()) {
        t.remove(QLatin1Char('.'));
        t.replace(QLatin1Char(','), QLatin1Char('.'));
    } else if (enBin.match(t).hasMatch()) {
        t.remove(QLatin1Char(','));
    } else if (duz.match(t).hasMatch()) {
        t.replace(QLatin1Char(','), QLatin1Char('.'));
    } else {
        return false;
    }
    // baştaki sıfırlı kodlar (ör. 0532) sayı değildir
    if (t.size() > 1 && t.startsWith(QLatin1Char('0')) && t.at(1) != QLatin1Char('.'))
        return false;
    v = t.toDouble(&ok);
    return ok;
}
} // namespace

void exportExcel(const Document &doc, const QString &path, const QList<int> &pages, ExcelMode mode)
{
    if (mode == ExcelMode::Tables && exportExcelTables(doc, path, pages))
        return;
    const QList<int> l = tumu(doc, pages);
    Zip z(path);
    QString turler = QStringLiteral(
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
    QString sayfalar, iliskiler;
    for (int k = 0; k < l.size(); ++k) {
        const int i = l[k];
        turler += QStringLiteral("<Override PartName=\"/xl/worksheets/sheet%1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>").arg(k + 1);
        sayfalar += QStringLiteral("<sheet name=\"Sayfa %1\" sheetId=\"%2\" r:id=\"rId%2\"/>").arg(i + 1).arg(k + 1);
        iliskiler += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%1.xml\"/>").arg(k + 1);

        // satırlar: taban çizgisine göre; sütunlar: sol kenar kümeleri
        QList<Parca> parcalar = sayfaParcalari(doc, i);
        std::sort(parcalar.begin(), parcalar.end(), [](const Parca &a, const Parca &b) { return a.y < b.y || (a.y == b.y && a.x0 < b.x0); });
        QList<QList<Parca>> satirlar;
        for (const Parca &p : parcalar) {
            if (!satirlar.isEmpty() && std::abs(satirlar.last().first().y - p.y) < qMax(2.0, p.h * 0.45))
                satirlar.last().append(p);
            else
                satirlar.append({p});
        }
        QList<double> xler;
        for (const Parca &p : parcalar)
            xler.append(p.x0);
        std::sort(xler.begin(), xler.end());
        QList<double> sutunlar;
        for (double x : xler)
            if (sutunlar.isEmpty() || x - sutunlar.last() > 8)
                sutunlar.append(x);
        QMap<int, int> genislik;
        QString veri;
        for (int r = 0; r < satirlar.size(); ++r) {
            QList<Parca> satir = satirlar[r];
            std::sort(satir.begin(), satir.end(), [](const Parca &a, const Parca &b) { return a.x0 < b.x0; });
            veri += QStringLiteral("<row r=\"%1\">").arg(r + 1);
            int sonSutun = -1;
            for (const Parca &p : satir) {
                int s = 0;
                for (int j = 0; j < sutunlar.size(); ++j)
                    if (sutunlar[j] <= p.x0 + 4)
                        s = j;
                if (s <= sonSutun)
                    s = sonSutun + 1;
                sonSutun = s;
                genislik[s] = qMax(genislik.value(s), int(p.text.size()));
                double v = 0;
                if (sayiMi(p.text, v))
                    veri += QStringLiteral("<c r=\"%1\"><v>%2</v></c>").arg(hucreAdi(s, r)).arg(v, 0, 'g', 15);
                else
                    veri += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"><is><t xml:space=\"preserve\">%2</t></is></c>").arg(hucreAdi(s, r), xmlKacis(p.text));
            }
            veri += QStringLiteral("</row>");
        }
        QString cols;
        if (!genislik.isEmpty()) {
            cols = QStringLiteral("<cols>");
            for (auto it = genislik.begin(); it != genislik.end(); ++it)
                cols += QStringLiteral("<col min=\"%1\" max=\"%1\" width=\"%2\" customWidth=\"1\"/>").arg(it.key() + 1).arg(qBound(6, it.value() + 2, 80));
            cols += QStringLiteral("</cols>");
        }
        z.ekle(QStringLiteral("xl/worksheets/sheet%1.xml").arg(k + 1),
               (QString::fromLatin1(XML_BAS) +
                QStringLiteral("<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">%1<sheetData>%2</sheetData></worksheet>")
                    .arg(cols, veri)).toUtf8());
    }
    turler += QStringLiteral("</Types>");
    iliskiler += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>").arg(l.size() + 1);
    z.ekle(QStringLiteral("[Content_Types].xml"), (QString::fromLatin1(XML_BAS) + turler).toUtf8());
    z.ekle(QStringLiteral("_rels/.rels"), (QString::fromLatin1(XML_BAS) +
        QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
                       "</Relationships>")).toUtf8());
    z.ekle(QStringLiteral("xl/workbook.xml"), (QString::fromLatin1(XML_BAS) +
        QStringLiteral("<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
                       "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>%1</sheets></workbook>").arg(sayfalar)).toUtf8());
    z.ekle(QStringLiteral("xl/_rels/workbook.xml.rels"), (QString::fromLatin1(XML_BAS) +
        QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">%1</Relationships>").arg(iliskiler)).toUtf8());
    z.ekle(QStringLiteral("xl/styles.xml"), (QString::fromLatin1(XML_BAS) +
        QStringLiteral("<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
                       "<fonts count=\"1\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
                       "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills>"
                       "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
                       "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
                       "<cellXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/></cellXfs>"
                       "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>"
                       "</styleSheet>")).toUtf8());
    z.kapat(path);
}

// ================================================================ PowerPoint

void exportPowerPoint(const Document &doc, const QString &path, int dpi, const Progress &p, bool editable)
{
    const qint64 EMU = 12700;   // 1 punto
    const QSizeF ilk = doc.pageSize(0);
    const qint64 sw = qBound(qint64(914400), qint64(ilk.width() * EMU), qint64(51206400));
    const qint64 sh = qBound(qint64(914400), qint64(ilk.height() * EMU), qint64(51206400));
    const QString ns = QStringLiteral("xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
                                      "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
                                      "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"");
    const QString bosAgac = QStringLiteral("<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
                                           "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>");
    const QString rels = QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
    Zip z(path);
    const int n = doc.pageCount();
    QString turler = QStringLiteral(
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Default Extension=\"png\" ContentType=\"image/png\"/>"
        "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
        "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>"
        "<Override PartName=\"/ppt/slideMasters/slideMaster1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml\"/>"
        "<Override PartName=\"/ppt/slideLayouts/slideLayout1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml\"/>"
        "<Override PartName=\"/ppt/theme/theme1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/>");
    QString kimlikler, sunumIliski = QStringLiteral(
        "<Relationship Id=\"rId1\" Type=\"%1/slideMaster\" Target=\"slideMasters/slideMaster1.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"%1/theme\" Target=\"theme/theme1.xml\"/>").arg(rels);
    reflow::Result duzen;
    if (editable) {
        reflow::Options ro;
        ro.images = false;
        ro.headersFooters = false;     // slaytlarda her sayfa olduğu gibi kalır
        duzen = reflow::analyze(doc, {}, ro);
    }
    for (int i = 0; i < n; ++i) {
        if (p && !p(i, n))
            throw MuError("İptal edildi.");
        const QSizeF ps = doc.pageSize(i);
        QByteArray resim;
        if (editable && i < duzen.pages.size()) {
            resim = slaytArkaPlani(doc, duzen.pages[i], dpi);
        } else {
            QImage img = doc.render(i, dpi / 72.0, true);
            QBuffer b(&resim);
            b.open(QIODevice::WriteOnly);
            img.save(&b, "JPEG", 88);
        }
        z.ekle(QStringLiteral("ppt/media/image%1.jpeg").arg(i + 1), resim, false);
        // slayda en-boy oranını koruyarak ortala
        const double olcek = qMin(double(sw) / (ps.width() * EMU), double(sh) / (ps.height() * EMU));
        const qint64 w = qint64(ps.width() * EMU * olcek), h = qint64(ps.height() * EMU * olcek);
        const qint64 x = (sw - w) / 2, y = (sh - h) / 2;
        const QString sekiller = editable && i < duzen.pages.size()
                                     ? slaytSekilleri(duzen.pages[i], olcek, double(x), double(y), 10) : QString();
        const QString slayt = QString::fromLatin1(XML_BAS) + QStringLiteral(
            "<p:sld %1><p:cSld><p:spTree>%2"
            "<p:pic><p:nvPicPr><p:cNvPr id=\"2\" name=\"Sayfa %3\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"
            "<p:blipFill><a:blip r:embed=\"rId2\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill>"
            "<p:spPr><a:xfrm><a:off x=\"%4\" y=\"%5\"/><a:ext cx=\"%6\" cy=\"%7\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>"
            "%8</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>")
            .arg(ns, bosAgac).arg(i + 1).arg(x).arg(y).arg(w).arg(h).arg(sekiller);
        z.ekle(QStringLiteral("ppt/slides/slide%1.xml").arg(i + 1), slayt.toUtf8());
        z.ekle(QStringLiteral("ppt/slides/_rels/slide%1.xml.rels").arg(i + 1), (QString::fromLatin1(XML_BAS) + QStringLiteral(
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
            "<Relationship Id=\"rId1\" Type=\"%1/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"
            "<Relationship Id=\"rId2\" Type=\"%1/image\" Target=\"../media/image%2.jpeg\"/></Relationships>").arg(rels).arg(i + 1)).toUtf8());
        turler += QStringLiteral("<Override PartName=\"/ppt/slides/slide%1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>").arg(i + 1);
        kimlikler += QStringLiteral("<p:sldId id=\"%1\" r:id=\"rId%2\"/>").arg(256 + i).arg(i + 3);
        sunumIliski += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"%2/slide\" Target=\"slides/slide%3.xml\"/>").arg(i + 3).arg(rels).arg(i + 1);
    }
    turler += QStringLiteral("</Types>");
    z.ekle(QStringLiteral("[Content_Types].xml"), (QString::fromLatin1(XML_BAS) + turler).toUtf8());
    z.ekle(QStringLiteral("_rels/.rels"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"%1/officeDocument\" Target=\"ppt/presentation.xml\"/></Relationships>").arg(rels)).toUtf8());
    z.ekle(QStringLiteral("ppt/presentation.xml"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<p:presentation %1 saveSubsetFonts=\"1\"><p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst>"
        "<p:sldIdLst>%2</p:sldIdLst><p:sldSz cx=\"%3\" cy=\"%4\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>")
        .arg(ns, kimlikler).arg(sw).arg(sh)).toUtf8());
    z.ekle(QStringLiteral("ppt/_rels/presentation.xml.rels"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">%1</Relationships>").arg(sunumIliski)).toUtf8());
    z.ekle(QStringLiteral("ppt/slideMasters/slideMaster1.xml"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<p:sldMaster %1><p:cSld><p:bg><p:bgRef idx=\"1001\"><a:schemeClr val=\"bg1\"/></p:bgRef></p:bg><p:spTree>%2</p:spTree></p:cSld>"
        "<p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" "
        "accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
        "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst>"
        "<p:txStyles><p:titleStyle/><p:bodyStyle/><p:otherStyle/></p:txStyles></p:sldMaster>").arg(ns, bosAgac)).toUtf8());
    z.ekle(QStringLiteral("ppt/slideMasters/_rels/slideMaster1.xml.rels"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"%1/slideLayout\" Target=\"../slideLayouts/slideLayout1.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"%1/theme\" Target=\"../theme/theme1.xml\"/></Relationships>").arg(rels)).toUtf8());
    z.ekle(QStringLiteral("ppt/slideLayouts/slideLayout1.xml"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<p:sldLayout %1 type=\"blank\" preserve=\"1\"><p:cSld name=\"Boş\"><p:spTree>%2</p:spTree></p:cSld>"
        "<p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>").arg(ns, bosAgac)).toUtf8());
    z.ekle(QStringLiteral("ppt/slideLayouts/_rels/slideLayout1.xml.rels"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"%1/slideMaster\" Target=\"../slideMasters/slideMaster1.xml\"/></Relationships>").arg(rels)).toUtf8());
    auto renk = [](const char *ad, const char *hex) { return QStringLiteral("<a:%1><a:srgbClr val=\"%2\"/></a:%1>").arg(QLatin1String(ad), QLatin1String(hex)); };
    const QString dolgu = QStringLiteral("<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
    const QString cizgi = QStringLiteral("<a:ln w=\"9525\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>");
    const QString etki = QStringLiteral("<a:effectStyle><a:effectLst/></a:effectStyle>");
    z.ekle(QStringLiteral("ppt/theme/theme1.xml"), (QString::fromLatin1(XML_BAS) + QStringLiteral(
        "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"PDF Atölyesi\"><a:themeElements>"
        "<a:clrScheme name=\"Ofis\"><a:dk1><a:sysClr val=\"windowText\" lastClr=\"000000\"/></a:dk1><a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1>"
        "%1%2%3%4%5%6%7%8%9%10</a:clrScheme>"
        "<a:fontScheme name=\"Ofis\"><a:majorFont><a:latin typeface=\"Calibri Light\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont>"
        "<a:minorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
        "<a:fmtScheme name=\"Ofis\"><a:fillStyleLst>%11%11%11</a:fillStyleLst><a:lnStyleLst>%12%12%12</a:lnStyleLst>"
        "<a:effectStyleLst>%13%13%13</a:effectStyleLst><a:bgFillStyleLst>%11%11%11</a:bgFillStyleLst></a:fmtScheme>"
        "</a:themeElements></a:theme>")
        .arg(renk("dk2", "44546A"), renk("lt2", "E7E6E6"), renk("accent1", "4472C4"), renk("accent2", "ED7D31"), renk("accent3", "A5A5A5"),
             renk("accent4", "FFC000"), renk("accent5", "5B9BD5"), renk("accent6", "70AD47"), renk("hlink", "0563C1"))
        .arg(renk("folHlink", "954F72"), dolgu, cizgi, etki)).toUtf8());
    z.kapat(path);
    if (p)
        p(n, n);
}

// ================================================================ PDF/A

QStringList exportPdfA(const Document &doc, const QString &path)
{
    QStringList uyarilar;
    Document kopya;
    kopya.setJournalEnabled(false);
    SaveOptions sifresiz;
    sifresiz.encrypt = SaveOptions::Encrypt::None;
    kopya.openFromBuffer(doc.toBytes(sifresiz), QStringLiteral("pdfa.pdf"));
    edit::SanitizeOptions so;
    so.metadata = false;
    so.thumbnails = false;
    so.privateData = false;
    edit::sanitize(kopya, so);   // betikler ve gömülü dosyalar PDF/A'da yasak
    fz_context *c = C();
    pdf_document *pdf = kopya.pdf();
    const QString baslik = doc.metadata(FZ_META_INFO_TITLE).isEmpty() ? QFileInfo(path).completeBaseName() : doc.metadata(FZ_META_INFO_TITLE);
    const QString yazar = doc.metadata(FZ_META_INFO_AUTHOR);
    const QString zaman = QDateTime::currentDateTime().toOffsetFromUtc(QDateTime::currentDateTime().offsetFromUtc()).toString(Qt::ISODate);
    const QByteArray xmp = QStringLiteral(
        "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
        "<rdf:Description rdf:about=\"\" xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\"><pdfaid:part>2</pdfaid:part><pdfaid:conformance>B</pdfaid:conformance></rdf:Description>\n"
        "<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:format>application/pdf</dc:format>"
        "<dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">%1</rdf:li></rdf:Alt></dc:title>%2</rdf:Description>\n"
        "<rdf:Description rdf:about=\"\" xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"><xmp:CreatorTool>PDF Atölyesi</xmp:CreatorTool>"
        "<xmp:CreateDate>%3</xmp:CreateDate><xmp:ModifyDate>%3</xmp:ModifyDate></rdf:Description>\n"
        "<rdf:Description rdf:about=\"\" xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\"><pdf:Producer>PDF Atölyesi (MuPDF)</pdf:Producer></rdf:Description>\n"
        "</rdf:RDF></x:xmpmeta>\n<?xpacket end=\"w\"?>")
        .arg(xmlKacis(baslik),
             yazar.isEmpty() ? QString() : QStringLiteral("<dc:creator><rdf:Seq><rdf:li>%1</rdf:li></rdf:Seq></dc:creator>").arg(xmlKacis(yazar)),
             zaman).toUtf8();
    const QByteArray baslikB = baslik.toUtf8();
    int gomulmemis = 0;
    QSet<QString> gomulmemisAdlar;
    muCall([&] {
        pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Root));
        // XMP meta verisi
        fz_buffer *b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(xmp.constData()), size_t(xmp.size()));
        pdf_obj *md = pdf_new_dict(c, pdf, 2);
        pdf_dict_put(c, md, PDF_NAME(Type), PDF_NAME(Metadata));
        pdf_dict_put(c, md, PDF_NAME(Subtype), PDF_NAME(XML));
        pdf_obj *mdRef = pdf_add_stream(c, pdf, b, md, 0);
        pdf_dict_put_drop(c, kok, PDF_NAME(Metadata), mdRef);
        pdf_drop_obj(c, md);
        fz_drop_buffer(c, b);
        // sRGB çıktı amacı
        fz_colorspace *rgb = fz_device_rgb(c);
        if (rgb->u.icc.buffer) {
            pdf_obj *pd = pdf_new_dict(c, pdf, 2);
            pdf_dict_put_int(c, pd, PDF_NAME(N), 3);
            pdf_obj *profil = pdf_add_stream(c, pdf, rgb->u.icc.buffer, pd, 0);
            pdf_drop_obj(c, pd);
            pdf_obj *oi = pdf_new_dict(c, pdf, 5);
            pdf_dict_put(c, oi, PDF_NAME(Type), PDF_NAME(OutputIntent));
            pdf_dict_put_name(c, oi, PDF_NAME(S), "GTS_PDFA1");
            pdf_dict_put_text_string(c, oi, PDF_NAME(OutputConditionIdentifier), "sRGB IEC61966-2.1");
            pdf_dict_put_text_string(c, oi, PDF_NAME(Info), "sRGB IEC61966-2.1");
            pdf_dict_put_drop(c, oi, PDF_NAME(DestOutputProfile), profil);
            pdf_obj *dizi = pdf_dict_put_array(c, kok, PDF_NAME(OutputIntents), 1);
            pdf_array_push_drop(c, dizi, oi);
        }
        // Info sözlüğü XMP ile uyumlu olsun
        pdf_obj *info = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Info));
        if (!info) {
            info = pdf_add_new_dict(c, pdf, 3);
            pdf_dict_put_drop(c, pdf_trailer(c, pdf), PDF_NAME(Info), info);
        }
        pdf_dict_put_text_string(c, info, PDF_NAME(Title), baslikB.constData());
        pdf_dict_put_text_string(c, info, PDF_NAME(Producer), "PDF Atölyesi (MuPDF)");
        // MarkInfo + ViewerPreferences
        pdf_obj *vp = pdf_dict_gets(c, kok, "ViewerPreferences");
        if (!vp)
            { vp = pdf_new_dict(c, pdf, 1); pdf_dict_puts_drop(c, kok, "ViewerPreferences", vp); }
        pdf_dict_puts_drop(c, vp, "DisplayDocTitle", PDF_TRUE);
        // gömülmemiş yazı tipleri
        const int n = pdf_count_pages(c, pdf);
        for (int i = 0; i < n; ++i) {
            pdf_obj *sayfa = pdf_lookup_page_obj(c, pdf, i);
            pdf_obj *fontlar = pdf_dict_get(c, pdf_dict_get_inheritable(c, sayfa, PDF_NAME(Resources)), PDF_NAME(Font));
            for (int k = 0; k < pdf_dict_len(c, fontlar); ++k) {
                pdf_obj *f = pdf_dict_get_val(c, fontlar, k);
                if (pdf_name_eq(c, pdf_dict_get(c, f, PDF_NAME(Subtype)), PDF_NAME(Type3)))
                    continue;
                pdf_obj *tanim = pdf_dict_get(c, f, PDF_NAME(FontDescriptor));
                pdf_obj *alt = pdf_array_get(c, pdf_dict_get(c, f, PDF_NAME(DescendantFonts)), 0);
                if (!tanim && alt)
                    tanim = pdf_dict_get(c, alt, PDF_NAME(FontDescriptor));
                if (!pdf_dict_get(c, tanim, PDF_NAME(FontFile)) && !pdf_dict_get(c, tanim, PDF_NAME(FontFile2)) &&
                    !pdf_dict_get(c, tanim, PDF_NAME(FontFile3))) {
                    ++gomulmemis;
                    const char *ad = pdf_to_name(c, pdf_dict_get(c, f, PDF_NAME(BaseFont)));
                    if (ad && gomulmemisAdlar.size() < 20)
                        gomulmemisAdlar.insert(QString::fromLatin1(ad));
                }
            }
        }
        pdf_set_document_language(c, pdf, FZ_LANG_UNSET);
    });
    SaveOptions o;
    o.encrypt = SaveOptions::Encrypt::None;
    kopya.save(path, o);
    if (gomulmemis)
        uyarilar << QStringLiteral("Gömülmemiş yazı tipleri var (%1). PDF/A doğrulayıcıları bunu hata sayar: %2")
                        .arg(gomulmemis).arg(QStringList(gomulmemisAdlar.values()).join(QStringLiteral(", ")));
    uyarilar << QStringLiteral("Dosya PDF/A-2b yapısına getirildi; uyumluluk bir doğrulayıcıyla (ör. veraPDF) denetlenmelidir.");
    return uyarilar;
}

// ================================================================ resim çıkarma

QStringList extractImages(const Document &doc, const QString &dir, int minSize)
{
    QStringList dosyalar;
    doc.requirePdf();
    fz_context *c = C();
    pdf_document *pdf = doc.pdf();
    QSet<int> gorulen;
    for (int i = 0; i < doc.pageCount(); ++i) {
        // sayfa ve iç içe form nesnelerindeki resimler
        QList<pdf_obj *> resimler;
        muCall([&] {
            pdf_obj *sayfa = pdf_lookup_page_obj(c, pdf, i);
            QList<pdf_obj *> kuyruk;
            kuyruk.append(pdf_dict_get(c, pdf_dict_get_inheritable(c, sayfa, PDF_NAME(Resources)), PDF_NAME(XObject)));
            QSet<int> formlar;
            while (!kuyruk.isEmpty()) {
                pdf_obj *xd = kuyruk.takeFirst();
                for (int k = 0; k < pdf_dict_len(c, xd); ++k) {
                    pdf_obj *x = pdf_dict_get_val(c, xd, k);
                    pdf_obj *tur = pdf_dict_get(c, x, PDF_NAME(Subtype));
                    if (pdf_name_eq(c, tur, PDF_NAME(Image))) {
                        resimler.append(x);
                    } else if (pdf_name_eq(c, tur, PDF_NAME(Form)) && !formlar.contains(pdf_to_num(c, x))) {
                        formlar.insert(pdf_to_num(c, x));
                        kuyruk.append(pdf_dict_get(c, pdf_dict_get(c, x, PDF_NAME(Resources)), PDF_NAME(XObject)));
                    }
                }
            }
        });
        int sira = 0;
        for (pdf_obj *x : resimler) {
            int num = 0;
            muCall([&] { num = pdf_to_num(c, x); });
            if (num > 0 && gorulen.contains(num))
                continue;
            gorulen.insert(num);
            fz_image *img = nullptr;
            fz_buffer *buf = nullptr;
            bool jpeg = false;
            int w = 0, h = 0;
            try {
                muCall([&] {
                    img = pdf_load_image(c, pdf, x);
                    w = img->w;
                    h = img->h;
                    if (w < minSize || h < minSize)
                        return;
                    fz_compressed_buffer *cb = fz_compressed_image_buffer(c, img);
                    if (cb && cb->params.type == FZ_IMAGE_JPEG && cb->buffer && fz_colorspace_n(c, img->colorspace) != 4) {
                        jpeg = true;
                        buf = fz_keep_buffer(c, cb->buffer);
                    } else {
                        buf = fz_new_buffer_from_image_as_png(c, img, fz_default_color_params);
                    }
                });
            } catch (const MuError &) {
                fz_drop_image(c, img);
                continue;
            }
            if (buf) {
                unsigned char *veri = nullptr;
                const size_t n = fz_buffer_storage(c, buf, &veri);
                const QString yol = QDir(dir).filePath(QStringLiteral("resim_s%1_%2.%3").arg(i + 1, 3, 10, QLatin1Char('0')).arg(++sira)
                                                           .arg(jpeg ? QStringLiteral("jpg") : QStringLiteral("png")));
                dosyayaYaz(yol, QByteArray(reinterpret_cast<const char *>(veri), qsizetype(n)));
                dosyalar.append(yol);
            }
            fz_drop_buffer(c, buf);
            fz_drop_image(c, img);
        }
    }
    return dosyalar;
}

// ================================================================ sıkıştırma / renk

void recompressImages(Document &doc, int dpi, int jpegQuality)
{
    const QByteArray kalite = QByteArray::number(qBound(10, jpegQuality, 100));
    doc.edit("Resimleri yeniden sıkıştır", [&] {
        pdf_image_rewriter_options o{};
        const int esik = qRound(dpi * 1.3);
        o.color_lossless_image_subsample_method = FZ_SUBSAMPLE_BICUBIC;
        o.color_lossy_image_subsample_method = FZ_SUBSAMPLE_BICUBIC;
        o.color_lossless_image_subsample_threshold = esik;
        o.color_lossless_image_subsample_to = dpi;
        o.color_lossy_image_subsample_threshold = esik;
        o.color_lossy_image_subsample_to = dpi;
        o.color_lossless_image_recompress_method = FZ_RECOMPRESS_NEVER;
        o.color_lossy_image_recompress_method = FZ_RECOMPRESS_JPEG;
        o.color_lossy_image_recompress_quality = const_cast<char *>(kalite.constData());
        o.gray_lossless_image_subsample_method = FZ_SUBSAMPLE_BICUBIC;
        o.gray_lossy_image_subsample_method = FZ_SUBSAMPLE_BICUBIC;
        o.gray_lossless_image_subsample_threshold = esik;
        o.gray_lossless_image_subsample_to = dpi;
        o.gray_lossy_image_subsample_threshold = esik;
        o.gray_lossy_image_subsample_to = dpi;
        o.gray_lossless_image_recompress_method = FZ_RECOMPRESS_NEVER;
        o.gray_lossy_image_recompress_method = FZ_RECOMPRESS_JPEG;
        o.gray_lossy_image_recompress_quality = const_cast<char *>(kalite.constData());
        o.bitonal_image_subsample_method = FZ_SUBSAMPLE_AVERAGE;
        o.bitonal_image_subsample_threshold = qMax(esik, 400);
        o.bitonal_image_subsample_to = qMax(dpi, 300);
        o.bitonal_image_recompress_method = FZ_RECOMPRESS_NEVER;
        muCall([&] { pdf_rewrite_images(C(), doc.pdf(), &o); });
    });
}

void toGrayscale(Document &doc)
{
    doc.edit("Gri tonlamaya dönüştür", [&] {
        pdf_recolor_options o{};
        o.num_comp = 1;
        for (int i = 0; i < doc.pageCount(); ++i)
            muCall([&] { pdf_recolor_page(C(), doc.pdf(), i, &o); });
    });
}

// ================================================================ OCR

bool ocrAvailable()
{
#ifdef PA_HAVE_OCR
    return true;
#else
    return false;
#endif
}

namespace {
struct OcrIlerleme {
    const Progress *p;
    int sayfa, toplam;
    bool iptal = false;
};
int ocrGeriBildirim(fz_context *, void *arg, int yuzde)
{
    auto *o = static_cast<OcrIlerleme *>(arg);
    if (o->p && *o->p && !(*o->p)(o->sayfa * 100 + yuzde, o->toplam * 100)) {
        o->iptal = true;
        return 1;
    }
    return 0;
}
} // namespace

int ocrPages(Document &doc, const QList<int> &pages, const QString &languages, const QString &tessdata, int dpi, const Progress &p)
{
    doc.requirePdf();
    const QList<int> l = tumu(doc, pages);
    const QByteArray dil = languages.toUtf8(), veri = QDir::toNativeSeparators(tessdata).toUtf8();
    fz_context *c = C();
    const float olcek = float(dpi) / 72.0f;
    struct Satir { QRectF r; QString t; };
    QMap<int, QList<marks::TextLine>> sonuclar;
    int k = 0;
    for (int i : l) {
        OcrIlerleme ilerleme{&p, k++, int(l.size())};
        fz_page *sayfa = nullptr;
        fz_stext_page *st = nullptr;
        fz_device *sdev = nullptr, *ocr = nullptr;
        try {
            muCall([&] {
                sayfa = fz_load_page(c, doc.fz(), i);
                const fz_rect sinir = fz_bound_page(c, sayfa);
                const fz_matrix ctm = fz_scale(olcek, olcek);
                const fz_rect kutu = fz_transform_rect(sinir, ctm);
                st = fz_new_stext_page(c, kutu);
                fz_stext_options o{};
                sdev = fz_new_stext_device(c, st, &o);
                ocr = fz_new_ocr_device(c, sdev, ctm, kutu, 1, dil.isEmpty() ? "tur+eng" : dil.constData(),
                                        veri.isEmpty() ? nullptr : veri.constData(), ocrGeriBildirim, &ilerleme);
                fz_run_page(c, sayfa, ocr, ctm, nullptr);
                fz_close_device(c, ocr);
                fz_close_device(c, sdev);
            });
        } catch (...) {
            fz_drop_device(c, ocr);
            fz_drop_device(c, sdev);
            fz_drop_stext_page(c, st);
            fz_drop_page(c, sayfa);
            if (ilerleme.iptal)
                throw MuError("İptal edildi.");
            throw;
        }
        fz_drop_device(c, ocr);
        fz_drop_device(c, sdev);
        fz_drop_page(c, sayfa);
        QList<marks::TextLine> satirlar;
        for (fz_stext_block *b = st->first_block; b; b = b->next) {
            if (b->type != FZ_STEXT_BLOCK_TEXT)
                continue;
            for (fz_stext_line *ln = b->u.t.first_line; ln; ln = ln->next) {
                QString t;
                for (fz_stext_char *ch = ln->first_char; ch; ch = ch->next)
                    t += karakter(ch->c);
                t = t.trimmed();
                if (t.isEmpty())
                    continue;
                const fz_rect r = ln->bbox;
                satirlar.append({QRectF(QPointF(r.x0 / olcek, r.y0 / olcek), QPointF(r.x1 / olcek, r.y1 / olcek)), t});
            }
        }
        fz_drop_stext_page(c, st);
        if (!satirlar.isEmpty())
            sonuclar.insert(i, satirlar);
    }
    if (sonuclar.isEmpty())
        return 0;
    doc.edit("OCR metin katmanı", [&] {
        for (auto it = sonuclar.begin(); it != sonuclar.end(); ++it)
            marks::addInvisibleText(doc, it.key(), it.value());
    });
    if (p)
        p(int(l.size()) * 100, int(l.size()) * 100);
    return int(sonuclar.size());
}

// ================================================================ karşılaştırma

namespace {
struct Kelime {
    QString t;
    QRectF r;
};

QList<Kelime> kelimeler(const Document &d, int page)
{
    QList<Kelime> l;
    Metin m(d, page);
    for (fz_stext_block *b = m.st->first_block; b; b = b->next) {
        if (b->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *ln = b->u.t.first_line; ln; ln = ln->next) {
            Kelime k;
            for (fz_stext_char *ch = ln->first_char;; ch = ch->next) {
                const bool son = !ch;
                if (son || ch->c == ' ' || ch->c == '\t') {
                    if (!k.t.isEmpty())
                        l.append(k);
                    k = Kelime();
                    if (son)
                        break;
                    continue;
                }
                k.t += karakter(ch->c);
                const QRectF r = qr(fz_rect_from_quad(ch->quad));
                k.r = k.r.isNull() ? r : k.r.united(r);
            }
        }
    }
    return l;
}

// Myers fark algoritması: a ve b dizilerinin ortak alt dizisini işaretler (true = ortak)
void fark(const QList<Kelime> &a, const QList<Kelime> &b, std::vector<bool> &aOrtak, std::vector<bool> &bOrtak)
{
    const int n = int(a.size()), m = int(b.size());
    aOrtak.assign(size_t(n), false);
    bOrtak.assign(size_t(m), false);
    const int maks = n + m;
    std::vector<int> v(size_t(2 * maks + 2), 0);
    std::vector<std::vector<int>> iz;
    const int off = maks + 1;
    int bulunanD = -1;
    for (int d = 0; d <= maks && bulunanD < 0; ++d) {
        iz.push_back(v);
        for (int k = -d; k <= d; k += 2) {
            int x;
            if (k == -d || (k != d && v[size_t(off + k - 1)] < v[size_t(off + k + 1)]))
                x = v[size_t(off + k + 1)];
            else
                x = v[size_t(off + k - 1)] + 1;
            int y = x - k;
            while (x < n && y < m && a[x].t == b[y].t) { ++x; ++y; }
            v[size_t(off + k)] = x;
            if (x >= n && y >= m) { bulunanD = d; break; }
        }
        if (d > 4000)   // çok farklı sayfalar: kaba sonuç yeterli
            break;
    }
    if (bulunanD < 0)
        return;
    int x = n, y = m;
    for (int d = bulunanD; d > 0; --d) {
        const std::vector<int> &vp = iz[size_t(d)];
        const int k = x - y;
        int oncekiK;
        if (k == -d || (k != d && vp[size_t(off + k - 1)] < vp[size_t(off + k + 1)]))
            oncekiK = k + 1;
        else
            oncekiK = k - 1;
        const int ox = vp[size_t(off + oncekiK)], oy = ox - oncekiK;
        while (x > ox && y > oy) {
            aOrtak[size_t(--x)] = true;
            bOrtak[size_t(--y)] = true;
        }
        x = ox;
        y = oy;
    }
    while (x > 0 && y > 0) {
        aOrtak[size_t(--x)] = true;
        bOrtak[size_t(--y)] = true;
    }
}
} // namespace

QList<PageDiff> compareDocuments(const Document &oldDoc, Document &newDoc)
{
    QList<PageDiff> sonuc;
    const int n = qMax(oldDoc.pageCount(), newDoc.pageCount());
    struct Ek { int page; QList<QRectF> eklenen; QStringList silinen; QPointF yer; };
    QList<Ek> ekler;
    for (int i = 0; i < n; ++i) {
        const QList<Kelime> a = i < oldDoc.pageCount() ? kelimeler(oldDoc, i) : QList<Kelime>();
        if (i >= newDoc.pageCount()) {
            PageDiff pd;
            pd.page = i;
            pd.deleted = int(a.size());
            sonuc.append(pd);
            continue;
        }
        const QList<Kelime> b = kelimeler(newDoc, i);
        std::vector<bool> ao, bo;
        fark(a, b, ao, bo);
        PageDiff pd;
        pd.page = i;
        Ek e{i, {}, {}, QPointF(20, 20)};
        // eklenen sözcükler: aynı satırdaki ardışık sözcükleri birleştir
        QRectF birlesik;
        for (int k = 0; k < b.size(); ++k) {
            if (bo[size_t(k)]) {
                if (!birlesik.isNull()) { e.eklenen.append(birlesik); birlesik = QRectF(); }
                continue;
            }
            ++pd.inserted;
            if (!birlesik.isNull() && std::abs(birlesik.center().y() - b[k].r.center().y()) < b[k].r.height() * 0.5)
                birlesik = birlesik.united(b[k].r);
            else {
                if (!birlesik.isNull())
                    e.eklenen.append(birlesik);
                birlesik = b[k].r;
            }
        }
        if (!birlesik.isNull())
            e.eklenen.append(birlesik);
        QString grup;
        for (int k = 0; k < a.size(); ++k) {
            if (!ao[size_t(k)]) {
                ++pd.deleted;
                grup += (grup.isEmpty() ? QString() : QStringLiteral(" ")) + a[k].t;
            } else if (!grup.isEmpty()) {
                e.silinen.append(grup);
                grup.clear();
            }
        }
        if (!grup.isEmpty())
            e.silinen.append(grup);
        pd.deletedSnippets = e.silinen;
        if (pd.inserted || pd.deleted)
            ekler.append(e);
        sonuc.append(pd);
    }
    if (!ekler.isEmpty()) {
        newDoc.edit("Belgeleri karşılaştır", [&] {
            AnnotStyle yesil;
            yesil.color = QColor(0x66, 0xd1, 0x6b);
            yesil.author = QStringLiteral("Karşılaştırma");
            AnnotStyle kirmizi;
            kirmizi.color = QColor(0xe5, 0x39, 0x35);
            kirmizi.author = QStringLiteral("Karşılaştırma");
            for (const Ek &e : ekler) {
                if (!e.eklenen.isEmpty())
                    annots::addTextMarkup(newDoc, e.page, "Highlight", e.eklenen, yesil, QStringLiteral("Eklendi"));
                if (!e.silinen.isEmpty())
                    annots::addNote(newDoc, e.page, e.yer, QStringLiteral("Silinen metin:\n• ") + e.silinen.join(QStringLiteral("\n• ")).left(4000), kirmizi);
            }
        });
    }
    return sonuc;
}

// ================================================================ erişilebilirlik

QList<Check> accessibilityCheck(const Document &doc)
{
    QList<Check> l;
    if (!doc.isPdf()) {
        l.append({Check::Info, QStringLiteral("Belge türü"), QStringLiteral("Denetim yalnızca PDF belgelerinde yapılabilir.")});
        return l;
    }
    fz_context *c = C();
    pdf_document *pdf = doc.pdf();
    int etiketli = 0, isaretli = 0, gorunenBaslik = 0, sekmeSirasi = 0, sayfaSayisi = 0, figur = 0, figurAlt = 0;
    int alan = 0, alanIpucu = 0, baglanti = 0, baglantiAciklama = 0;
    int dil = FZ_LANG_UNSET;
    muCall([&] {
        pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, pdf), PDF_NAME(Root));
        pdf_obj *yapi = pdf_dict_get(c, kok, PDF_NAME(StructTreeRoot));
        etiketli = yapi != nullptr;
        isaretli = pdf_to_bool(c, pdf_dict_gets(c, pdf_dict_gets(c, kok, "MarkInfo"), "Marked"));
        gorunenBaslik = pdf_to_bool(c, pdf_dict_gets(c, pdf_dict_gets(c, kok, "ViewerPreferences"), "DisplayDocTitle"));
        dil = pdf_document_language(c, pdf);
        sayfaSayisi = pdf_count_pages(c, pdf);
        for (int i = 0; i < sayfaSayisi; ++i) {
            pdf_obj *s = pdf_lookup_page_obj(c, pdf, i);
            if (pdf_to_name(c, pdf_dict_gets(c, s, "Tabs"))[0] == 'S')
                ++sekmeSirasi;
            pdf_obj *liste = pdf_dict_get(c, s, PDF_NAME(Annots));
            for (int k = 0; k < pdf_array_len(c, liste); ++k) {
                pdf_obj *a = pdf_array_get(c, liste, k);
                pdf_obj *tur = pdf_dict_get(c, a, PDF_NAME(Subtype));
                if (pdf_name_eq(c, tur, PDF_NAME(Widget))) {
                    ++alan;
                    if (pdf_dict_get_inheritable(c, a, PDF_NAME(TU)))
                        ++alanIpucu;
                } else if (pdf_name_eq(c, tur, PDF_NAME(Link))) {
                    ++baglanti;
                    if (pdf_dict_get(c, a, PDF_NAME(Contents)))
                        ++baglantiAciklama;
                }
            }
        }
        // yapı ağacındaki şekiller ve alternatif metinleri (en fazla 20000 düğüm)
        if (yapi) {
            QList<pdf_obj *> kuyruk{pdf_dict_get(c, yapi, PDF_NAME(K))};
            int sayac = 0;
            while (!kuyruk.isEmpty() && sayac++ < 20000) {
                pdf_obj *o = kuyruk.takeFirst();
                if (pdf_is_array(c, o)) {
                    for (int k = 0; k < pdf_array_len(c, o); ++k)
                        kuyruk.append(pdf_array_get(c, o, k));
                    continue;
                }
                if (!pdf_is_dict(c, o))
                    continue;
                if (pdf_name_eq(c, pdf_dict_get(c, o, PDF_NAME(S)), PDF_NAME(Figure))) {
                    ++figur;
                    if (pdf_dict_get(c, o, PDF_NAME(Alt)))
                        ++figurAlt;
                }
                kuyruk.append(pdf_dict_get(c, o, PDF_NAME(K)));
            }
        }
    });
    const QString baslik = doc.metadata(FZ_META_INFO_TITLE);
    l.append({baslik.trimmed().isEmpty() ? Check::Fail : Check::Pass, QStringLiteral("Belge başlığı"),
              baslik.trimmed().isEmpty() ? QStringLiteral("Belge özelliklerinde başlık yok. Ekran okuyucular dosya adını okur.")
                                         : QStringLiteral("Başlık: %1").arg(baslik)});
    l.append({gorunenBaslik ? Check::Pass : Check::Warning, QStringLiteral("Pencere başlığında belge başlığı"),
              gorunenBaslik ? QStringLiteral("Görüntüleyiciler başlığı gösterir.") : QStringLiteral("DisplayDocTitle ayarlı değil; pencerede dosya adı görünür.")});
    l.append({dil != FZ_LANG_UNSET ? Check::Pass : Check::Fail, QStringLiteral("Belge dili"),
              dil != FZ_LANG_UNSET ? QStringLiteral("Belge dili tanımlı.") : QStringLiteral("Belge dili tanımlı değil. Erişilebilirlik > Belge Dili ile ayarlayın.")});
    l.append({etiketli && isaretli ? Check::Pass : Check::Fail, QStringLiteral("Etiketli PDF"),
              etiketli ? (isaretli ? QStringLiteral("Belgede yapı ağacı var.") : QStringLiteral("Yapı ağacı var ama MarkInfo/Marked işaretli değil."))
                       : QStringLiteral("Belge etiketli değil; ekran okuyucular okuma sırasını ve başlıkları tanıyamaz. Kaynak uygulamadan etiketli PDF olarak dışa aktarın.")});
    int taranmis = 0;
    QList<int> taranmisSayfalar;
    for (int i = 0; i < sayfaSayisi; ++i)
        if (doc.pageText(i).trimmed().size() < 5) {
            ++taranmis;
            if (taranmisSayfalar.size() < 10)
                taranmisSayfalar.append(i + 1);
        }
    QStringList tsl;
    for (int s : taranmisSayfalar)
        tsl.append(QString::number(s));
    l.append({taranmis == 0 ? Check::Pass : (taranmis == sayfaSayisi ? Check::Fail : Check::Warning), QStringLiteral("Metin içeriği"),
              taranmis == 0 ? QStringLiteral("Tüm sayfalarda seçilebilir metin var.")
                            : QStringLiteral("%1 sayfada metin yok (taranmış olabilir): %2. Dönüştür > OCR ile metin katmanı ekleyin.").arg(taranmis).arg(tsl.join(QStringLiteral(", ")))});
    std::vector<OutlineItem> ol = doc.outline();
    l.append({sayfaSayisi <= 20 || !ol.empty() ? Check::Pass : Check::Warning, QStringLiteral("Yer imleri"),
              !ol.empty() ? QStringLiteral("%1 yer imi var.").arg(ol.size())
                          : sayfaSayisi <= 20 ? QStringLiteral("Kısa belge; yer imi gerekmiyor.") : QStringLiteral("20 sayfadan uzun belgede yer imi yok. Yer İmleri > Başlıklardan ile oluşturun.")});
    if (etiketli)
        l.append({figur == figurAlt ? Check::Pass : Check::Fail, QStringLiteral("Şekillerin alternatif metni"),
                  figur == 0 ? QStringLiteral("Yapı ağacında şekil yok.") : QStringLiteral("%1 şekilden %2 tanesinde alternatif metin var.").arg(figur).arg(figurAlt)});
    if (etiketli) {
        const tagging::Summary ys = tagging::summary(doc);
        l.append({ys.mcids > 0 ? Check::Pass : Check::Fail, QStringLiteral("Etiketli içerik"),
                  ys.mcids > 0 ? QStringLiteral("Yapı ağacı %1 işaretli içerik parçasına bağlı.").arg(ys.mcids)
                               : QStringLiteral("Yapı ağacı sayfa içeriğine bağlı değil (boş etiketler). Erişilebilirlik > Erişilebilir PDF Yap ile yeniden etiketleyin.")});
        if (ys.headings == 0 && sayfaSayisi > 2)
            l.append({Check::Warning, QStringLiteral("Başlık yapısı"), QStringLiteral("Yapıda başlık (H1–H6) yok; ekran okuyucuyla gezinme zorlaşır.")});
        else if (ys.headings > 0)
            l.append({ys.headingSkips == 0 && ys.firstHeadingLevel == 1 ? Check::Pass : Check::Warning, QStringLiteral("Başlık yapısı"),
                      ys.headingSkips == 0 && ys.firstHeadingLevel == 1
                          ? QStringLiteral("%1 başlık, düzey atlaması yok.").arg(ys.headings)
                          : QStringLiteral("%1 başlık; %2 düzey atlaması var%3.").arg(ys.headings).arg(ys.headingSkips).arg(ys.firstHeadingLevel != 1 ? QStringLiteral(", ilk başlık H1 değil") : QString())});
        if (ys.tables > 0)
            l.append({ys.tablesWithHeader == ys.tables ? Check::Pass : Check::Fail, QStringLiteral("Tablo başlık hücreleri"),
                      QStringLiteral("%1 tablodan %2 tanesinde başlık hücresi (TH) var.").arg(ys.tables).arg(ys.tablesWithHeader)});
    }
    if (alan)
        l.append({alan == alanIpucu ? Check::Pass : Check::Warning, QStringLiteral("Form alanı açıklamaları"),
                  QStringLiteral("%1 alandan %2 tanesinde araç ipucu (TU) var.").arg(alan).arg(alanIpucu)});
    if (alan || baglanti)
        l.append({sekmeSirasi == sayfaSayisi ? Check::Pass : Check::Warning, QStringLiteral("Sekme sırası"),
                  sekmeSirasi == sayfaSayisi ? QStringLiteral("Sekme sırası belge yapısını izliyor.") : QStringLiteral("Sayfaların sekme sırası yapıya göre (Tabs /S) ayarlı değil.")});
    if (baglanti)
        l.append({baglanti == baglantiAciklama ? Check::Pass : Check::Info, QStringLiteral("Bağlantı açıklamaları"),
                  QStringLiteral("%1 bağlantıdan %2 tanesinde açıklama var.").arg(baglanti).arg(baglantiAciklama)});
    int izin = 1;
    muCall([&] { izin = pdf_has_permission(c, pdf, FZ_PERMISSION_COPY); });
    l.append({izin ? Check::Pass : Check::Fail, QStringLiteral("Güvenlik ayarları"),
              izin ? QStringLiteral("Metin kopyalamaya ve yardımcı teknolojilere izin veriliyor.") : QStringLiteral("Şifreleme metin erişimini engelliyor; ekran okuyucular içeriği okuyamayabilir.")});
    return l;
}

QString accessibilityReportHtml(const Document &doc, const QList<Check> &checks)
{
    int gecti = 0, uyari = 0, hata = 0;
    for (const Check &c : checks) {
        if (c.status == Check::Pass) ++gecti;
        else if (c.status == Check::Warning) ++uyari;
        else if (c.status == Check::Fail) ++hata;
    }
    QString h = QStringLiteral(
        "<html lang=\"tr\"><head><meta charset=\"utf-8\"><title>Erişilebilirlik Raporu</title>"
        "<style>body{font-family:Segoe UI,Arial,sans-serif;margin:24px;color:#222}h1{color:#1a3c6e}"
        "table{border-collapse:collapse;width:100%}td,th{border:1px solid #ccd;padding:8px;text-align:left;vertical-align:top}"
        "th{background:#eef2f7}.g{color:#2e7d32;font-weight:bold}.u{color:#ef6c00;font-weight:bold}.h{color:#c62828;font-weight:bold}.b{color:#1565c0;font-weight:bold}"
        "</style></head><body><h1>Erişilebilirlik Raporu</h1>");
    h += QStringLiteral("<p><b>Belge:</b> %1<br><b>Sayfa:</b> %2<br><b>Tarih:</b> %3</p>")
             .arg(QFileInfo(doc.path()).fileName().toHtmlEscaped())
             .arg(doc.pageCount())
             .arg(QLocale(QLocale::Turkish).toString(QDateTime::currentDateTime(), QLocale::ShortFormat));
    h += QStringLiteral("<p><span class=\"g\">%1 geçti</span> · <span class=\"u\">%2 uyarı</span> · <span class=\"h\">%3 hata</span></p>")
             .arg(gecti).arg(uyari).arg(hata);
    h += QStringLiteral("<table><tr><th>Durum</th><th>Denetim</th><th>Açıklama</th></tr>");
    for (const Check &c : checks) {
        const char *sinif = c.status == Check::Pass ? "g" : c.status == Check::Warning ? "u" : c.status == Check::Fail ? "h" : "b";
        const QString durum = c.status == Check::Pass ? QStringLiteral("Geçti") : c.status == Check::Warning ? QStringLiteral("Uyarı")
                              : c.status == Check::Fail ? QStringLiteral("Hata") : QStringLiteral("Bilgi");
        h += QStringLiteral("<tr><td class=\"%1\">%2</td><td>%3</td><td>%4</td></tr>")
                 .arg(QLatin1String(sinif), durum, c.title.toHtmlEscaped(), c.detail.toHtmlEscaped());
    }
    h += QStringLiteral("</table><p style=\"color:#777\">Otomatik denetim; okuma sırası, renk karşıtlığı ve alternatif metinlerin anlamı elle gözden geçirilmelidir.</p></body></html>");
    return h;
}

} // namespace pa::convert

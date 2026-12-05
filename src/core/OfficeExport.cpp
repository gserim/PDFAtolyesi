// Düzenlenebilir Word / Excel / PowerPoint dışa aktarımı (mizanpaj çözümlemesi üzerinden).
#include <QBuffer>
#include <QImage>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <cmath>

#include "core/Convert.h"
#include "core/Document.h"
#include "core/Reflow.h"
#include "core/ZipWriter.h"

namespace pa::convert {

namespace {

using namespace pa::reflow;

const char *XML_BASLIK = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";

QString xesc(const QString &s)
{
    QString r;
    r.reserve(s.size() + 8);
    for (QChar c : s) {
        const ushort u = c.unicode();
        if (u == '&') r += QStringLiteral("&amp;");
        else if (u == '<') r += QStringLiteral("&lt;");
        else if (u == '>') r += QStringLiteral("&gt;");
        else if (u == '"') r += QStringLiteral("&quot;");
        else if (u < 0x20 && u != '\t' && u != '\n' && u != '\r') continue;
        else if (u == 0xFFFE || u == 0xFFFF) continue;
        else r += c;
    }
    return r;
}

int twip(double pt) { return int(std::lround(pt * 20)); }
qint64 emu(double pt) { return qint64(std::llround(pt * 12700)); }

QString renkHex(const QColor &c) { return QStringLiteral("%1%2%3").arg(c.red(), 2, 16, QLatin1Char('0')).arg(c.green(), 2, 16, QLatin1Char('0')).arg(c.blue(), 2, 16, QLatin1Char('0')).toUpper(); }

QString dilTahmini(const Result &r)
{
    qint64 harf = 0, tr = 0;
    for (const Page &p : r.pages)
        for (const Block &b : p.blocks)
            if (b.type == Block::Paragraph)
                for (const Run &run : b.para.runs)
                    for (QChar c : run.text)
                        if (c.isLetter()) {
                            ++harf;
                            if (QStringLiteral("ğüşıöçĞÜŞİÖÇ").contains(c)) ++tr;
                        }
    return harf > 0 && double(tr) / double(harf) > 0.008 ? QStringLiteral("tr-TR") : QStringLiteral("en-US");
}

QString baskinYazi(const Result &r)
{
    QMap<QString, int> say;
    for (const Page &p : r.pages)
        for (const Block &b : p.blocks)
            if (b.type == Block::Paragraph && b.para.headingLevel == 0)
                for (const Run &run : b.para.runs)
                    say[run.font] += int(run.text.size());
    QString en;
    int n = 0;
    for (auto it = say.begin(); it != say.end(); ++it)
        if (it.value() > n) { n = it.value(); en = it.key(); }
    return en.isEmpty() ? QStringLiteral("Calibri") : en;
}

// ================================================================ DOCX
struct DocxDurum {
    QMap<QString, QPair<QString, QByteArray>> medya;   // ad → (uzantı, veri)
    QList<QPair<QString, QString>> iliskiler;           // id → hedef (resimler)
    int sonId = 100;
    int resimNo = 0;
    int docPrId = 1;
    QList<QPair<int, int>> sayiListeleri;                // numId → başlangıç
    QMap<int, int> grupNum;                               // listGroup → numId
    QMap<int, QString> numFormatlari;                     // numId → abstract tür
    int sonNum = 10;
    QString dil;
};

QString runXml(const Run &r, bool hucre = false)
{
    Q_UNUSED(hucre)
    QString rpr;
    const QString f = xesc(r.font);
    rpr += QStringLiteral("<w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\" w:cs=\"%1\" w:eastAsia=\"%1\"/>").arg(f);
    if (r.bold) rpr += QStringLiteral("<w:b/><w:bCs/>");
    if (r.italic) rpr += QStringLiteral("<w:i/><w:iCs/>");
    if (r.color != QColor(0, 0, 0)) rpr += QStringLiteral("<w:color w:val=\"%1\"/>").arg(renkHex(r.color));
    const int hp = qBound(2, int(std::lround(r.size * 2)), 3276);
    rpr += QStringLiteral("<w:sz w:val=\"%1\"/><w:szCs w:val=\"%1\"/>").arg(hp);
    if (r.pageNumber)
        return QStringLiteral("<w:r><w:rPr>%1</w:rPr><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:rPr>%1</w:rPr><w:instrText xml:space=\"preserve\"> PAGE </w:instrText></w:r>"
                              "<w:r><w:rPr>%1</w:rPr><w:fldChar w:fldCharType=\"separate\"/></w:r><w:r><w:rPr>%1</w:rPr><w:t>1</w:t></w:r><w:r><w:rPr>%1</w:rPr><w:fldChar w:fldCharType=\"end\"/></w:r>").arg(rpr);
    QString govde;
    QString cur;
    auto bosalt = [&] {
        if (!cur.isEmpty()) {
            govde += QStringLiteral("<w:t xml:space=\"preserve\">%1</w:t>").arg(xesc(cur));
            cur.clear();
        }
    };
    for (QChar c : r.text) {
        if (c == QLatin1Char('\t')) { bosalt(); govde += QStringLiteral("<w:tab/>"); }
        else if (c == QLatin1Char('\n')) { bosalt(); govde += QStringLiteral("<w:br/>"); }
        else cur += c;
    }
    bosalt();
    if (govde.isEmpty())
        return {};
    return QStringLiteral("<w:r><w:rPr>%1</w:rPr>%2</w:r>").arg(rpr, govde);
}

QString jc(Align a)
{
    switch (a) {
    case Align::Center: return QStringLiteral("<w:jc w:val=\"center\"/>");
    case Align::Right: return QStringLiteral("<w:jc w:val=\"right\"/>");
    case Align::Justify: return QStringLiteral("<w:jc w:val=\"both\"/>");
    default: return {};
    }
}

QString paraXml(const Para &p, DocxDurum &d, bool sayfaBasi, bool hucre, const QString &ekPPr = {})
{
    QString ppr;
    if (!hucre && p.headingLevel > 0)
        ppr += QStringLiteral("<w:pStyle w:val=\"Heading%1\"/>").arg(p.headingLevel);
    if (!hucre && p.headingLevel > 0)
        ppr += QStringLiteral("<w:keepNext/>");
    if (sayfaBasi)
        ppr += QStringLiteral("<w:pageBreakBefore/>");
    if (p.list != ListKind::None && !hucre) {
        int numId = 1;
        if (p.list == ListKind::Number) {
            if (!d.grupNum.contains(p.listGroup)) {
                d.grupNum[p.listGroup] = d.sonNum;
                d.numFormatlari[d.sonNum] = p.numFmt.isEmpty() ? QStringLiteral("decimal") : p.numFmt;
                d.sayiListeleri.append({d.sonNum, p.listStart});
                ++d.sonNum;
            }
            numId = d.grupNum[p.listGroup];
        }
        ppr += QStringLiteral("<w:numPr><w:ilvl w:val=\"%1\"/><w:numId w:val=\"%2\"/></w:numPr>").arg(qBound(0, p.listLevel, 8)).arg(numId);
    }
    QString aralik = QStringLiteral("<w:spacing w:before=\"%1\" w:after=\"0\"").arg(hucre ? 0 : twip(p.spaceBefore));
    if (p.lineMultiple != 1.0)
        aralik += QStringLiteral(" w:line=\"%1\" w:lineRule=\"auto\"").arg(int(std::lround(p.lineMultiple * 240)));
    aralik += QStringLiteral("/>");
    ppr += aralik;
    if (!hucre && p.list == ListKind::None && (p.indentLeft > 0 || p.firstLine != 0)) {
        QString ind = QStringLiteral("<w:ind w:left=\"%1\"").arg(twip(p.indentLeft));
        if (p.firstLine > 0) ind += QStringLiteral(" w:firstLine=\"%1\"").arg(twip(p.firstLine));
        else if (p.firstLine < 0) ind += QStringLiteral(" w:hanging=\"%1\"").arg(twip(-p.firstLine));
        ppr += ind + QStringLiteral("/>");
    }
    ppr += jc(p.align);
    ppr += ekPPr;
    QString runs;
    for (const Run &r : p.runs)
        runs += runXml(r);
    if (runs.isEmpty() && p.runs.isEmpty()) {
        // boş paragraf
    }
    return QStringLiteral("<w:p><w:pPr>%1</w:pPr>%2</w:p>").arg(ppr, runs);
}

QString resimXml(const Image &im, double genislik, double yukseklik, DocxDurum &d)
{
    ++d.resimNo;
    const QString ad = QStringLiteral("image%1.%2").arg(d.resimNo).arg(im.ext == QLatin1String("jpeg") ? QStringLiteral("jpeg") : QStringLiteral("png"));
    d.medya[ad] = {im.ext, im.data};
    const QString rid = QStringLiteral("rIdImg%1").arg(d.resimNo);
    d.iliskiler.append({rid, QStringLiteral("media/") + ad});
    const qint64 cx = emu(genislik), cy = emu(yukseklik);
    return QStringLiteral(
               "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\"><wp:extent cx=\"%1\" cy=\"%2\"/>"
               "<wp:docPr id=\"%3\" name=\"Resim %4\" descr=\"\"/><wp:cNvGraphicFramePr><a:graphicFrameLocks noChangeAspect=\"1\"/></wp:cNvGraphicFramePr>"
               "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:pic>"
               "<pic:nvPicPr><pic:cNvPr id=\"%3\" name=\"%5\"/><pic:cNvPicPr/></pic:nvPicPr>"
               "<pic:blipFill><a:blip r:embed=\"%6\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>"
               "<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"%1\" cy=\"%2\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr>"
               "</pic:pic></a:graphicData></a:graphic></wp:inline></w:drawing></w:r>")
        .arg(cx).arg(cy).arg(d.docPrId++).arg(d.resimNo).arg(ad, rid);
}

QString tabloXml(const Table &t, double solSinir, DocxDurum &d)
{
    const int R = t.rows(), Cn = t.cols();
    if (R == 0 || Cn == 0)
        return {};
    QString x;
    double toplam = 0;
    QList<int> gen;
    for (int c = 0; c < Cn; ++c) {
        const int w = std::max(60, twip(t.colEdges[c + 1] - t.colEdges[c]));
        gen << w;
        toplam += w;
    }
    x += QStringLiteral("<w:tbl><w:tblPr><w:tblW w:w=\"%1\" w:type=\"dxa\"/>").arg(int(toplam));
    const int girinti = std::max(0, twip(t.box.left() - solSinir));
    if (girinti > 0)
        x += QStringLiteral("<w:tblInd w:w=\"%1\" w:type=\"dxa\"/>").arg(girinti);
    if (t.ruled) {
        x += QStringLiteral("<w:tblBorders>");
        for (const char *k : {"top", "left", "bottom", "right", "insideH", "insideV"})
            x += QStringLiteral("<w:%1 w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"000000\"/>").arg(QLatin1String(k));
        x += QStringLiteral("</w:tblBorders>");
    }
    x += QStringLiteral("<w:tblLayout w:type=\"fixed\"/><w:tblCellMar><w:left w:w=\"70\" w:type=\"dxa\"/><w:right w:w=\"70\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr><w:tblGrid>");
    for (int w : gen)
        x += QStringLiteral("<w:gridCol w:w=\"%1\"/>").arg(w);
    x += QStringLiteral("</w:tblGrid>");
    // hücre haritası
    QVector<QVector<const Cell *>> baslayan(R, QVector<const Cell *>(Cn, nullptr));
    QVector<QVector<const Cell *>> kapsayan(R, QVector<const Cell *>(Cn, nullptr));
    for (const Cell &c : t.cells) {
        if (c.row >= R || c.col >= Cn) continue;
        baslayan[c.row][c.col] = &c;
        for (int a = c.row; a < std::min(R, c.row + c.rowSpan); ++a)
            for (int b = c.col; b < std::min(Cn, c.col + c.colSpan); ++b)
                kapsayan[a][b] = &c;
    }
    for (int r = 0; r < R; ++r) {
        const double h = t.rowEdges[r + 1] - t.rowEdges[r];
        x += QStringLiteral("<w:tr><w:trPr><w:cantSplit/><w:trHeight w:val=\"%1\" w:hRule=\"atLeast\"/></w:trPr>").arg(std::max(120, twip(h)));
        for (int c = 0; c < Cn;) {
            const Cell *bas = baslayan[r][c];
            const Cell *kap = kapsayan[r][c];
            if (bas) {
                int w = 0;
                for (int k = c; k < std::min(Cn, c + bas->colSpan); ++k) w += gen[k];
                x += QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"%1\" w:type=\"dxa\"/>").arg(w);
                if (bas->colSpan > 1) x += QStringLiteral("<w:gridSpan w:val=\"%1\"/>").arg(bas->colSpan);
                if (bas->rowSpan > 1) x += QStringLiteral("<w:vMerge w:val=\"restart\"/>");
                x += QStringLiteral("</w:tcPr>");
                if (bas->paras.isEmpty())
                    x += QStringLiteral("<w:p><w:pPr><w:spacing w:before=\"0\" w:after=\"0\"/></w:pPr></w:p>");
                for (const Para &p : bas->paras)
                    x += paraXml(p, d, false, true);
                x += QStringLiteral("</w:tc>");
                c += bas->colSpan;
            } else if (kap && kap->row < r) {
                int w = 0;
                for (int k = c; k < std::min(Cn, kap->col + kap->colSpan); ++k) w += gen[k];
                x += QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"%1\" w:type=\"dxa\"/>").arg(w);
                if (kap->colSpan > 1) x += QStringLiteral("<w:gridSpan w:val=\"%1\"/>").arg(kap->colSpan);
                x += QStringLiteral("<w:vMerge/></w:tcPr><w:p><w:pPr><w:spacing w:before=\"0\" w:after=\"0\"/></w:pPr></w:p></w:tc>");
                c += kap->colSpan;
            } else if (kap) {
                ++c;     // aynı satırda sol hücrenin birleşik parçası: zaten gridSpan ile sayıldı
            } else {
                x += QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"%1\" w:type=\"dxa\"/></w:tcPr><w:p><w:pPr><w:spacing w:before=\"0\" w:after=\"0\"/></w:pPr></w:p></w:tc>").arg(gen[c]);
                ++c;
            }
        }
        x += QStringLiteral("</w:tr>");
    }
    x += QStringLiteral("</w:tbl>");
    return x;
}

QString numberingXml(const DocxDurum &d)
{
    QString x = QString::fromLatin1(XML_BASLIK) + QStringLiteral("<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">");
    auto soyut = [&](int id, const QString &fmt, const QString &metinFn, bool madde) {
        x += QStringLiteral("<w:abstractNum w:abstractNumId=\"%1\"><w:multiLevelType w:val=\"hybridMultilevel\"/>").arg(id);
        for (int l = 0; l < 9; ++l) {
            const QString metin = madde ? QString::fromUtf8(l % 3 == 0 ? "•" : l % 3 == 1 ? "o" : "▪") : metinFn.arg(l + 1);
            x += QStringLiteral("<w:lvl w:ilvl=\"%1\"><w:start w:val=\"1\"/><w:numFmt w:val=\"%2\"/><w:lvlText w:val=\"%3\"/><w:lvlJc w:val=\"left\"/>"
                                "<w:pPr><w:ind w:left=\"%4\" w:hanging=\"360\"/></w:pPr>")
                     .arg(QString::number(l), madde ? QStringLiteral("bullet") : fmt, xesc(metin), QString::number(720 + 360 * l));
            if (madde)
                x += QStringLiteral("<w:rPr><w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\" w:cs=\"%1\" w:hint=\"default\"/></w:rPr>").arg(l % 3 == 1 ? QStringLiteral("Courier New") : QStringLiteral("Arial"));
            x += QStringLiteral("</w:lvl>");
        }
        x += QStringLiteral("</w:abstractNum>");
    };
    soyut(1, QString(), QString(), true);
    soyut(2, QStringLiteral("decimal"), QStringLiteral("%%1."), false);
    soyut(3, QStringLiteral("lowerLetter"), QStringLiteral("%%1)"), false);
    x += QStringLiteral("<w:num w:numId=\"1\"><w:abstractNumId w:val=\"1\"/></w:num>");
    for (const auto &n : d.sayiListeleri) {
        const QString fmt = d.numFormatlari.value(n.first);
        x += QStringLiteral("<w:num w:numId=\"%1\"><w:abstractNumId w:val=\"%2\"/><w:lvlOverride w:ilvl=\"0\"><w:startOverride w:val=\"%3\"/></w:lvlOverride></w:num>")
                 .arg(n.first).arg(fmt == QLatin1String("lowerLetter") ? 3 : 2).arg(std::max(1, n.second));
    }
    x += QStringLiteral("</w:numbering>");
    return x;
}

QString stillerXml(const QString &yazi, double boyut, const QString &dil)
{
    QString x = QString::fromLatin1(XML_BASLIK) + QStringLiteral("<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">");
    x += QStringLiteral("<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\" w:cs=\"%1\" w:eastAsia=\"%1\"/><w:sz w:val=\"%2\"/><w:szCs w:val=\"%2\"/>"
                        "<w:lang w:val=\"%3\" w:eastAsia=\"en-US\" w:bidi=\"ar-SA\"/></w:rPr></w:rPrDefault>"
                        "<w:pPrDefault><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>")
             .arg(xesc(yazi)).arg(int(std::lround(boyut * 2))).arg(dil);
    x += QStringLiteral("<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>");
    for (int i = 1; i <= 4; ++i)
        x += QStringLiteral("<w:style w:type=\"paragraph\" w:styleId=\"Heading%1\"><w:name w:val=\"heading %1\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:qFormat/>"
                            "<w:pPr><w:keepNext/><w:outlineLvl w:val=\"%2\"/></w:pPr></w:style>").arg(i).arg(i - 1);
    x += QStringLiteral("<w:style w:type=\"table\" w:default=\"1\" w:styleId=\"TableNormal\"><w:name w:val=\"Normal Table\"/><w:uiPriority w:val=\"99\"/><w:semiHidden/>"
                        "<w:tblPr><w:tblInd w:w=\"0\" w:type=\"dxa\"/><w:tblCellMar><w:top w:w=\"0\" w:type=\"dxa\"/><w:left w:w=\"108\" w:type=\"dxa\"/><w:bottom w:w=\"0\" w:type=\"dxa\"/><w:right w:w=\"108\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr></w:style>");
    x += QStringLiteral("</w:styles>");
    return x;
}

QString basAltXml(const QList<Para> &paras, bool ust, DocxDurum &d)
{
    const QString kok = ust ? QStringLiteral("hdr") : QStringLiteral("ftr");
    QString x = QString::fromLatin1(XML_BASLIK) +
                QStringLiteral("<w:%1 xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">").arg(kok);
    for (const Para &p : paras) {
        Para q = p;
        q.spaceBefore = 0;
        x += paraXml(q, d, false, true);
    }
    if (paras.isEmpty())
        x += QStringLiteral("<w:p/>");
    x += QStringLiteral("</w:%1>").arg(kok);
    return x;
}

} // namespace

void exportWordEditable(const Document &doc, const QString &path, const Progress &p, const QList<int> &pages)
{
    Options opt;
    Result r = analyze(doc, pages, opt, p ? Progress([&](int a, int b) { return p(a, b * 2); }) : Progress());
    DocxDurum d;
    d.dil = dilTahmini(r);
    const QString govdeYazi = baskinYazi(r);

    QString govde;
    int sectNo = 0;
    auto sectPr = [&](const Page &pg, const Result &res, bool sonSayfa, bool ilk) {
        Q_UNUSED(res)
        Q_UNUSED(sonSayfa)
        const QRectF k = pg.content;
        const double sol = qBound(18.0, k.left(), 200.0);
        const double sag = qBound(18.0, pg.size.width() - k.right(), 200.0);
        const double ust = qBound(18.0, k.top(), 200.0);
        const double alt = qBound(18.0, pg.size.height() - k.bottom(), 200.0);
        QString s = QStringLiteral("<w:sectPr>");
        if (ilk && (!r.header.isEmpty() || !r.footer.isEmpty())) {
            if (!r.header.isEmpty()) s += QStringLiteral("<w:headerReference w:type=\"default\" r:id=\"rIdHdr\"/>");
            if (!r.footer.isEmpty()) s += QStringLiteral("<w:footerReference w:type=\"default\" r:id=\"rIdFtr\"/>");
        }
        s += QStringLiteral("<w:pgSz w:w=\"%1\" w:h=\"%2\"/><w:pgMar w:top=\"%3\" w:right=\"%4\" w:bottom=\"%5\" w:left=\"%6\" w:header=\"%7\" w:footer=\"%7\" w:gutter=\"0\"/></w:sectPr>")
                 .arg(twip(pg.size.width())).arg(twip(pg.size.height())).arg(twip(ust)).arg(twip(sag)).arg(twip(alt)).arg(twip(sol)).arg(twip(std::min(36.0, std::min(ust, alt) * 0.6)));
        return s;
    };

    for (int pi = 0; pi < r.pages.size(); ++pi) {
        Page &pg = r.pages[pi];
        if (p && !p(r.pages.size() + pi, int(r.pages.size()) * 2))
            throw MuError("İptal edildi.");
        const double solSinir = qBound(18.0, pg.content.left(), 200.0);
        const double icGenislik = pg.size.width() - solSinir - qBound(18.0, pg.size.width() - pg.content.right(), 200.0);
        // metinsiz taranmış sayfa: resmi akışa koy
        if (pg.blocks.isEmpty() && pg.hasScanImage && !pg.backgrounds.isEmpty()) {
            Block b;
            b.type = Block::ImageBlock;
            b.image = pg.backgrounds.first();
            b.box = QRectF(solSinir, pg.content.top(), icGenislik, icGenislik * b.image.box.height() / std::max(1.0, b.image.box.width()));
            pg.blocks.append(b);
        }
        bool ilkBlok = true;
        // bölüm sonu: sayfa boyutu/kenar boşlukları değişiyorsa yeni bölüm
        for (int bi = 0; bi < pg.blocks.size(); ++bi) {
            const Block &b = pg.blocks[bi];
            const bool sayfaBasi = ilkBlok && pi > 0;
            if (b.type == Block::Paragraph) {
                govde += paraXml(b.para, d, sayfaBasi, false);
            } else if (b.type == Block::TableBlock) {
                if (sayfaBasi)
                    govde += QStringLiteral("<w:p><w:pPr><w:pageBreakBefore/><w:spacing w:before=\"0\" w:after=\"0\" w:line=\"20\" w:lineRule=\"exact\"/></w:pPr></w:p>");
                govde += tabloXml(b.table, solSinir, d);
                const bool sonrakiParagraf = bi + 1 < pg.blocks.size() && pg.blocks[bi + 1].type == Block::Paragraph;
                if (!sonrakiParagraf)
                    govde += QStringLiteral("<w:p><w:pPr><w:spacing w:before=\"0\" w:after=\"0\" w:line=\"40\" w:lineRule=\"exact\"/></w:pPr></w:p>");
            } else {
                double w = std::min(b.box.width(), icGenislik);
                double h = b.box.height() * (w / std::max(1.0, b.box.width()));
                Align hiza = Align::Left;
                const double merkez = b.box.center().x(), icMerkez = solSinir + icGenislik / 2;
                if (std::fabs(merkez - icMerkez) < 6 && b.box.width() < icGenislik - 12) hiza = Align::Center;
                else if (b.box.right() > solSinir + icGenislik - 6 && b.box.left() - solSinir > icGenislik * 0.25) hiza = Align::Right;
                double once = 0;
                if (bi > 0) once = std::max(0.0, b.box.top() - pg.blocks[bi - 1].box.bottom());
                QString ppr = QStringLiteral("<w:spacing w:before=\"%1\" w:after=\"0\"/>").arg(twip(std::min(once, 200.0)));
                if (sayfaBasi) ppr = QStringLiteral("<w:pageBreakBefore/>") + ppr;
                if (hiza == Align::Left && b.box.left() - solSinir > 6)
                    ppr += QStringLiteral("<w:ind w:left=\"%1\"/>").arg(twip(b.box.left() - solSinir));
                ppr += jc(hiza);
                govde += QStringLiteral("<w:p><w:pPr>%1</w:pPr>%2</w:p>").arg(ppr, resimXml(b.image, w, h, d));
            }
            ilkBlok = false;
        }
        if (pg.blocks.isEmpty() && pi > 0)
            govde += QStringLiteral("<w:p><w:pPr><w:pageBreakBefore/></w:pPr></w:p>");
        // sayfa boyutu değiştiyse bölüm sonu
        if (pi + 1 < r.pages.size()) {
            const Page &sonraki = r.pages[pi + 1];
            const bool degisti = std::fabs(sonraki.size.width() - pg.size.width()) > 2 || std::fabs(sonraki.size.height() - pg.size.height()) > 2;
            if (degisti) {
                govde += QStringLiteral("<w:p><w:pPr>%1</w:pPr></w:p>").arg(sectPr(pg, r, false, sectNo == 0));
                ++sectNo;
            }
        }
    }
    const Page &son = r.pages.isEmpty() ? Page() : r.pages.last();
    const QString sonSect = r.pages.isEmpty() ? QStringLiteral("<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr>") : sectPr(son, r, true, sectNo == 0);

    const QString nsW = QStringLiteral(
        "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
        "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\" "
        "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
        "xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"");
    const QString belge = QString::fromLatin1(XML_BASLIK) + QStringLiteral("<w:document %1><w:body>%2%3</w:body></w:document>").arg(nsW, govde, sonSect);

    ZipWriter z(path);
    QString turler = QStringLiteral(
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Default Extension=\"png\" ContentType=\"image/png\"/><Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/>");
    QString iliski = QStringLiteral(
        "<Relationship Id=\"rIdSt\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rIdNum\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/>");
    if (!r.header.isEmpty()) {
        z.ekle(QStringLiteral("word/header1.xml"), basAltXml(r.header, true, d));
        turler += QStringLiteral("<Override PartName=\"/word/header1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml\"/>");
        iliski += QStringLiteral("<Relationship Id=\"rIdHdr\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/header\" Target=\"header1.xml\"/>");
    }
    if (!r.footer.isEmpty()) {
        z.ekle(QStringLiteral("word/footer1.xml"), basAltXml(r.footer, false, d));
        turler += QStringLiteral("<Override PartName=\"/word/footer1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml\"/>");
        iliski += QStringLiteral("<Relationship Id=\"rIdFtr\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer\" Target=\"footer1.xml\"/>");
    }
    for (auto it = d.medya.begin(); it != d.medya.end(); ++it)
        z.ekle(QStringLiteral("word/media/") + it.key(), it.value().second, false);
    for (const auto &rl : d.iliskiler)
        iliski += QStringLiteral("<Relationship Id=\"%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"%2\"/>").arg(rl.first, rl.second);
    turler += QStringLiteral("<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/></Types>");
    z.ekle(QStringLiteral("[Content_Types].xml"), QString::fromLatin1(XML_BASLIK) + turler);
    z.ekle(QStringLiteral("_rels/.rels"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
        "</Relationships>"));
    z.ekle(QStringLiteral("docProps/core.xml"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
        "xmlns:dcterms=\"http://purl.org/dc/terms/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\"><dc:creator>PDF Atölyesi</dc:creator></cp:coreProperties>"));
    z.ekle(QStringLiteral("word/_rels/document.xml.rels"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">%1</Relationships>").arg(iliski));
    z.ekle(QStringLiteral("word/document.xml"), belge);
    z.ekle(QStringLiteral("word/styles.xml"), stillerXml(govdeYazi, r.bodySize, d.dil));
    z.ekle(QStringLiteral("word/numbering.xml"), numberingXml(d));
    z.kapat(path);
    if (p)
        p(int(r.pages.size()) * 2, int(r.pages.size()) * 2);
}


// ================================================================ EXCEL
namespace {

bool sayiCoz(const QString &ham, double &v, bool &yuzde)
{
    static const QRegularExpression trBin(QStringLiteral(R"(^-?\d{1,3}(\.\d{3})+(,\d+)?$)"));
    static const QRegularExpression enBin(QStringLiteral(R"(^-?\d{1,3}(,\d{3})+(\.\d+)?$)"));
    static const QRegularExpression duz(QStringLiteral(R"(^-?\d+([.,]\d+)?$)"));
    QString t = ham.trimmed();
    yuzde = false;
    if (t.endsWith(QLatin1Char('%'))) { yuzde = true; t.chop(1); t = t.trimmed(); }
    else if (t.startsWith(QLatin1Char('%'))) { yuzde = true; t.remove(0, 1); t = t.trimmed(); }
    if (t.startsWith(QLatin1Char('(')) && t.endsWith(QLatin1Char(')'))) t = QStringLiteral("-") + t.mid(1, t.size() - 2);
    t.replace(QChar(0x2212), QLatin1Char('-'));
    if (trBin.match(t).hasMatch()) { t.remove(QLatin1Char('.')); t.replace(QLatin1Char(','), QLatin1Char('.')); }
    else if (enBin.match(t).hasMatch()) t.remove(QLatin1Char(','));
    else if (duz.match(t).hasMatch()) t.replace(QLatin1Char(','), QLatin1Char('.'));
    else return false;
    if (t.size() > 1 && t.startsWith(QLatin1Char('0')) && t.at(1) != QLatin1Char('.')) return false;   // 0532 gibi kodlar
    bool ok = false;
    v = t.toDouble(&ok);
    if (ok && yuzde) v /= 100.0;
    return ok;
}

QString hucreAd(int sutun, int satir)
{
    QString ad;
    int sN = sutun + 1;
    while (sN > 0) {
        const int r = (sN - 1) % 26;
        ad.prepend(QChar(u'A' + r));
        sN = (sN - 1) / 26;
    }
    return ad + QString::number(satir + 1);
}

struct XHucre {
    QString metin;
    bool kalin = false;
    int hiza = 0;           // 0 genel, 1 sağ, 2 orta
    bool bos = true;
};

struct MantikTablo {
    QList<QList<XHucre>> satirlar;
    QList<QRect> birlesimler;       // (sütun, satır, genişlik, yükseklik)
    QVector<double> sutunGen;       // pt
    bool cizgili = true;
    int ilkSayfa = 0, sonSayfa = 0;
};

MantikTablo tabloDonustur(const Table &t, int sayfa)
{
    MantikTablo m;
    m.cizgili = t.ruled;
    m.ilkSayfa = m.sonSayfa = sayfa;
    const int R = t.rows(), Cn = t.cols();
    m.satirlar.resize(R);
    for (int r = 0; r < R; ++r)
        m.satirlar[r] = QList<XHucre>(Cn);
    for (const Cell &c : t.cells) {
        if (c.row >= R || c.col >= Cn) continue;
        XHucre &h = m.satirlar[c.row][c.col];
        h.metin = c.plain();
        h.bos = h.metin.trimmed().isEmpty();
        bool kalin = !c.paras.isEmpty();
        for (const Para &p : c.paras)
            for (const Run &r : p.runs)
                if (!r.bold) kalin = false;
        h.kalin = kalin && !h.bos;
        if (!c.paras.isEmpty()) {
            const Align a = c.paras.first().align;
            h.hiza = a == Align::Right ? 1 : a == Align::Center ? 2 : 0;
        }
        if (c.rowSpan > 1 || c.colSpan > 1)
            m.birlesimler.append(QRect(c.col, c.row, c.colSpan, c.rowSpan));
    }
    for (int c = 0; c < Cn; ++c)
        m.sutunGen.append(t.colEdges[c + 1] - t.colEdges[c]);
    return m;
}

struct StilKaydi {
    struct Anahtar {
        bool kalin, cizgi, sar;
        int hiza;
        int sayiBicimi;
        bool operator<(const Anahtar &o) const
        {
            return std::tie(kalin, cizgi, sar, hiza, sayiBicimi) < std::tie(o.kalin, o.cizgi, o.sar, o.hiza, o.sayiBicimi);
        }
    };
    QMap<Anahtar, int> harita;
    QList<Anahtar> liste;
    int al(bool kalin, bool cizgi, bool sar, int hiza, int sayiBicimi)
    {
        Anahtar a{kalin, cizgi, sar, hiza, sayiBicimi};
        auto it = harita.find(a);
        if (it != harita.end()) return it.value();
        const int id = int(liste.size()) + 1;      // 0 = varsayılan
        harita.insert(a, id);
        liste.append(a);
        return id;
    }
    QString xml() const
    {
        QString x = QString::fromLatin1(XML_BASLIK) + QStringLiteral("<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">");
        x += QStringLiteral("<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font><font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>");
        x += QStringLiteral("<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills>");
        x += QStringLiteral("<borders count=\"2\"><border><left/><right/><top/><bottom/><diagonal/></border>"
                            "<border><left style=\"thin\"><color auto=\"1\"/></left><right style=\"thin\"><color auto=\"1\"/></right>"
                            "<top style=\"thin\"><color auto=\"1\"/></top><bottom style=\"thin\"><color auto=\"1\"/></bottom><diagonal/></border></borders>");
        x += QStringLiteral("<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>");
        x += QStringLiteral("<cellXfs count=\"%1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>").arg(liste.size() + 1);
        for (const Anahtar &a : liste) {
            x += QStringLiteral("<xf numFmtId=\"%1\" fontId=\"%2\" fillId=\"0\" borderId=\"%3\" xfId=\"0\" applyNumberFormat=\"1\" applyFont=\"1\" applyBorder=\"1\" applyAlignment=\"1\">")
                     .arg(a.sayiBicimi).arg(a.kalin ? 1 : 0).arg(a.cizgi ? 1 : 0);
            x += QStringLiteral("<alignment vertical=\"top\"");
            if (a.hiza == 1) x += QStringLiteral(" horizontal=\"right\"");
            else if (a.hiza == 2) x += QStringLiteral(" horizontal=\"center\"");
            if (a.sar) x += QStringLiteral(" wrapText=\"1\"");
            x += QStringLiteral("/></xf>");
        }
        x += QStringLiteral("</cellXfs><cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>");
        return x;
    }
};

QString sayfaXml(const MantikTablo &t, StilKaydi &stil)
{
    QString veri;
    for (int r = 0; r < t.satirlar.size(); ++r) {
        veri += QStringLiteral("<row r=\"%1\">").arg(r + 1);
        for (int c = 0; c < t.satirlar[r].size(); ++c) {
            const XHucre &h = t.satirlar[r][c];
            if (h.bos && !t.cizgili) continue;
            double v = 0;
            bool yuzde = false;
            const bool sayi = !h.bos && sayiCoz(h.metin, v, yuzde);
            const bool sar = h.metin.contains(QLatin1Char('\n'));
            const int st = stil.al(h.kalin, t.cizgili, sar, sayi ? (h.hiza == 0 ? 1 : h.hiza) : h.hiza, sayi && yuzde ? 10 : 0);
            const QString ad = hucreAd(c, r);
            if (h.bos)
                veri += QStringLiteral("<c r=\"%1\" s=\"%2\"/>").arg(ad).arg(st);
            else if (sayi)
                veri += QStringLiteral("<c r=\"%1\" s=\"%2\"><v>%3</v></c>").arg(ad).arg(st).arg(v, 0, 'g', 15);
            else
                veri += QStringLiteral("<c r=\"%1\" s=\"%2\" t=\"inlineStr\"><is><t xml:space=\"preserve\">%3</t></is></c>").arg(ad).arg(st).arg(xesc(h.metin));
        }
        veri += QStringLiteral("</row>");
    }
    QString cols = QStringLiteral("<cols>");
    for (int c = 0; c < t.sutunGen.size(); ++c)
        cols += QStringLiteral("<col min=\"%1\" max=\"%1\" width=\"%2\" customWidth=\"1\"/>").arg(c + 1).arg(qBound(5.0, t.sutunGen[c] / 5.0 + 1.5, 70.0), 0, 'f', 1);
    cols += QStringLiteral("</cols>");
    QString birles;
    if (!t.birlesimler.isEmpty()) {
        birles = QStringLiteral("<mergeCells count=\"%1\">").arg(t.birlesimler.size());
        for (const QRect &b : t.birlesimler)
            birles += QStringLiteral("<mergeCell ref=\"%1:%2\"/>").arg(hucreAd(b.x(), b.y()), hucreAd(b.x() + b.width() - 1, b.y() + b.height() - 1));
        birles += QStringLiteral("</mergeCells>");
    }
    return QString::fromLatin1(XML_BASLIK) + QStringLiteral("<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">%1<sheetData>%2</sheetData>%3</worksheet>")
                                                   .arg(cols, veri, birles);
}

} // namespace

bool exportExcelTables(const Document &doc, const QString &path, const QList<int> &pages)
{
    Options opt;
    opt.headings = false;
    opt.lists = true;
    opt.images = false;
    opt.headersFooters = true;
    Result r = analyze(doc, pages, opt);
    QList<MantikTablo> tablolar;
    QList<QPair<int, QString>> metinler;     // (sayfa, paragraf) tablo dışı metin
    QVector<double> sonKenarlar;
    for (const Page &pg : r.pages)
        for (const Block &b : pg.blocks) {
            if (b.type == Block::Paragraph) {
                const QString t = b.para.plain().trimmed();
                if (!t.isEmpty()) metinler.append({pg.index + 1, t});
                continue;
            }
            if (b.type != Block::TableBlock || b.table.rows() == 0 || b.table.cols() == 0)
                continue;
            MantikTablo m = tabloDonustur(b.table, pg.index);
            // önceki sayfadaki tablonun devamı mı
            bool birlesti = false;
            if (!tablolar.isEmpty()) {
                MantikTablo &o = tablolar.last();
                if (pg.index > o.sonSayfa && pg.index - o.sonSayfa <= 1 && o.sutunGen.size() == m.sutunGen.size()) {
                    bool benzer = true;
                    for (int i = 0; i < m.sutunGen.size(); ++i)
                        if (std::fabs(o.sutunGen[i] - m.sutunGen[i]) > 14) benzer = false;
                    if (benzer) {
                        int bas = 0;
                        // yinelenen başlık satırını at
                        if (!o.satirlar.isEmpty() && !m.satirlar.isEmpty()) {
                            bool ayni = true;
                            for (int c = 0; c < m.sutunGen.size(); ++c)
                                if (o.satirlar.first()[c].metin != m.satirlar.first()[c].metin) ayni = false;
                            if (ayni) bas = 1;
                        }
                        const int ofset = int(o.satirlar.size()) - bas;
                        for (int i = bas; i < m.satirlar.size(); ++i)
                            o.satirlar.append(m.satirlar[i]);
                        for (QRect b2 : m.birlesimler) {
                            if (b2.y() < bas) continue;
                            b2.translate(0, ofset);
                            o.birlesimler.append(b2);
                        }
                        o.sonSayfa = pg.index;
                        birlesti = true;
                    }
                }
            }
            if (!birlesti)
                tablolar.append(m);
        }
    if (tablolar.isEmpty())
        return false;

    StilKaydi stil;
    ZipWriter z(path);
    QString turler = QStringLiteral(
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
    QString sayfalar, iliskiler;
    int n = 0;
    auto sayfaEkle = [&](const QString &ad, const QString &xml) {
        ++n;
        z.ekle(QStringLiteral("xl/worksheets/sheet%1.xml").arg(n), xml);
        turler += QStringLiteral("<Override PartName=\"/xl/worksheets/sheet%1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>").arg(n);
        sayfalar += QStringLiteral("<sheet name=\"%1\" sheetId=\"%2\" r:id=\"rId%2\"/>").arg(xesc(ad)).arg(n);
        iliskiler += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%1.xml\"/>").arg(n);
    };
    for (int i = 0; i < tablolar.size(); ++i) {
        const MantikTablo &t = tablolar[i];
        const QString ad = t.ilkSayfa == t.sonSayfa ? QStringLiteral("Tablo %1 (s.%2)").arg(i + 1).arg(t.ilkSayfa + 1)
                                                      : QStringLiteral("Tablo %1 (s.%2-%3)").arg(i + 1).arg(t.ilkSayfa + 1).arg(t.sonSayfa + 1);
        sayfaEkle(ad, sayfaXml(t, stil));
    }
    if (!metinler.isEmpty()) {
        MantikTablo m;
        m.cizgili = false;
        m.sutunGen = {40, 560};
        for (const auto &t : metinler) {
            XHucre a, b;
            a.metin = QString::number(t.first);
            a.bos = false;
            b.metin = t.second;
            b.bos = false;
            m.satirlar.append({a, b});
        }
        sayfaEkle(QStringLiteral("Tablo dışı metin"), sayfaXml(m, stil));
    }
    turler += QStringLiteral("</Types>");
    iliskiler += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>").arg(n + 1);
    z.ekle(QStringLiteral("[Content_Types].xml"), QString::fromLatin1(XML_BASLIK) + turler);
    z.ekle(QStringLiteral("_rels/.rels"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"));
    z.ekle(QStringLiteral("xl/workbook.xml"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>%1</sheets></workbook>").arg(sayfalar));
    z.ekle(QStringLiteral("xl/_rels/workbook.xml.rels"), QString::fromLatin1(XML_BASLIK) + QStringLiteral(
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">%1</Relationships>").arg(iliskiler));
    z.ekle(QStringLiteral("xl/styles.xml"), stil.xml());
    z.kapat(path);
    return true;
}

// ================================================================ POWERPOINT (düzenlenebilir slayt)
QByteArray slaytArkaPlani(const Document &doc, const Page &pg, int dpi)
{
    QImage img = doc.render(pg.index, dpi / 72.0, true);
    img = img.convertToFormat(QImage::Format_RGB32);
    const double k = dpi / 72.0;
    auto sil = [&](const QRectF &kutu) {
        const double dikeyPay = kutu.height() * 0.13;
        QRect r = QRectF(kutu.left() * k, (kutu.top() + dikeyPay) * k, kutu.width() * k, (kutu.height() - 2 * dikeyPay) * k).toAlignedRect();
        r = r.intersected(img.rect());
        if (r.isEmpty()) return;
        // çevre halkasından ortanca renk
        QVector<int> R, G, B;
        const int kalinlik = 3;
        const QRect dis = r.adjusted(-kalinlik, -kalinlik, kalinlik, kalinlik).intersected(img.rect());
        for (int y = dis.top(); y <= dis.bottom(); ++y) {
            const QRgb *satir = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = dis.left(); x <= dis.right(); ++x) {
                if (r.contains(x, y)) continue;
                R << qRed(satir[x]); G << qGreen(satir[x]); B << qBlue(satir[x]);
            }
        }
        if (R.isEmpty()) return;
        auto ortanca = [](QVector<int> &v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
        const QRgb renk = qRgb(ortanca(R), ortanca(G), ortanca(B));
        for (int y = r.top(); y <= r.bottom(); ++y) {
            QRgb *satir = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = r.left(); x <= r.right(); ++x)
                satir[x] = renk;
        }
    };
    for (const Block &b : pg.blocks) {
        if (b.type == Block::Paragraph) {
            for (const QRectF &l : b.para.lineBoxes) sil(l);
        } else if (b.type == Block::TableBlock) {
            for (const Cell &c : b.table.cells)
                for (const Para &p : c.paras)
                    for (const QRectF &l : p.lineBoxes) sil(l);
        }
    }
    QByteArray jpeg;
    QBuffer buf(&jpeg);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "JPEG", 90);
    return jpeg;
}

namespace {
QString slaytParagraf(const Para &p, double olcek, bool tabloHucresi)
{
    QString ppr = QStringLiteral("<a:pPr algn=\"%1\"").arg(p.align == Align::Center ? QStringLiteral("ctr") : p.align == Align::Right ? QStringLiteral("r") : p.align == Align::Justify ? QStringLiteral("just") : QStringLiteral("l"));
    const bool liste = p.list != ListKind::None && !tabloHucresi;
    if (liste)
        ppr += QStringLiteral(" marL=\"%1\" indent=\"-%2\"").arg(emu(18 * olcek) + emu(p.listLevel * 18 * olcek)).arg(emu(18 * olcek));
    ppr += QStringLiteral(">");
    if (p.lineMultiple != 1.0)
        ppr += QStringLiteral("<a:lnSpc><a:spcPct val=\"%1\"/></a:lnSpc>").arg(int(std::lround(p.lineMultiple * 100000)));
    if (liste) {
        if (p.list == ListKind::Bullet)
            ppr += QStringLiteral("<a:buFont typeface=\"Arial\"/><a:buChar char=\"•\"/>");
        else
            ppr += QStringLiteral("<a:buFont typeface=\"+mj-lt\"/><a:buAutoNum type=\"%1\" startAt=\"%2\"/>")
                       .arg(p.numFmt == QLatin1String("lowerLetter") ? QStringLiteral("alphaLcParenR") : QStringLiteral("arabicPeriod")).arg(std::max(1, p.listStart));
    } else {
        ppr += QStringLiteral("<a:buNone/>");
    }
    ppr += QStringLiteral("</a:pPr>");
    QString runs;
    for (const Run &r : p.runs) {
        if (r.text.isEmpty()) continue;
        runs += QStringLiteral("<a:r><a:rPr lang=\"tr-TR\" sz=\"%1\" b=\"%2\" i=\"%3\" dirty=\"0\"><a:solidFill><a:srgbClr val=\"%4\"/></a:solidFill><a:latin typeface=\"%5\"/><a:cs typeface=\"%5\"/></a:rPr><a:t>%6</a:t></a:r>")
                    .arg(std::max(100, int(std::lround(r.size * olcek * 100)))).arg(r.bold ? 1 : 0).arg(r.italic ? 1 : 0).arg(renkHex(r.color), xesc(r.font), xesc(r.text));
    }
    if (runs.isEmpty())
        runs = QStringLiteral("<a:endParaRPr lang=\"tr-TR\"/>");
    return QStringLiteral("<a:p>%1%2</a:p>").arg(ppr, runs);
}
} // namespace

QString slaytSekilleri(const Page &pg, double olcek, double ofsX, double ofsY, int baslangicId)
{
    QString x;
    int id = baslangicId;
    auto konum = [&](const QRectF &r) {
        return QStringLiteral("<a:off x=\"%1\" y=\"%2\"/><a:ext cx=\"%3\" cy=\"%4\"/>").arg(qint64(ofsX + r.left() * 12700 * olcek)).arg(qint64(ofsY + r.top() * 12700 * olcek))
            .arg(qint64(r.width() * 12700 * olcek)).arg(qint64(r.height() * 12700 * olcek));
    };
    for (const Block &b : pg.blocks) {
        if (b.type == Block::Paragraph) {
            if (b.para.runs.isEmpty()) continue;
            QRectF k = b.para.box;
            const double ek = std::max(4.0, k.width() * 0.06);
            if (b.para.align == Align::Center) k.adjust(-ek / 2, 0, ek / 2, 0);
            else if (b.para.align == Align::Right) k.adjust(-ek, 0, 0, 0);
            else k.adjust(0, 0, ek, 0);
            k.adjust(0, 0, 0, k.height() * 0.1);
            x += QStringLiteral("<p:sp><p:nvSpPr><p:cNvPr id=\"%1\" name=\"Metin %1\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr>"
                                "<p:spPr><a:xfrm>%2</a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr>"
                                "<p:txBody><a:bodyPr wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" rtlCol=\"0\" anchor=\"t\"><a:noAutofit/></a:bodyPr><a:lstStyle/>%3</p:txBody></p:sp>")
                     .arg(id++).arg(konum(k), slaytParagraf(b.para, olcek, false));
        } else if (b.type == Block::TableBlock) {
            const Table &t = b.table;
            if (t.rows() == 0 || t.cols() == 0) continue;
            QString tbl = QStringLiteral("<a:tbl><a:tblPr/><a:tblGrid>");
            for (int c = 0; c < t.cols(); ++c)
                tbl += QStringLiteral("<a:gridCol w=\"%1\"/>").arg(qint64((t.colEdges[c + 1] - t.colEdges[c]) * 12700 * olcek));
            tbl += QStringLiteral("</a:tblGrid>");
            QVector<QVector<const Cell *>> basla(t.rows(), QVector<const Cell *>(t.cols(), nullptr));
            QVector<QVector<const Cell *>> kapsa(t.rows(), QVector<const Cell *>(t.cols(), nullptr));
            for (const Cell &c : t.cells) {
                if (c.row >= t.rows() || c.col >= t.cols()) continue;
                basla[c.row][c.col] = &c;
                for (int a = c.row; a < std::min(t.rows(), c.row + c.rowSpan); ++a)
                    for (int bb = c.col; bb < std::min(t.cols(), c.col + c.colSpan); ++bb)
                        kapsa[a][bb] = &c;
            }
            const QString cizgiYok = QStringLiteral("<a:lnL w=\"0\"><a:noFill/></a:lnL><a:lnR w=\"0\"><a:noFill/></a:lnR><a:lnT w=\"0\"><a:noFill/></a:lnT><a:lnB w=\"0\"><a:noFill/></a:lnB><a:noFill/>");
            for (int r = 0; r < t.rows(); ++r) {
                tbl += QStringLiteral("<a:tr h=\"%1\">").arg(qint64((t.rowEdges[r + 1] - t.rowEdges[r]) * 12700 * olcek));
                for (int c = 0; c < t.cols(); ++c) {
                    const Cell *bas = basla[r][c], *kap = kapsa[r][c];
                    if (bas) {
                        QString attr;
                        if (bas->colSpan > 1) attr += QStringLiteral(" gridSpan=\"%1\"").arg(bas->colSpan);
                        if (bas->rowSpan > 1) attr += QStringLiteral(" rowSpan=\"%1\"").arg(bas->rowSpan);
                        QString paras;
                        for (const Para &p : bas->paras) paras += slaytParagraf(p, olcek, true);
                        if (paras.isEmpty()) paras = QStringLiteral("<a:p><a:endParaRPr lang=\"tr-TR\"/></a:p>");
                        tbl += QStringLiteral("<a:tc%1><a:txBody><a:bodyPr/><a:lstStyle/>%2</a:txBody><a:tcPr marL=\"%3\" marR=\"%3\" marT=\"0\" marB=\"0\">%4</a:tcPr></a:tc>")
                                   .arg(attr, paras).arg(emu(3 * olcek)).arg(cizgiYok);
                    } else if (kap) {
                        const bool yatayDevam = kap->row == r;
                        tbl += QStringLiteral("<a:tc %1=\"1\"><a:txBody><a:bodyPr/><a:lstStyle/><a:p><a:endParaRPr lang=\"tr-TR\"/></a:p></a:txBody><a:tcPr/></a:tc>")
                                   .arg(yatayDevam ? QStringLiteral("hMerge") : QStringLiteral("vMerge"));
                    } else {
                        tbl += QStringLiteral("<a:tc><a:txBody><a:bodyPr/><a:lstStyle/><a:p><a:endParaRPr lang=\"tr-TR\"/></a:p></a:txBody><a:tcPr>%1</a:tcPr></a:tc>").arg(cizgiYok);
                    }
                }
                tbl += QStringLiteral("</a:tr>");
            }
            tbl += QStringLiteral("</a:tbl>");
            x += QStringLiteral("<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"%1\" name=\"Tablo %1\"/><p:cNvGraphicFramePr><a:graphicFrameLocks noGrp=\"1\"/></p:cNvGraphicFramePr><p:nvPr/></p:nvGraphicFramePr>"
                                "<p:xfrm>%2</p:xfrm><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\">%3</a:graphicData></a:graphic></p:graphicFrame>")
                     .arg(id++).arg(konum(t.box), tbl);
        }
    }
    return x;
}

} // namespace pa::convert

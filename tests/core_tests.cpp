// Çekirdek (MuPDF sarmalayıcı) testleri. Arayüz gerektirmez.
// Kullanım: core_tests [fixtures-klasörü]
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

#include "core/Document.h"
#include "core/PageOps.h"
#include "core/Annotations.h"
#include "core/PageMarks.h"
#include "core/Editing.h"
#include "core/Forms.h"
#include "core/Signatures.h"
#include "core/Convert.h"

using namespace pa;

static int g_hata = 0;
#define KONTROL(kosul)                                                                          \
    do {                                                                                        \
        if (!(kosul)) {                                                                         \
            std::fprintf(stderr, "BAŞARISIZ %s:%d  %s\n", __FILE__, __LINE__, #kosul);          \
            ++g_hata;                                                                           \
        }                                                                                       \
    } while (0)

int main(int argc, char **argv)
{
    QString fix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(FIXTURE_DIR);
    QTemporaryDir tmp; if (qEnvironmentVariableIsSet("TEST_SAKLA")) tmp.setAutoRemove(false); std::fprintf(stderr, "tmp=%s\n", qPrintable(tmp.path()));
    try {
        // ---- açma, metin, arama ----
        Document d;
        d.open(fix + "/ornek.pdf");
        KONTROL(!d.needsPassword());
        KONTROL(d.pageCount() == 3);
        KONTROL(d.pageText(0).contains(QStringLiteral("ğüşıöç")));
        KONTROL(d.search(1, QStringLiteral("İstanbul")).size() == 1);
        KONTROL(d.searchAll(QStringLiteral("paragraf")).size() == 3);
        QRectF bas = d.search(0, QStringLiteral("Başlık")).value(0);
        KONTROL(d.textInRect(0, bas.adjusted(-2, -2, 2, 2)).startsWith(QStringLiteral("Başlık")));
        QImage img = d.render(0, 1.0);
        KONTROL(img.width() == 595 || img.width() == 596);

        // ---- yer imleri ----
        auto ol = d.outline();
        KONTROL(ol.size() == 3 && ol[1].level == 2 && ol[1].page == 1);
        d.setOutline({{1, QStringLiteral("Bölüm ğ"), 0}, {2, QStringLiteral("Alt"), 2}, {3, QStringLiteral("Derin"), 1}});
        ol = d.outline();
        KONTROL(ol.size() == 3 && ol[0].title == QStringLiteral("Bölüm ğ") && ol[2].level == 3);

        // ---- sayfa işlemleri ve geri al ----
        pages::rotate(d, {0, 2}, 90);
        KONTROL(d.pageRotation(0) == 90 && d.pageRotation(1) == 0);
        KONTROL(d.pageSize(0).width() > d.pageSize(0).height());
        KONTROL(d.undoName() == QStringLiteral("Sayfa döndür"));
        d.undo();
        KONTROL(d.pageRotation(0) == 0);
        d.redo();
        KONTROL(d.pageRotation(0) == 90);
        d.undo();

        pages::insertBlank(d, 1, QSizeF(300, 300));
        KONTROL(d.pageCount() == 4 && qRound(d.pageSize(1).width()) == 300);
        pages::move(d, {1}, 4);
        KONTROL(qRound(d.pageSize(3).width()) == 300);
        pages::remove(d, {3});
        KONTROL(d.pageCount() == 3);
        pages::duplicate(d, {0});
        KONTROL(d.pageCount() == 4 && d.pageText(1).contains(QStringLiteral("Başlık 1")));
        pages::reverse(d);
        KONTROL(d.pageText(0).contains(QStringLiteral("Başlık 3")));
        int eklenen = pages::insertFromFile(d, fix + "/ornek.pdf", -1);
        KONTROL(eklenen == 3 && d.pageCount() == 7);
        for (int i = 0; i < 6; ++i)
            d.undo();
        KONTROL(d.pageCount() == 3 && d.pageText(0).contains(QStringLiteral("Başlık 1")));

        bool hata = false;
        try { pages::remove(d, {0, 1, 2}); } catch (const MuError &) { hata = true; }
        KONTROL(hata);
        KONTROL(pages::parseRanges(QStringLiteral("1-2, 3"), 3) == (QList<int>{0, 1, 2}));
        KONTROL(pages::parseRanges(QStringLiteral("çift"), 5) == (QList<int>{1, 3}));

        // ---- meta veri, kayıt, şifreleme ----
        d.edit("Meta", [&] { d.setMetadata(FZ_META_INFO_TITLE, QStringLiteral("Başlık ğş")); });
        QString yol = tmp.filePath("kayit.pdf");
        d.save(yol);
        KONTROL(!d.modified());
        Document d2;
        d2.open(yol);
        KONTROL(d2.metadata(FZ_META_INFO_TITLE) == QStringLiteral("Başlık ğş"));

        SaveOptions so;
        so.encrypt = SaveOptions::Encrypt::Aes256;
        so.userPassword = QStringLiteral("gizli");
        d.save(tmp.filePath("sifreli.pdf"), so);
        Document d3;
        d3.open(tmp.filePath("sifreli.pdf"));
        KONTROL(d3.needsPassword());
        KONTROL(!d3.authenticate(QStringLiteral("yanlis")));
        KONTROL(d3.authenticate(QStringLiteral("gizli")) && d3.pageCount() == 3);

        Document d4;
        d4.open(fix + "/sifreli.pdf");
        KONTROL(d4.needsPassword() && d4.authenticate(QStringLiteral("1234")));
        pages::rotate(d4, {0}, 90);
        d4.save(tmp.filePath("sifreli2.pdf")); // şifreleme korunur
        Document d5;
        d5.open(tmp.filePath("sifreli2.pdf"));
        KONTROL(d5.needsPassword() && d5.authenticate(QStringLiteral("1234")));
        KONTROL(d5.pageCount() == 3 && d5.pageRotation(0) == 90);

        // değiştirilmemiş belgeyi doğrudan şifreli kaydet + art arda farklı kayıtlar
        Document d7;
        d7.open(fix + "/ornek.pdf");
        d7.save(tmp.filePath("a1.pdf"), so);
        d7.save(tmp.filePath("a2.pdf"));
        d7.save(tmp.filePath("a3.pdf"), so);
        for (const char *ad : {"a1.pdf", "a2.pdf", "a3.pdf"}) {
            Document k;
            k.open(tmp.filePath(QString::fromLatin1(ad)));
            if (k.needsPassword())
                k.authenticate(QStringLiteral("gizli"));
            KONTROL(k.pageCount() == 3);
        }
        // kayıttan sonra geri al hâlâ çalışmalı ve kayıt adımı görünmemeli
        pages::rotate(d7, {1}, 180);
        d7.save(tmp.filePath("a4.pdf"));
        KONTROL(d7.undoName() == QStringLiteral("Sayfa döndür"));
        d7.undo();
        KONTROL(d7.pageRotation(1) == 0 && !d7.canUndo());

        pages::extract(d, {0, 2}, tmp.filePath("parca.pdf"));
        Document d6;
        d6.open(tmp.filePath("parca.pdf"));
        KONTROL(d6.pageCount() == 2 && d6.pageText(1).contains(QStringLiteral("Başlık 3")));


        // ---- akış metin seçimi ----
        {
            Document a;
            a.open(fix + "/ornek.pdf");
            QRectF b = a.search(0, QStringLiteral("Başlık")).value(0);
            QPointF p1(b.left() + 1, b.center().y()), p2(b.right() - 1, b.center().y());
            KONTROL(!a.selectionQuads(0, p1, p2).isEmpty());
            KONTROL(a.selectionText(0, p1, p2).startsWith(QStringLiteral("Başlı")));
        }

        // ---- açıklamalar ----
        {
            Document a;
            a.open(fix + "/ornek.pdf");
            AnnotStyle st;
            st.author = QStringLiteral("Test Yazarı");
            QRectF b = a.search(0, QStringLiteral("Başlık")).value(0);
            int vurgu = annots::addTextMarkup(a, 0, "Highlight", a.selectionQuads(0, b.topLeft() + QPointF(1, 3), b.bottomRight() - QPointF(1, 3)), st, QStringLiteral("önemli"));
            KONTROL(vurgu > 0);
            int notId = annots::addNote(a, 0, QPointF(400, 100), QStringLiteral("Yapışkan not ğüşı"), st);
            st.fontSize = 14;
            int daktilo = annots::addFreeText(a, 0, QRectF(60, 300, 260, 40), QStringLiteral("Şişli ğüı İĞ"), st, false);
            QPointF uc(50, 500);
            int cagri = annots::addFreeText(a, 0, QRectF(200, 470, 160, 50), QStringLiteral("Çağrı metni"), st, true, &uc);
            int kutu = annots::addShape(a, 0, false, QRectF(100, 600, 120, 80), st);
            int elips = annots::addShape(a, 0, true, QRectF(250, 600, 120, 80), st, true);
            int ok = annots::addLine(a, 1, QPointF(50, 50), QPointF(200, 120), st, true);
            MeasureScale olcek;
            olcek.paper = 1; olcek.paperUnit = QStringLiteral("cm"); olcek.real = 2; olcek.realUnit = QStringLiteral("m");
            KONTROL(olcek.lengthText(72.0 / 2.54) == QStringLiteral("2,00 m"));
            int mesafe = annots::addLine(a, 1, QPointF(50, 200), QPointF(250, 200), st, false, olcek.lengthText(200), true);
            int cokgen = annots::addPolygon(a, 1, {QPointF(300, 300), QPointF(400, 300), QPointF(350, 380)}, true, st);
            int kalem = annots::addInk(a, 1, {{QPointF(60, 400), QPointF(80, 420), QPointF(120, 410)}, {QPointF(60, 450), QPointF(150, 450)}}, st);
            QImage damga(300, 100, QImage::Format_ARGB32);
            damga.fill(QColor(200, 0, 0, 255));
            for (int y = 0; y < damga.height(); ++y)       // sol yarı saydam
                for (int x = 0; x < damga.width() / 2; ++x)
                    damga.setPixelColor(x, y, QColor(0, 0, 0, 0));
            int dmg = annots::addStamp(a, 2, QRectF(100, 100, 150, 50), damga, QStringLiteral("ONAYLANDI"), st);
            int deg = annots::addReplace(a, 0, {b}, QStringLiteral("Yeni başlık"), st);
            QFile ek(tmp.filePath("ek.txt"));
            ek.open(QIODevice::WriteOnly);
            ek.write("ek dosya içeriği");
            ek.close();
            int ekId = annots::addFileAttachment(a, 2, QPointF(300, 300), tmp.filePath("ek.txt"), st);
            for (int id : {notId, daktilo, cagri, kutu, elips, ok, mesafe, cokgen, kalem, dmg, deg, ekId})
                KONTROL(id > 0);

            QList<AnnotInfo> hepsi = annots::listAll(a);
            KONTROL(hepsi.size() == 14);   // değiştir = üstü çizili + düzeltme işareti
            AnnotInfo bi;
            KONTROL(annots::find(a, 0, notId, bi) && bi.contents == QStringLiteral("Yapışkan not ğüşı") && bi.author == QStringLiteral("Test Yazarı"));
            KONTROL(annots::find(a, 0, daktilo, bi) && bi.intent == QStringLiteral("FreeTextTypeWriter") && qRound(bi.fontSize) == 14);
            KONTROL(annotTypeName(bi.subtype, bi.intent) == QStringLiteral("Daktilo"));
            KONTROL(annots::find(a, 1, mesafe, bi) && bi.contents == QStringLiteral("14,11 m"));
            KONTROL(annots::hitTest(a, 0, QPointF(160, 640)) == kutu);
            KONTROL(annots::hitTest(a, 1, QPointF(125, 85)) == ok);
            KONTROL(annots::hitTest(a, 1, QPointF(300, 30)) == 0);
            KONTROL(annots::hitTestPath(a, 1, {QPointF(0, 0), QPointF(100, 450)}).contains(kalem));

            // taşı ve boyutlandır
            annots::find(a, 0, kutu, bi);
            QRectF eski = bi.rect;
            annots::transform(a, 0, kutu, eski, eski.translated(50, 20));
            annots::find(a, 0, kutu, bi);
            KONTROL(qAbs(bi.rect.left() - eski.left() - 50) < 1 && qAbs(bi.rect.top() - eski.top() - 20) < 1);
            annots::find(a, 1, kalem, bi);
            eski = bi.rect;
            annots::transform(a, 1, kalem, eski, QRectF(eski.topLeft(), eski.size() * 2));
            annots::find(a, 1, kalem, bi);
            KONTROL(bi.rect.width() > eski.width() * 1.7);
            a.undo();
            annots::find(a, 1, kalem, bi);
            KONTROL(qAbs(bi.rect.width() - eski.width()) < 1);

            // özellikler
            annots::find(a, 0, kutu, bi);
            bi.contents = QStringLiteral("güncellendi");
            bi.color = QColor(0, 0, 255);
            bi.opacity = 0.5;
            annots::setProperties(a, 0, kutu, bi);
            annots::find(a, 0, kutu, bi);
            KONTROL(bi.contents == QStringLiteral("güncellendi") && bi.color.blue() > 250 && qAbs(bi.opacity - 0.5) < 0.01);

            // dosya eki
            QString ekAdi;
            KONTROL(annots::attachmentData(a, 2, ekId, &ekAdi) == QByteArray("ek dosya içeriği") && ekAdi == QStringLiteral("ek.txt"));

            // bağlantılar
            annots::addLink(a, 0, QRectF(60, 700, 100, 20), QStringLiteral("#page=3"));
            annots::addLink(a, 0, QRectF(60, 730, 100, 20), QStringLiteral("https://example.com"));
            LinkInfo li;
            KONTROL(a.linkAt(0, QPointF(80, 710), li) && li.page == 2);
            KONTROL(a.linkAt(0, QPointF(80, 740), li) && li.uri == QStringLiteral("https://example.com"));
            KONTROL(annots::removeWebLinks(a) == 1);
            KONTROL(annots::removeLinkAt(a, 0, QPointF(80, 710)));
            KONTROL(a.links(0).isEmpty());

            // kaydet ve yeniden aç: kimlikler korunmalı
            a.save(tmp.filePath("yorumlu.pdf"));
            Document r;
            r.open(tmp.filePath("yorumlu.pdf"));
            KONTROL(annots::listAll(r).size() == 14);
            KONTROL(annots::find(r, 0, notId, bi) && bi.contents == QStringLiteral("Yapışkan not ğüşı"));

            // XFDF gidiş-dönüş
            QByteArray xfdf = annots::exportXfdf(r, QStringLiteral("yorumlu.pdf"));
            KONTROL(xfdf.contains("<highlight") && xfdf.contains("<ink") && xfdf.contains("Şişli"));
            KONTROL(annots::removeAll(r) == 14);
            KONTROL(annots::listAll(r).isEmpty());
            int iceri = annots::importXfdf(r, xfdf);
            KONTROL(iceri == 13);    // dosya eki XFDF'e aktarılmaz
            QList<AnnotInfo> geri = annots::listAll(r);
            int vurguSay = 0;
            for (const AnnotInfo &g : geri)
                if (g.subtype == QLatin1String("Highlight") && g.contents == QStringLiteral("önemli"))
                    ++vurguSay;
            KONTROL(vurguSay == 1);
            KONTROL(xfdf.contains("<imagedata>") && xfdf.contains("caption=\"yes\""));
            QImage damgaSonra = r.render(2, 1.0, true, false, QRectF(100, 100, 150, 50));
            KONTROL(damgaSonra.pixelColor(110, 25).red() > 150 && damgaSonra.pixelColor(110, 25).green() < 100);
            KONTROL(damgaSonra.pixelColor(30, 25).green() > 230);   // saydam kısım beyaz sayfa olarak görünür

            // düzleştir: açıklamalar sayfa içeriğine işlenir
            annots::flatten(r);
            KONTROL(annots::listAll(r).isEmpty());
            // Türkçe karakterler görünüm akışına doğru yazılmış olmalı
            KONTROL(r.pageText(0).contains(QStringLiteral("Şişli ğüı İĞ")));
            r.undo();
            KONTROL(annots::listAll(r).size() == 13);
            (void)vurgu;
        }


        // ---- sayfa işaretleri ----
        {
            Document m;
            m.open(fix + "/ornek.pdf");
            marks::TextWatermark w;
            w.text = QStringLiteral("GİZLİ ğüşıöç");
            marks::addTextWatermark(m, {0, 1}, w);
            KONTROL(m.pageText(0).contains(QStringLiteral("GİZLİ ğüşıöç")));
            KONTROL(!m.pageText(2).contains(QStringLiteral("GİZLİ")));
            KONTROL(marks::countMarks(m, marks::Kind::Watermark) == 2);
            marks::HeaderFooter h;
            h.bottomCenter = QStringLiteral("Sayfa <<sayfa>> / <<toplam>>");
            h.topLeft = QStringLiteral("Şirket Raporu");
            marks::addHeaderFooter(m, {0, 1, 2}, h);
            KONTROL(m.pageText(1).contains(QStringLiteral("Sayfa 2 / 3")) && m.pageText(2).contains(QStringLiteral("Şirket Raporu")));
            marks::Bates b;
            b.prefix = QStringLiteral("DAVA-");
            b.start = 7;
            marks::addBates(m, {0, 1, 2}, b);
            KONTROL(m.pageText(2).contains(QStringLiteral("DAVA-000009")));
            marks::addPageNumbers(m, {0, 1, 2}, QStringLiteral("- <<sayfa>> -"), marks::Bates::BottomCenter, 9, 1);
            KONTROL(m.pageText(1).contains(QStringLiteral("- 2 -")));
            marks::addBackground(m, {2}, QColor(255, 255, 0));
            QImage arka = m.render(2, 0.5);
            KONTROL(arka.pixelColor(5, arka.height() / 2).blue() < 40 && arka.pixelColor(5, arka.height() / 2).red() > 240);
            KONTROL(m.pageText(2).contains(QStringLiteral("Başlık 3")));   // arkaplan içeriği örtmez
            QImage resim(100, 50, QImage::Format_RGB32);
            resim.fill(QColor(0, 0, 255));
            marks::insertImage(m, 0, QRectF(400, 600, 100, 50), resim);
            QImage r0 = m.render(0, 1.0);
            KONTROL(r0.pixelColor(450, 625).blue() > 200 && r0.pixelColor(450, 625).red() < 50);
            marks::insertText(m, 2, QRectF(60, 400, 300, 40), QStringLiteral("Eklenen satır İĞÜ"), 14, Qt::darkBlue);
            KONTROL(m.pageText(2).contains(QStringLiteral("Eklenen satır İĞÜ")));
            KONTROL(marks::removeMarks(m, marks::Kind::Watermark) == 2);
            KONTROL(!m.pageText(0).contains(QStringLiteral("GİZLİ")));
            m.undo();
            KONTROL(m.pageText(0).contains(QStringLiteral("GİZLİ")));
            // döndürülmüş sayfada filigran
            pages::rotate(m, {1}, 90);
            marks::TextWatermark w2;
            w2.text = QStringLiteral("DÖNÜK");
            w2.rotation = 0;
            marks::addTextWatermark(m, {1}, w2);
            QRectF yer = m.search(1, QStringLiteral("DÖNÜK")).value(0);
            const QSizeF ds = m.pageSize(1);
            KONTROL(yer.width() > yer.height() && qAbs(yer.center().x() - ds.width() / 2) < 20 && qAbs(yer.center().y() - ds.height() / 2) < 20);
            m.save(tmp.filePath("isaretli.pdf"));
            Document m2;
            m2.open(tmp.filePath("isaretli.pdf"));
            KONTROL(m2.pageText(1).contains(QStringLiteral("Sayfa 2 / 3")));
        }

        // ---- sayfa geometrisi ----
        {
            Document g;
            g.open(fix + "/ornek.pdf");
            const QSizeF ilk = g.pageSize(0);
            marks::cropMargins(g, {0}, QMarginsF(50, 40, 50, 40));
            KONTROL(qAbs(g.pageSize(0).width() - (ilk.width() - 100)) < 1 && qAbs(g.pageSize(0).height() - (ilk.height() - 80)) < 1);
            KONTROL(g.pageText(0).contains(QStringLiteral("Başlık 1")));
            marks::resetCrop(g, {0});
            KONTROL(qAbs(g.pageSize(0).width() - ilk.width()) < 1);
            marks::autoCrop(g, {1}, 10);
            KONTROL(g.pageSize(1).width() < ilk.width() - 50 && g.pageSize(1).height() < ilk.height() - 200);
            annots::addShape(g, 2, false, QRectF(100, 100, 50, 50), AnnotStyle());
            marks::resizePages(g, {2}, QSizeF(419.53, 595.28));   // A5
            KONTROL(qAbs(g.pageSize(2).width() - 419.53) < 1 && qAbs(g.pageSize(2).height() - 595.28) < 1);
            KONTROL(g.pageText(2).contains(QStringLiteral("Başlık 3")));
            AnnotInfo ai = annots::list(g, 2).value(0);
            KONTROL(ai.rect.width() < 45 && ai.rect.width() > 30);   // açıklama da ölçeklendi
            marks::addMargins(g, {0}, QMarginsF(20, 20, 20, 20));
            KONTROL(qAbs(g.pageSize(0).width() - (ilk.width() + 40)) < 1);
            QRectF bas0 = g.search(0, QStringLiteral("Başlık")).value(0);
            KONTROL(bas0.left() > 20);   // içerik kaydı: yeni kenar sol tarafa eklendi
            pages::duplicate(g, {0});
            auto yin = marks::findDuplicatePages(g);
            KONTROL(yin.size() == 1 && yin[0] == QList<int>({0, 1}));
            g.save(tmp.filePath("geometri.pdf"));
            pages::replace(g, {1}, fix + "/ornek.pdf", 2);
            KONTROL(g.pageCount() == 4 && g.pageText(1).contains(QStringLiteral("Başlık 3")));
            QStringList parcalar = pages::split(g, 2, QString(), tmp.path(), QStringLiteral("parca"));
            KONTROL(parcalar.size() == 2);
            Document p2;
            p2.open(parcalar.value(1));
            KONTROL(p2.pageCount() == 2);
            parcalar = pages::split(g, 0, QStringLiteral("1;2-4"), tmp.path(), QStringLiteral("aralik"));
            Document p3;
            p3.open(parcalar.value(1));
            KONTROL(parcalar.size() == 2 && p3.pageCount() == 3);
        }


        // ---- karartma, temizleme, metin düzenleme ----
        {
            Document e;
            e.open(fix + "/ornek.pdf");
            e.setMetadata(FZ_META_INFO_AUTHOR, QStringLiteral("Gizli Yazar"));
            KONTROL(edit::markSearch(e, QStringLiteral("İstanbul"), false) == 3);
            KONTROL(edit::pendingRedactions(e) == 3);
            KONTROL(e.pageText(0).contains(QStringLiteral("İstanbul")));    // henüz uygulanmadı
            KONTROL(edit::cancelRedactions(e) == 3 && edit::pendingRedactions(e) == 0);
            edit::markSearch(e, QStringLiteral("İstanbul"), false, {0});
            edit::markRedactions(e, 1, {e.search(1, QStringLiteral("paragraf")).value(0)});
            KONTROL(edit::applyRedactions(e) == 2);
            KONTROL(!e.pageText(0).contains(QStringLiteral("İstanbul")) && e.pageText(0).contains(QStringLiteral("şirket")));
            KONTROL(!e.pageText(1).contains(QStringLiteral("paragraf")) && e.pageText(1).contains(QStringLiteral("İstanbul")));
            KONTROL(edit::pendingRedactions(e) == 0);
            QImage kara = e.render(1, 1.0);
            QRectF kr = e.search(1, QStringLiteral("örnek")).value(0);
            KONTROL(!kr.isEmpty());
            // düzenli ifade kalıpları
            const auto kaliplar = edit::redactionPatterns();
            KONTROL(kaliplar.size() >= 5 && QRegularExpression(kaliplar[2].second).match(QStringLiteral("a@b.com")).hasMatch());
            // temizleme
            QStringList yapilan = edit::sanitize(e, edit::SanitizeOptions());
            KONTROL(!yapilan.isEmpty() && e.metadata(FZ_META_INFO_AUTHOR).isEmpty());

            // metin düzenleme
            Document t;
            t.open(fix + "/ornek.pdf");
            QRectF bas = t.search(0, QStringLiteral("Başlık")).value(0);
            edit::TextBlock blok = edit::textBlockAt(t, 0, bas.center(), false);
            KONTROL(blok.valid() && blok.text.startsWith(QStringLiteral("Başlık 1")) && blok.fontSize > 15);
            edit::TextBlock yeni = blok;
            yeni.text = QStringLiteral("Yeni Başlık ĞÜŞ");
            edit::replaceTextBlock(t, blok, yeni);
            KONTROL(t.pageText(0).contains(QStringLiteral("Yeni Başlık ĞÜŞ")) && !t.pageText(0).contains(QStringLiteral("Başlık 1")));
            KONTROL(t.pageText(0).contains(QStringLiteral("örnek paragraf")));     // diğer metin duruyor
            edit::TextBlock yeniBlok = edit::textBlockAt(t, 0, t.search(0, QStringLiteral("Yeni")).value(0).center(), false);
            KONTROL(qAbs(yeniBlok.baseline - blok.baseline) < 1 && qAbs(yeniBlok.fontSize - blok.fontSize) < 0.6 &&
                    yeniBlok.text.startsWith(QStringLiteral("Yeni Başlık ĞÜŞ")));
            t.undo();
            KONTROL(t.pageText(0).contains(QStringLiteral("Başlık 1")));
            edit::TextBlock par = edit::textBlockAt(t, 0, t.search(0, QStringLiteral("paragraf")).value(0).center(), true);
            KONTROL(par.text.contains(QStringLiteral("örnek paragraf")) && par.fontSize < 15);
            KONTROL(edit::findReplace(t, QStringLiteral("İstanbul"), QStringLiteral("Ankara")) == 3);
            KONTROL(t.pageText(2).contains(QStringLiteral("Ankara")) && !t.pageText(2).contains(QStringLiteral("İstanbul")));
            edit::deleteContent(t, 1, t.search(1, QStringLiteral("Başlık")).value(0).adjusted(-2, -2, 2, 2), true, true, true);
            KONTROL(!t.pageText(1).contains(QStringLiteral("Başlık 2")));

            // başlıklardan yer imi ve içindekiler
            Document h;
            h.open(fix + "/ornek.pdf");
            auto basliklar = edit::headingsOutline(h);
            KONTROL(basliklar.size() == 3 && basliklar[1].title == QStringLiteral("Başlık 2") && basliklar[2].page == 2);
            const int eklenen = edit::insertTableOfContents(h, basliklar, QStringLiteral("İçindekiler"));
            KONTROL(eklenen == 1 && h.pageCount() == 4 && h.pageText(0).contains(QStringLiteral("İçindekiler")));
            LinkInfo li;
            QRectF giris = h.search(0, QStringLiteral("Başlık 3")).value(0);
            KONTROL(h.linkAt(0, giris.center(), li) && li.page == 3);
            KONTROL(h.pageText(3).contains(QStringLiteral("Başlık 3")));
        }


        // ---- formlar ----
        {
            Document f;
            f.open(fix + "/ornek.pdf");
            using forms::FieldType;
            int ad = forms::create(f, 0, QRectF(72, 200, 200, 22), FieldType::Text, QStringLiteral("AdSoyad"));
            int onay = forms::create(f, 0, QRectF(72, 240, 14, 14), FieldType::CheckBox, QStringLiteral("Onay"));
            int r1 = forms::create(f, 0, QRectF(72, 270, 14, 14), FieldType::Radio, QStringLiteral("Cinsiyet"));
            int r2 = forms::create(f, 0, QRectF(120, 270, 14, 14), FieldType::Radio, QStringLiteral("Cinsiyet"));
            int sehir = forms::create(f, 0, QRectF(72, 300, 150, 20), FieldType::ComboBox, QStringLiteral("Sehir"),
                                      {QStringLiteral("İstanbul"), QStringLiteral("Ankara"), QStringLiteral("İzmir")});
            int liste = forms::create(f, 0, QRectF(72, 330, 150, 60), FieldType::ListBox, QString(), {QStringLiteral("A"), QStringLiteral("B")});
            int tarih = forms::create(f, 1, QRectF(72, 200, 100, 20), FieldType::Date);
            int imza = forms::create(f, 1, QRectF(72, 250, 180, 50), FieldType::Signature);
            int dugme = forms::create(f, 1, QRectF(300, 250, 80, 24), FieldType::PushButton);
            for (int id : {ad, onay, r1, r2, sehir, liste, tarih, imza, dugme})
                KONTROL(id > 0);
            QList<forms::FieldInfo> alanlar = forms::listAll(f);
            KONTROL(alanlar.size() == 9 && forms::count(f) == 9);
            forms::FieldInfo fi;
            KONTROL(forms::find(f, 0, r2, fi) && fi.type == FieldType::Radio && fi.name == QStringLiteral("Cinsiyet") && fi.onState == QStringLiteral("Secim2"));
            KONTROL(forms::find(f, 1, tarih, fi) && fi.type == FieldType::Date && fi.dateFormat == QStringLiteral("dd.mm.yyyy"));
            KONTROL(forms::find(f, 0, sehir, fi) && fi.options.size() == 3 && fi.options[0] == QStringLiteral("İstanbul"));
            KONTROL(forms::find(f, 1, imza, fi) && fi.type == FieldType::Signature && !fi.isSigned);
            KONTROL(forms::hitTest(f, 0, QPointF(100, 210)) == ad && forms::hitTest(f, 0, QPointF(400, 600)) == 0);
            // doldurma
            forms::setValue(f, 0, ad, QStringLiteral("Ayşe Yılmaz"));
            forms::setChecked(f, 0, onay, true);
            forms::setChecked(f, 0, r2, true);
            forms::setValue(f, 0, sehir, QStringLiteral("İzmir"));
            KONTROL(forms::find(f, 0, ad, fi) && fi.value == QStringLiteral("Ayşe Yılmaz"));
            KONTROL(forms::find(f, 0, onay, fi) && fi.checked);
            KONTROL(forms::find(f, 0, r2, fi) && fi.checked && forms::find(f, 0, r1, fi) && !fi.checked);
            forms::setChecked(f, 0, r1, true);
            KONTROL(forms::find(f, 0, r1, fi) && fi.checked && forms::find(f, 0, r2, fi) && !fi.checked);
            KONTROL(forms::find(f, 0, sehir, fi) && fi.value == QStringLiteral("İzmir"));
            // özellikler
            forms::find(f, 0, ad, fi);
            fi.name = QStringLiteral("TamAd");
            fi.tooltip = QStringLiteral("Adınızı yazın");
            fi.required = true;
            fi.maxLength = 40;
            fi.fontSize = 12;
            fi.textColor = QColor(0, 0, 200);
            fi.fillColor = QColor(255, 255, 220);
            fi.alignment = 1;
            forms::setProperties(f, 0, ad, fi);
            KONTROL(forms::find(f, 0, ad, fi) && fi.name == QStringLiteral("TamAd") && fi.required && fi.maxLength == 40 &&
                    qRound(fi.fontSize) == 12 && fi.alignment == 1 && fi.fillColor.isValid() && fi.textColor.blue() > 150);
            forms::setRect(f, 0, ad, QRectF(80, 205, 220, 24));
            KONTROL(forms::find(f, 0, ad, fi) && qAbs(fi.rect.left() - 80) < 1.5);
            // dışa / içe aktarma
            const QByteArray json = forms::exportJson(f);
            KONTROL(json.contains("Ayşe Yılmaz") && json.contains("\"Cinsiyet\": \"Secim1\""));
            KONTROL(forms::exportXfdf(f).contains("<field name=\"TamAd\">"));
            KONTROL(forms::exportCsv(f).contains("TamAd"));
            f.save(tmp.filePath("form.pdf"));
            Document f2;
            f2.open(tmp.filePath("form.pdf"));
            KONTROL(forms::count(f2) == 9);
            // kaydetme nesneleri yeniden numaralandırabilir: kimlikleri addan bul
            auto kimlik = [&](const QString &n, int sira = 0) {
                int k = 0;
                for (const forms::FieldInfo &x : forms::listAll(f2))
                    if (x.name == n && k++ == sira)
                        return x.id;
                return 0;
            };
            ad = kimlik(QStringLiteral("TamAd"));
            onay = kimlik(QStringLiteral("Onay"));
            r1 = kimlik(QStringLiteral("Cinsiyet"), 0);
            r2 = kimlik(QStringLiteral("Cinsiyet"), 1);
            sehir = kimlik(QStringLiteral("Sehir"));
            for (const forms::FieldInfo &x : forms::listAll(f2))
                if (x.type == FieldType::ListBox)
                    liste = x.id;
            KONTROL(forms::find(f2, 0, ad, fi) && fi.value == QStringLiteral("Ayşe Yılmaz"));
            forms::reset(f2);
            KONTROL(forms::find(f2, 0, ad, fi) && fi.value.isEmpty() && forms::find(f2, 0, onay, fi) && !fi.checked);
            KONTROL(forms::importData(f2, json) >= 4);
            KONTROL(forms::find(f2, 0, ad, fi) && fi.value == QStringLiteral("Ayşe Yılmaz") && forms::find(f2, 0, r1, fi) && fi.checked);
            const QByteArray xfdfForm = forms::exportXfdf(f2);
            forms::reset(f2);
            KONTROL(forms::importData(f2, xfdfForm) >= 4 && forms::find(f2, 0, sehir, fi) && fi.value == QStringLiteral("İzmir"));
            // silme ve düzleştirme
            forms::remove(f2, 0, r2);
            KONTROL(forms::count(f2) == 8 && forms::find(f2, 0, r1, fi));
            forms::remove(f2, 0, liste);
            KONTROL(forms::count(f2) == 7);
            forms::flatten(f2);
            KONTROL(forms::count(f2) == 0 && f2.pageText(0).contains(QStringLiteral("Ayşe Yılmaz")));
        }


        // ---- dijital imza ----
        {
            const QString pfx = tmp.filePath("test.pfx");
            sig::createSelfSigned(pfx, QStringLiteral("parola123"), QStringLiteral("Ayşe Yılmaz"), QStringLiteral("Atölye A.Ş."),
                                  QStringLiteral("ayse@ornek.com"), 2);
            sig::CertInfo ci = sig::pfxInfo(pfx, QStringLiteral("parola123"));
            KONTROL(ci.subject == QStringLiteral("Ayşe Yılmaz") && ci.validTo > QDateTime::currentDateTimeUtc().addYears(1));
            bool yanlis = false;
            try {
                sig::pfxInfo(pfx, QStringLiteral("yanlis"));
            } catch (const std::exception &) {
                yanlis = true;
            }
            KONTROL(yanlis);
            QFile::copy(fix + "/ornek.pdf", tmp.filePath("imzalanacak.pdf"));
            Document s1;
            s1.open(tmp.filePath("imzalanacak.pdf"));
            sig::SignerSource kaynak;
            kaynak.pfxPath = pfx;
            kaynak.password = QStringLiteral("parola123");
            sig::SignOptions so;
            so.reason = QStringLiteral("Onaylıyorum");
            so.location = QStringLiteral("İstanbul");
            QImage imzaResmi(200, 80, QImage::Format_ARGB32);
            imzaResmi.fill(QColor(0, 0, 120, 200));
            so.graphic = imzaResmi;
            sig::signNew(s1, 0, QRectF(300, 650, 220, 80), kaynak, so, tmp.filePath("imzali.pdf"));
            Document s2;
            s2.open(tmp.filePath("imzali.pdf"));
            QList<sig::SigStatus> durum = sig::verifyAll(s2);
            KONTROL(durum.size() == 1 && durum[0].isSigned);
            if (!durum.isEmpty()) {
                KONTROL(durum[0].digestOk && !durum[0].changedAfter);
                KONTROL(!durum[0].certOk);   // kendinden imzalı: güvenilir değil
                KONTROL(durum[0].signer == QStringLiteral("Ayşe Yılmaz") && durum[0].date.isValid());
            }
            // imzadan sonra değişiklik: artımlı kaydet
            annots::addNote(s2, 1, QPointF(100, 100), QStringLiteral("sonradan"), AnnotStyle());
            SaveOptions artimli;
            artimli.incremental = true;
            s2.save(tmp.filePath("imzali.pdf"), artimli);
            Document s3;
            s3.open(tmp.filePath("imzali.pdf"));
            durum = sig::verifyAll(s3);
            KONTROL(durum.size() == 1 && durum[0].changedAfter && durum[0].digestOk);
            // ikinci imza önceki imzayı bozmamalı
            sig::signNew(s3, 1, QRectF(50, 650, 200, 70), kaynak, so, tmp.filePath("iki_imza.pdf"));
            Document s4;
            s4.open(tmp.filePath("iki_imza.pdf"));
            durum = sig::verifyAll(s4);
            KONTROL(durum.size() == 2 && durum[0].digestOk && durum[1].digestOk && durum[1].isSigned);
            // bayt düzeyinde kurcalama
            QFile kf(tmp.filePath("imzali.pdf"));
            kf.open(QIODevice::ReadOnly);
            QByteArray bayt = kf.readAll();
            kf.close();
            const int yer = int(bayt.indexOf("Başlık 1") >= 0 ? bayt.indexOf("Başlık 1") : bayt.indexOf("/Producer"));
            if (yer > 0) {
                bayt[yer + 1] = bayt[yer + 1] == 'a' ? 'b' : 'a';
            } else {
                bayt[200] = bayt[200] == ' ' ? '\n' : ' ';
            }
            QFile bozuk(tmp.filePath("bozuk.pdf"));
            bozuk.open(QIODevice::WriteOnly);
            bozuk.write(bayt);
            bozuk.close();
            Document s5;
            s5.open(tmp.filePath("bozuk.pdf"));
            durum = sig::verifyAll(s5);
            KONTROL(!durum.isEmpty() && !durum[0].digestOk);
            KONTROL(sig::clearAll(s4) == 2 && !sig::verifyAll(s4).value(0).isSigned);
        }


        // ---- dönüştürme ----
        {
            Document d0;
            d0.open(fix + "/ornek.pdf");
            QDir().mkpath(tmp.filePath("donustur"));
            const QString dd = tmp.filePath("donustur");
            QStringList resimler = convert::exportImages(d0, {}, dd, QStringLiteral("sayfa"), QStringLiteral("png"), 72);
            KONTROL(resimler.size() == 3 && QImage(resimler[0]).width() == 595);
            resimler = convert::exportImages(d0, {1}, dd, QStringLiteral("j"), QStringLiteral("jpg"), 150);
            KONTROL(resimler.size() == 1 && QImage(resimler[0]).width() > 1200);
            convert::exportText(d0, dd + "/metin.txt");
            QFile tf(dd + "/metin.txt");
            tf.open(QIODevice::ReadOnly);
            KONTROL(QString::fromUtf8(tf.readAll()).contains(QStringLiteral("ğüşıöç İstanbul sayfa 3")));
            convert::exportHtml(d0, dd + "/sayfa.html");
            QFile hf(dd + "/sayfa.html");
            hf.open(QIODevice::ReadOnly);
            const QString html = QString::fromUtf8(hf.readAll());
            KONTROL(html.contains(QStringLiteral("Başlık 2")) && html.contains(QStringLiteral("lang=\"tr\"")));
            convert::exportMarkdown(d0, dd + "/belge.md");
            QFile mf(dd + "/belge.md");
            mf.open(QIODevice::ReadOnly);
            const QString md = QString::fromUtf8(mf.readAll());
            KONTROL(md.contains(QStringLiteral("# Başlık 1")) && md.contains(QStringLiteral("örnek paragraf")));
            convert::exportWord(d0, dd + "/belge.docx");
            convert::exportWord(d0, dd + "/belge.odt", QStringLiteral("odt"));
            convert::exportExcel(d0, dd + "/tablo.xlsx");
            convert::exportPowerPoint(d0, dd + "/sunum.pptx", 72);
            for (const char *f : {"/belge.docx", "/belge.odt", "/tablo.xlsx", "/sunum.pptx"})
                KONTROL(QFileInfo(dd + f).size() > 1000);
            // ZIP içeriği MuPDF arşiv okuyucusuyla denetlenir
            auto zipIcerik = [&](const QString &yol, const char *girdi) {
                fz_context *c = ctx();
                fz_archive *a = nullptr;
                fz_buffer *b = nullptr;
                QByteArray sonuc;
                const QByteArray y = yol.toUtf8();
                muCall([&] {
                    a = fz_open_archive(c, y.constData());
                    if (fz_has_archive_entry(c, a, girdi))
                        b = fz_read_archive_entry(c, a, girdi);
                });
                if (b) {
                    unsigned char *v = nullptr;
                    size_t n = fz_buffer_storage(c, b, &v);
                    sonuc = QByteArray(reinterpret_cast<const char *>(v), qsizetype(n));
                }
                fz_drop_buffer(c, b);
                fz_drop_archive(c, a);
                return sonuc;
            };
            const QString docxXml = QString::fromUtf8(zipIcerik(dd + "/belge.docx", "word/document.xml"));
            KONTROL(docxXml.contains(QStringLiteral("&#x130;stanbul")) || docxXml.contains(QStringLiteral("İstanbul")));
            KONTROL(!docxXml.contains(QStringLiteral("<w:br/></w:t>")) && !docxXml.contains(QStringLiteral(".000000")));
            KONTROL(QString::fromUtf8(zipIcerik(dd + "/tablo.xlsx", "xl/worksheets/sheet2.xml")).contains(QStringLiteral("Başlık 2")));
            KONTROL(!zipIcerik(dd + "/sunum.pptx", "ppt/slides/slide3.xml").isEmpty() && !zipIcerik(dd + "/sunum.pptx", "ppt/media/image3.jpeg").isEmpty());
            KONTROL(zipIcerik(dd + "/sunum.pptx", "ppt/presentation.xml").contains("sldId id=\"258\""));
            QStringList pdfaNot = convert::exportPdfA(d0, dd + "/arsiv.pdf");
            Document pa;
            pa.open(dd + "/arsiv.pdf");
            KONTROL(pa.pageCount() == 3 && !pdfaNot.isEmpty());
            {
                fz_context *c = ctx();
                pdf_obj *kok = pdf_dict_get(c, pdf_trailer(c, pa.pdf()), PDF_NAME(Root));
                KONTROL(pdf_dict_get(c, kok, PDF_NAME(Metadata)) && pdf_array_len(c, pdf_dict_get(c, kok, PDF_NAME(OutputIntents))) == 1);
            }

            // resim çıkar, sıkıştır, gri tonlama, rasterleştir
            Document r1;
            r1.open(fix + "/ornek.pdf");
            QImage renkli(400, 200, QImage::Format_RGB32);
            renkli.fill(QColor(220, 30, 30));
            marks::insertImage(r1, 0, QRectF(100, 300, 200, 100), renkli);
            QStringList cikan = convert::extractImages(r1, dd);
            KONTROL(cikan.size() == 1 && QImage(cikan.value(0)).width() == 400);
            convert::recompressImages(r1, 72, 60);
            KONTROL(r1.pageCount() == 3);
            convert::toGrayscale(r1);
            QImage gri = r1.render(0, 1.0);
            const QColor gp = gri.pixelColor(200, 350);
            KONTROL(qAbs(gp.red() - gp.green()) < 8 && qAbs(gp.green() - gp.blue()) < 8);
            annots::addNote(r1, 1, QPointF(50, 50), QStringLiteral("not"), AnnotStyle());
            pages::rotate(r1, {2}, 90);
            marks::rasterizePages(r1, {2}, 72);
            KONTROL(r1.pageText(2).trimmed().isEmpty() && r1.pageSize(2).width() > r1.pageSize(2).height());
            const QSizeF once = r1.pageSize(1);
            marks::rasterizePages(r1, {1}, 100);
            KONTROL(r1.pageText(1).trimmed().isEmpty() && qAbs(r1.pageSize(1).width() - once.width()) < 1);
            KONTROL(annots::list(r1, 1).size() == 1);

            // OCR (MuPDF Tesseract ile derlendiyse)
            if (convert::ocrAvailable() && QFile::exists(QStringLiteral("/tmp/tessdata/tur.traineddata"))) {
                const int n = convert::ocrPages(r1, {1}, QStringLiteral("tur+eng"), QStringLiteral("/tmp/tessdata"), 200);
                const QString okunan = r1.pageText(1);
                std::printf("OCR: %s\n", qPrintable(okunan.simplified()));
                KONTROL(n == 1 && okunan.contains(QStringLiteral("Başlık")) && okunan.contains(QStringLiteral("paragraf")));
                QImage ocrSonra = r1.render(1, 0.5);
                KONTROL(!ocrSonra.isNull());
            }

            // karşılaştırma
            Document eski, yeni;
            eski.open(fix + "/ornek.pdf");
            yeni.open(fix + "/ornek.pdf");
            edit::findReplace(yeni, QStringLiteral("İstanbul"), QStringLiteral("Ankara"), {1});
            QList<convert::PageDiff> farklar = convert::compareDocuments(eski, yeni);
            KONTROL(farklar.size() == 3 && farklar[0].inserted == 0 && farklar[1].inserted >= 1 && farklar[1].deleted >= 1);
            KONTROL(farklar[1].deletedSnippets.join(QLatin1Char(' ')).contains(QStringLiteral("İstanbul")));
            KONTROL(annots::list(yeni, 1).size() == 2 && annots::list(yeni, 0).isEmpty());

            // erişilebilirlik
            QList<convert::Check> denetim = convert::accessibilityCheck(d0);
            KONTROL(denetim.size() >= 7);
            bool dilHatasi = false;
            for (const auto &x : denetim)
                if (x.title == QStringLiteral("Belge dili") && x.status == convert::Check::Fail)
                    dilHatasi = true;
            KONTROL(dilHatasi);
            KONTROL(convert::accessibilityReportHtml(d0, denetim).contains(QStringLiteral("Erişilebilirlik Raporu")));
        }

        Document y;
        y.createNew(2);
        KONTROL(y.pageCount() == 2 && y.modified());
        y.save(tmp.filePath("yeni.pdf"));
        KONTROL(QFile::exists(tmp.filePath("yeni.pdf")));
    } catch (const std::exception &e) {
        std::fprintf(stderr, "İSTİSNA: %s\n", e.what());
        return 2;
    }
    if (g_hata == 0)
        std::printf("TÜM ÇEKİRDEK TESTLERİ GEÇTİ\n");
    return g_hata ? 1 : 0;
}

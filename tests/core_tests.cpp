// Çekirdek (MuPDF sarmalayıcı) testleri. Arayüz gerektirmez.
// Kullanım: core_tests [fixtures-klasörü]
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

#include "core/Document.h"
#include "core/PageOps.h"
#include "core/Annotations.h"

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
    QTemporaryDir tmp;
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

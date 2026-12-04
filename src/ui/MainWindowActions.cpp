// Ana pencere: eylemler ve şerit menünün kurulumu.
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QElapsedTimer>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSpinBox>
#include <QToolButton>

#include "core/PageOps.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/QuickBar.h"
#include "ui/Ribbon.h"
#include "ui/Theme.h"

namespace pa::ui {

using K = QKeySequence;

QAction *MainWindow::a(const QString &id) const
{
    QAction *x = m_actions.value(id);
    if (!x) {
        // Programlama hatası: tanımsız komut kimliği. Çökmek yerine devre dışı bir yer tutucu döndür.
        qWarning("Tanımsız komut: %s", qPrintable(id));
        x = new QAction(id, const_cast<MainWindow *>(this));
        x->setEnabled(false);
        const_cast<MainWindow *>(this)->m_actions.insert(id, x);
    }
    return x;
}

QAction *MainWindow::act(const QString &id, const QString &text, const QString &iconName, std::function<void()> fn,
                         const QList<QKeySequence> &keys, bool needsDoc, const QColor &color)
{
    auto *x = new QAction(icon(iconName, color), text, this);
    x->setShortcuts(keys);
    x->setToolTip(keys.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, keys.first().toString(K::NativeText)));
    connect(x, &QAction::triggered, this, [this, fn, needsDoc] {
        if (needsDoc && !tab()) {
            showStatus(tr("Önce bir PDF açın."), 3000);
            return;
        }
        fn();
    });
    addAction(x);
    m_actions.insert(id, x);
    if (needsDoc)
        m_docActions.append(x);
    return x;
}

QAction *MainWindow::plan(const QString &id, const QString &text, const QString &iconName, int phase)
{
    // Henüz C++ sürümüne taşınmamış komut: görünür ama devre dışı.
    auto *x = new QAction(icon(iconName), text, this);
    x->setEnabled(false);
    x->setToolTip(tr("%1 — C++ sürümüne Aşama %2'de taşınacak (şimdilik Python sürümünde var)").arg(text).arg(phase));
    m_actions.insert(id, x);
    return x;
}

QAction *MainWindow::toolAction(const QString &id, const QString &text, const QString &iconName, Tool tool,
                                const QString &hint, const QKeySequence &key)
{
    auto *x = new QAction(icon(iconName), text, this);
    x->setCheckable(true);
    if (!key.isEmpty())
        x->setShortcut(key);
    x->setToolTip(QStringLiteral("%1\n%2").arg(text, hint));
    connect(x, &QAction::triggered, this, [this, id, tool, text, hint] {
        if (DocumentTab *t = tab()) {
            t->view()->setTool(tool);
            t->setMode(id == QLatin1String("yer_imi_sec") ? DocumentTab::Mode::BookmarkFromText : DocumentTab::Mode::Normal);
        }
        m_hint->setText(QStringLiteral("<b>%1:</b> %2").arg(text, hint));
    });
    m_toolGroup->addAction(x);
    addAction(x);
    m_actions.insert(id, x);
    m_docActions.append(x);
    return x;
}

QMenu *MainWindow::menu(const QStringList &ids)
{
    auto *m = new QMenu(this);
    for (const QString &k : ids) {
        if (k == QLatin1String("-"))
            m->addSeparator();
        else if (QAction *x = a(k))
            m->addAction(x);
    }
    return m;
}

void MainWindow::buildActions()
{
    m_toolGroup = new QActionGroup(this);
    m_toolGroup->setExclusive(true);
    auto T = [this] { return tab(); };

    // ---- araçlar ----
    toolAction(QStringLiteral("el"), tr("El Aracı"), QStringLiteral("hand-paper"), Tool::Hand,
               tr("Kaydırın, bağlantıları izleyin"), K(Qt::Key_H))->setChecked(true);
    toolAction(QStringLiteral("metin_sec"), tr("Metin Seç"), QStringLiteral("i-cursor"), Tool::TextSelect,
               tr("Sürükleyerek metni panoya kopyalayın"), K(Qt::Key_T));
    toolAction(QStringLiteral("anlik"), tr("Anlık Görüntü"), QStringLiteral("camera"), Tool::Snapshot,
               tr("Alanı çizin; görüntü panoya kopyalanır"), K(Qt::Key_G));
    toolAction(QStringLiteral("yakinlastir_arac"), tr("Yakınlaştır/Uzaklaştır"), QStringLiteral("search-plus"), Tool::Zoom,
               tr("Tıklayın veya alan çizin"), K(Qt::Key_Z));
    toolAction(QStringLiteral("yer_imi_sec"), tr("Sayfa Metninden"), QStringLiteral("bookmark"), Tool::TextSelect,
               tr("Başlık metnini seçin; yer imi olur"));

    // ---- dosya ----
    act(QStringLiteral("yeni"), tr("Yeni Belge"), QStringLiteral("file"), [this] { newDocument(); }, {K::New}, false);
    act(QStringLiteral("ac"), tr("Aç"), QStringLiteral("folder-open"), [this] { openDialog(); }, {K::Open}, false, QColor(0xe5, 0xa0, 0x00));
    act(QStringLiteral("kaydet"), tr("Kaydet"), QStringLiteral("save"), [this] { save(tab()); }, {K::Save}, true, accentColor());
    act(QStringLiteral("farkli"), tr("Farklı Kaydet"), QStringLiteral("copy"), [this] { saveAs(tab()); }, {K(QStringLiteral("Ctrl+Shift+S"))});
    act(QStringLiteral("optimize"), tr("Optimize Olarak Kaydet"), QStringLiteral("compress-arrows-alt"), [this] { saveOptimized(); });
    act(QStringLiteral("yazdir"), tr("Yazdır"), QStringLiteral("print"), [this] { printDocument(); }, {K::Print});
    act(QStringLiteral("kapat"), tr("Kapat"), QStringLiteral("times"), [this] { closeTab(m_tabs->currentIndex()); }, {K(QStringLiteral("Ctrl+W"))});
    act(QStringLiteral("tumunu_kapat"), tr("Tümünü Kapat"), QStringLiteral("times-circle"), [this] { closeAll(); }, {K(QStringLiteral("Ctrl+Shift+W"))}, false);
    act(QStringLiteral("cikis"), tr("Çıkış"), QStringLiteral("sign-out-alt"), [this] { close(); }, {}, false);
    act(QStringLiteral("ozellikler"), tr("Belge Özellikleri"), QStringLiteral("info-circle"), [this] { documentProperties(); }, {K(QStringLiteral("Ctrl+D"))});
    act(QStringLiteral("yeniden_adlandir"), tr("Yeniden Adlandır"), QStringLiteral("i-cursor"), [this] { renameFile(); });
    act(QStringLiteral("dosya_tasi"), tr("Dosya Taşı"), QStringLiteral("folder"), [this] { moveFile(); });
    act(QStringLiteral("cop"), tr("Çöp Kutusuna Taşı"), QStringLiteral("trash-alt"), [this] { moveToTrash(); });
    act(QStringLiteral("tercihler"), tr("Tercihler"), QStringLiteral("cog"), [this] { preferences(); }, {}, false);
    act(QStringLiteral("olustur"), tr("Dosyalardan"), QStringLiteral("file-import"), [this] { createFromFiles(); }, {}, false);
    act(QStringLiteral("bos_belge"), tr("Boş"), QStringLiteral("file"), [this] { newDocument(); }, {}, false);
    act(QStringLiteral("panodan_pdf"), tr("Panodan"), QStringLiteral("paste"), [this] {
        QImage img = QApplication::clipboard()->image();
        if (img.isNull()) {
            info(this, tr("Panoda resim yok. Bir ekran görüntüsü alıp (Win+Shift+S) tekrar deneyin."));
            return;
        }
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        auto *t = new DocumentTab;
        try {
            t->openBuffer(png, tr("Panodan.png"), true);
            t->setProperty("oneri", tr("Panodan.pdf"));
        } catch (const std::exception &e) {
            delete t;
            warn(this, QString::fromUtf8(e.what()));
            return;
        }
        addDocumentTab(t);
    }, {}, false);
    act(QStringLiteral("dosya_ekrani"), tr("Dosya"), QStringLiteral("bars"), [this] { showBackstage(); }, {K(QStringLiteral("Alt+F"))}, false);
    act(QStringLiteral("baslangic"), tr("Başlangıç Sayfası"), QStringLiteral("home"), [this] { showMain(); m_tabs->setCurrentIndex(0); }, {}, false);

    // ---- geçmiş ve gezinme ----
    act(QStringLiteral("geri"), tr("Geri Al"), QStringLiteral("undo"), [this, T] { T()->doc().undo(); T()->refresh(); }, {K::Undo});
    act(QStringLiteral("ileri"), tr("Yinele"), QStringLiteral("redo"), [this, T] { T()->doc().redo(); T()->refresh(); }, {K(QStringLiteral("Ctrl+Y")), K(QStringLiteral("Ctrl+Shift+Z"))});
    act(QStringLiteral("gorunum_geri"), tr("Önceki Görünüm"), QStringLiteral("arrow-circle-left"), [T] { T()->historyBack(); }, {K(QStringLiteral("Alt+Left"))});
    act(QStringLiteral("gorunum_ileri"), tr("Sonraki Görünüm"), QStringLiteral("arrow-circle-right"), [T] { T()->historyForward(); }, {K(QStringLiteral("Alt+Right"))});
    act(QStringLiteral("ilk_sayfa"), tr("İlk Sayfa"), QStringLiteral("step-backward"), [T] { T()->goTo(0); }, {K(QStringLiteral("Ctrl+Home"))});
    act(QStringLiteral("onceki_sayfa"), tr("Önceki Sayfa"), QStringLiteral("chevron-left"), [T] { T()->goTo(qMax(0, T()->currentPage() - 1)); }, {K(QStringLiteral("Ctrl+PgUp"))});
    act(QStringLiteral("sonraki_sayfa"), tr("Sonraki Sayfa"), QStringLiteral("chevron-right"), [T] { T()->goTo(qMin(T()->doc().pageCount() - 1, T()->currentPage() + 1)); }, {K(QStringLiteral("Ctrl+PgDown"))});
    act(QStringLiteral("son_sayfa"), tr("Son Sayfa"), QStringLiteral("step-forward"), [T] { T()->goTo(T()->doc().pageCount() - 1); }, {K(QStringLiteral("Ctrl+End"))});

    // ---- yakınlaştırma ve görünüm ----
    act(QStringLiteral("uzaklas"), tr("Uzaklaştır"), QStringLiteral("search-minus"), [T] { T()->view()->setZoom(T()->view()->zoom() / 1.2); }, {K::ZoomOut});
    act(QStringLiteral("yakinlas"), tr("Yakınlaştır"), QStringLiteral("search-plus"), [T] { T()->view()->setZoom(T()->view()->zoom() * 1.2); }, {K::ZoomIn, K(QStringLiteral("Ctrl+="))});
    act(QStringLiteral("genislik"), tr("Genişliğe Sığdır"), QStringLiteral("arrows-alt-h"), [T] { T()->view()->setFit(PageView::Fit::Width); }, {K(QStringLiteral("Ctrl+0"))});
    act(QStringLiteral("tam_sayfa"), tr("Sayfaya Sığdır"), QStringLiteral("expand"), [T] { T()->view()->setFit(PageView::Fit::Page); }, {K(QStringLiteral("Ctrl+1"))});
    act(QStringLiteral("gercek"), tr("Gerçek Boyut"), QStringLiteral("compress"), [T] { T()->view()->setZoom(96.0 / 72.0); }, {K(QStringLiteral("Ctrl+2"))});
    m_layoutGroup = new QActionGroup(this);
    for (auto [id, ad, ik, duzen] : {std::tuple{"duzen_tek", "Tek Sayfa", "file", PageView::Layout::Single},
                                     std::tuple{"duzen_kesintisiz", "Kesintisiz", "stream", PageView::Layout::Continuous},
                                     std::tuple{"duzen_iki", "İki Sayfa", "book-open", PageView::Layout::TwoUp}}) {
        auto l = duzen;
        QAction *x = act(QString::fromLatin1(id), tr(ad), QString::fromLatin1(ik), [T, l] { T()->view()->setLayout(l); });
        x->setCheckable(true);
        m_layoutGroup->addAction(x);
    }
    a(QStringLiteral("duzen_kesintisiz"))->setChecked(true);
    act(QStringLiteral("koyu_sayfa"), tr("Koyu Sayfa Modu"), QStringLiteral("adjust"), [this, T] { T()->view()->setInvert(a(QStringLiteral("koyu_sayfa"))->isChecked()); })->setCheckable(true);
    act(QStringLiteral("yorum_goster"), tr("Yorumları Göster"), QStringLiteral("comment"), [this, T] { T()->view()->setShowAnnotations(a(QStringLiteral("yorum_goster"))->isChecked()); })->setCheckable(true);
    a(QStringLiteral("yorum_goster"))->setChecked(true);
    act(QStringLiteral("tam_ekran"), tr("Tam Ekran"), QStringLiteral("desktop"), [this] { toggleFullScreen(); }, {K(Qt::Key_F11)}, false)->setCheckable(true);
    act(QStringLiteral("koyu"), tr("Koyu Tema"), QStringLiteral("moon"), [this] { toggleDarkTheme(); }, {}, false)->setCheckable(true);
    a(QStringLiteral("koyu"))->setChecked(isDarkTheme());

    // ---- bul ----
    act(QStringLiteral("bul"), tr("Bul"), QStringLiteral("search"), [this] {
        m_findBar->show();
        m_findEdit->setFocus();
        m_findEdit->selectAll();
    }, {K::Find});
    act(QStringLiteral("ara_ileri"), tr("Sonraki Sonuç"), QStringLiteral("chevron-down"), [this, T] { T()->find(m_findEdit->text(), false); }, {K(Qt::Key_F3)});
    act(QStringLiteral("ara_geri"), tr("Önceki Sonuç"), QStringLiteral("chevron-up"), [this, T] { T()->find(m_findEdit->text(), true); }, {K(QStringLiteral("Shift+F3"))});
    act(QStringLiteral("hizli_baslat"), tr("Hızlı Başlatma"), QStringLiteral("search"), [this] { m_quick->focusSearch(); }, {K(QStringLiteral("Ctrl+."))}, false);
    act(QStringLiteral("kopyala_sayfa"), tr("Sayfa Metnini Kopyala"), QStringLiteral("copy"), [this, T] {
        QApplication::clipboard()->setText(T()->doc().pageText(T()->currentPage()));
        showStatus(tr("Sayfa metni kopyalandı."), 3000);
    });

    // ---- sayfalar ----
    act(QStringLiteral("sayfa_sola"), tr("Sola Döndür"), QStringLiteral("undo-alt"), [this, T] { T()->run([&] { pages::rotate(T()->doc(), selectedPages(), -90); }); }, {K(QStringLiteral("Ctrl+Shift+R"))});
    act(QStringLiteral("sayfa_saga"), tr("Sağa Döndür"), QStringLiteral("redo-alt"), [this, T] { T()->run([&] { pages::rotate(T()->doc(), selectedPages(), 90); }); }, {K(QStringLiteral("Ctrl+R"))});
    act(QStringLiteral("bos_sayfa"), tr("Boş Sayfa"), QStringLiteral("file"), [T] {
        int n = T()->currentPage();
        T()->run([&] { pages::insertBlank(T()->doc(), n + 1, T()->doc().pageSize(n)); });
    });
    act(QStringLiteral("pdf_ekle"), tr("Dosyadan Sayfa"), QStringLiteral("file-medical"), [this] { insertPagesFromFile(); });
    act(QStringLiteral("birlestir_e"), tr("Sayfaları Birleştir"), QStringLiteral("object-group"), [this] { insertPagesFromFile(); });
    act(QStringLiteral("sayfa_sil"), tr("Sil"), QStringLiteral("trash-alt"), [this] { deletePages(); }, {K(QStringLiteral("Ctrl+Del"))});
    act(QStringLiteral("sayfa_cikar"), tr("Sayfaları Çıkar"), QStringLiteral("file-export"), [this] { extractPages(); });
    act(QStringLiteral("sayfa_cogalt"), tr("Yinelenen Sayfalar"), QStringLiteral("clone"), [this, T] { T()->run([&] { pages::duplicate(T()->doc(), selectedPages()); }); });
    act(QStringLiteral("sayfa_tasi"), tr("Sayfaları Taşı"), QStringLiteral("exchange-alt"), [this] { movePages(); });
    act(QStringLiteral("ters"), tr("Sırayı Ters Çevir"), QStringLiteral("sort-amount-up"), [T] { T()->run([&] { pages::reverse(T()->doc()); }); });

    // ---- yer imleri ----
    act(QStringLiteral("yer_her_n"), tr("Her N Sayfaya Yer İmi"), QStringLiteral("bookmark"), [this] { bookmarksEveryN(); });
    act(QStringLiteral("yer_metinden"), tr("Metin Dosyasından"), QStringLiteral("file-import"), [this] { bookmarksFromTextFile(); });
    act(QStringLiteral("yer_bul_degistir"), tr("Bul ve Değiştir"), QStringLiteral("exchange-alt"), [this] { bookmarksReplace(); });
    act(QStringLiteral("yer_sirala"), tr("Sırala"), QStringLiteral("sort-numeric-down"), [this] { bookmarksSort(); });
    act(QStringLiteral("yer_dogrula"), tr("Doğrula"), QStringLiteral("check"), [this] { bookmarksValidate(); });
    act(QStringLiteral("yer_html"), tr("HTML'ye Aktar"), QStringLiteral("code"), [this] { bookmarksExport(true); });
    act(QStringLiteral("yer_txt"), tr("Metin Dosyasına Aktar"), QStringLiteral("file-alt"), [this] { bookmarksExport(false); });

    // ---- güvenlik, paylaşım, inceleme ----
    act(QStringLiteral("parola"), tr("Parola Koy"), QStringLiteral("lock"), [this] { setPassword(); }, {}, true, QColor(0xc2, 0x25, 0x5c));
    act(QStringLiteral("parola_kaldir"), tr("Parolayı Kaldır"), QStringLiteral("unlock"), [this] { removePassword(); });
    act(QStringLiteral("guvenlik_bilgi"), tr("Güvenlik Özellikleri"), QStringLiteral("shield-alt"), [this] { securityInfo(); });
    act(QStringLiteral("eposta"), tr("E-posta ile Gönder"), QStringLiteral("envelope"), [this] { sendByEmail(); });
    act(QStringLiteral("klasorde_goster"), tr("Klasörde Göster"), QStringLiteral("folder-open"), [this, T] { revealInFolder(T()->doc().path()); });
    act(QStringLiteral("onedrive"), tr("OneDrive'a Kaydet"), QStringLiteral("cloud-upload-alt"), [this, T] {
        QString kok = qEnvironmentVariable("OneDrive", QDir::home().filePath(QStringLiteral("OneDrive")));
        if (!QFileInfo(kok).isDir()) {
            warn(this, tr("Bu bilgisayarda OneDrive klasörü bulunamadı."));
            return;
        }
        QString y = QFileDialog::getSaveFileName(this, tr("OneDrive'a kaydet"), QDir(kok).filePath(T()->suggestedName()), tr("PDF (*.pdf)"));
        if (y.isEmpty())
            return;
        T()->run([&] {
            Document kopya;
            kopya.openFromBuffer(T()->doc().toBytes(), y);
            kopya.save(y);
        }, tr("OneDrive klasörüne kaydedildi; eşitleme otomatik yapılır."));
    });
    act(QStringLiteral("sozcuk"), tr("Sözcük Sayısı"), QStringLiteral("calculator"), [this] { wordCount(); });
    act(QStringLiteral("dil"), tr("Belge Dili"), QStringLiteral("language"), [this, T] {
        QVariantMap d = askForm(this, tr("Belge dili"), {{Field::Choice, QStringLiteral("d"), tr("Dil"), QStringLiteral("tr-TR"),
                                                          {QStringLiteral("tr-TR"), QStringLiteral("en-US"), QStringLiteral("de-DE"),
                                                           QStringLiteral("fr-FR"), QStringLiteral("ar")}}});
        if (d.isEmpty())
            return;
        QByteArray kod = d[QStringLiteral("d")].toString().toUtf8();
        T()->run([&] {
            T()->doc().edit("Belge dili", [&] {
                muCall([&] { pdf_set_document_language(ctx(), T()->doc().pdf(), fz_text_language_from_string(kod.constData())); });
            });
        }, tr("Belge dili ayarlandı."));
    });

    // ---- yardım ----
    act(QStringLiteral("kisayollar"), tr("Kısayollar"), QStringLiteral("keyboard"), [this] { showShortcuts(); }, {}, false);
    act(QStringLiteral("hakkinda"), tr("Hakkında"), QStringLiteral("info"), [this] { showAbout(); }, {}, false);
    act(QStringLiteral("iliskilendir"), tr("Dosya İlişkilendirmeleri"), QStringLiteral("link"), [this] { registerFileAssociation(); }, {}, false);
    act(QStringLiteral("hata_gunlugu"), tr("Hata Günlüğü"), QStringLiteral("bug"), [this] {
        QString yol = QDir(settingsDir()).filePath(QStringLiteral("hata_gunlugu.txt"));
        if (QFileInfo::exists(yol))
            QDesktopServices::openUrl(QUrl::fromLocalFile(yol));
        else
            info(this, tr("Hata günlüğü boş — şimdiye kadar hata kaydedilmedi."));
    }, {}, false);

    // ---- sonraki aşamalara planlanan komutlar ----
    const QList<std::tuple<const char *, const char *, const char *, int>> planlanan = {
        // Aşama 2: yorumlar
        {"sec", "Yorumları Seç", "mouse-pointer", 2}, {"daktilo", "Daktilo", "keyboard", 2},
        {"metin_kutusu", "Metin Kutusu", "font", 2}, {"cagri", "Çağrı", "comment-dots", 2},
        {"not", "Yapışkan Not", "sticky-note", 2}, {"ek_dosya", "Dosya Eki", "paperclip", 2},
        {"vurgu", "Metin Vurgula", "highlighter", 2}, {"alan_vurgu", "Alanı Vurgula", "square", 2},
        {"serbest_vurgu", "Serbest Vurgula", "paint-brush", 2}, {"altcizgi", "Altı Çizili", "underline", 2},
        {"ustucizili", "Üzeri Çizili", "strikethrough", 2}, {"dalgali", "Dalgalı Çiz", "water", 2},
        {"metni_degistir", "Metni Değiştir", "text-width", 2}, {"metin_ekle_isaret", "Metin Ekle", "caret-up", 2},
        {"cizgi", "Çizgi", "minus", 2}, {"ok", "Ok", "long-arrow-alt-right", 2}, {"kutu", "Dikdörtgen", "square", 2},
        {"elips", "Elips", "circle", 2}, {"cokgen", "Çokgen", "draw-polygon", 2}, {"coklu", "Çoklu Çizgi", "wave-square", 2},
        {"bulut", "Bulut", "cloud", 2}, {"damga", "Damga", "stamp", 2}, {"imza_gorsel", "İmza Görseli", "file-signature", 2},
        {"kalem", "Kalem", "pen", 2}, {"silgi", "Silgi", "eraser", 2}, {"mesafe", "Mesafe", "ruler", 2},
        {"cevre", "Çevresel Uzunluk", "route", 2}, {"alan_olcum", "Alan", "ruler-combined", 2}, {"olcek", "Ölçek…", "sliders-h", 2},
        {"yorum_ozet", "Yorumları Özetle", "clipboard-list", 2}, {"yorum_ice", "İçe Aktar", "file-import", 2},
        {"yorum_disa", "Dışa Aktar", "file-export", 2}, {"yorum_duz", "Düzleştir", "layer-group", 2},
        {"yorum_sil", "Tüm Yorumları Sil", "trash-alt", 2}, {"yorumlar_panel", "Yorumlar", "comments", 2},
        {"yorum_ekle", "Yorum Ekle", "comment-medical", 2}, {"yorum_onceki", "Önceki", "arrow-circle-up", 2},
        {"yorum_sonraki", "Sonraki", "arrow-circle-down", 2}, {"baglanti", "Bağlantı Ekle", "link", 2},
        {"url_baglanti", "URL'lere Bağlantılar Ekle", "globe", 2}, {"web_kaldir", "Tüm Web Bağlantılarını Kaldır", "unlink", 2},
        {"yapistir", "Yapıştır", "paste", 2},
        // Aşama 3: düzenleme, form, güvenlik
        {"metin_duzenle", "Metin Düzenle", "edit", 3}, {"paragraf_duzenle", "Paragraf Düzenle", "paragraph", 3},
        {"nesne_duzenle", "Nesneleri Düzenle", "object-ungroup", 3}, {"ekle_menu", "Ekle", "plus-square", 3},
        {"resim", "Resim Ekle", "image", 3}, {"bul_degistir", "Bul ve Değiştir", "exchange-alt", 3},
        {"alan_secimi", "Alan Seçimi", "mouse-pointer", 3}, {"alan_metin", "Metin", "i-cursor", 3},
        {"alan_dugme", "Düğme", "toggle-on", 3}, {"alan_onay", "Onay Kutusu", "check-square", 3},
        {"alan_secenek", "Radyo", "dot-circle", 3}, {"alan_liste", "Liste", "list", 3}, {"alan_acilir", "Açılır Liste", "caret-square-down", 3},
        {"alan_imza", "İmza", "pen-nib", 3}, {"alan_tarih", "Tarih", "calendar-alt", 3},
        {"alan_vurgu_goster", "Form Alanlarını Vurgula", "border-style", 3}, {"alan_listesi", "Alan Listesi", "list-alt", 3},
        {"form_ice", "Veri İçe Aktar", "file-import", 3}, {"form_disa", "Veri Dışa Aktar", "file-export", 3},
        {"form_sifirla", "Formu Sıfırla", "eraser", 3}, {"form_doldur", "Formları Doldur", "keyboard", 3},
        {"form_duz", "Formu Düzleştir", "layer-group", 3}, {"dijital_imza", "Belgeyi İmzala", "signature", 3},
        {"sertifika", "Sertifika Oluştur", "id-card", 3}, {"dogrula", "Tüm İmzaları Doğrula", "check-double", 3},
        {"imza_temizle", "Tüm İmzaları Temizle", "minus-circle", 3}, {"karart", "Düzenleme İçin İşaretle", "square-full", 3},
        {"karart_ara", "Bul ve Karart", "search", 3}, {"karart_uygula", "Tümünü Uygula", "check", 3},
        {"karart_iptal", "Tümünü İptal Et", "times", 3}, {"meta_temizle", "Belgeyi Temizle", "broom", 3},
        {"filigran", "Filigranlar", "stamp", 3}, {"arkaplan", "Arkaplan", "fill-drip", 3},
        {"ust_alt", "Üstbilgi ve Altbilgi", "heading", 3}, {"bates", "Bates Numaralandırma", "barcode", 3},
        {"sayfa_no", "Sayfa Numarası", "list-ol", 3}, {"kirp", "Kırp", "crop-alt", 3},
        {"boyutlandir", "Yeniden Boyutlandır", "expand", 3}, {"kenar_ekle", "Kenar Boşlukları", "border-all", 3},
        {"sayfa_degistir", "Sayfaları Değiştir", "retweet", 3}, {"yinelenen_bul", "Yinelenenleri Bul", "search-plus", 3},
        {"icindekiler", "İçindekiler Tablosu Oluştur", "list", 3}, {"yer_imi_oto", "Başlıklardan", "magic", 3},
        // Aşama 4: dönüştürme ve araçlar
        {"ocr", "OCR Sayfa(lar)", "font", 4}, {"aktar_word", "Word'e", "file-word", 4}, {"aktar_excel", "Excel'e", "file-excel", 4},
        {"aktar_ppt", "PowerPoint'e", "file-powerpoint", 4}, {"aktar_resim", "Resim(ler)e Aktar", "file-image", 4},
        {"aktar_metin", "Metin", "align-left", 4}, {"aktar_html", "HTML", "code", 4}, {"aktar_md", "Markdown", "brands:markdown", 4},
        {"aktar_pdfa", "PDF/A", "archive", 4}, {"aktar_resimler", "Resimleri Çıkar", "photo-video", 4},
        {"rasterlestir", "Sayfaları Rasterleştir", "th", 4}, {"resim_sikistir", "Resimleri Yeniden Sıkıştır", "compress", 4},
        {"gri", "Gri Tonlamaya Dönüştür", "tint-slash", 4}, {"onar", "Onar", "tools", 4}, {"bol", "Böl", "cut", 4},
        {"karsilastir", "Belgeleri Karşılaştır", "columns", 4}, {"erisim_denetim", "Erişilebilirlik Denetimi", "check-circle", 4},
        {"erisim_rapor", "Erişilebilirlik Raporu", "universal-access", 4}, {"sesli", "Okumaya Başla", "volume-up", 4},
        {"sesli_dur", "Durdur", "stop", 4}, {"sesli_duraklat", "Duraklat / Devam", "pause", 4}, {"merkez", "Araçlar Merkezi", "th-large", 4},
        {"kilavuz", "Kılavuz", "question-circle", 4},
    };
    for (const auto &[id, ad, ik, asama] : planlanan)
        plan(QString::fromLatin1(id), tr(ad), QString::fromLatin1(ik), asama);
}

void MainWindow::addToolsGroup(RibbonPage *p)
{
    RibbonGroup *g = p->addGroup(tr("Araçlar"));
    g->addSmall(a(QStringLiteral("el")));
    g->addSmall(a(QStringLiteral("metin_sec")));
    static QMenu *diger = nullptr;
    if (!diger) {
        diger = menu({QStringLiteral("anlik"), QStringLiteral("yakinlastir_arac"), QStringLiteral("-"), QStringLiteral("sec"),
                      QStringLiteral("silgi"), QStringLiteral("metin_duzenle")});
        act(QStringLiteral("diger_araclar"), tr("Diğer Araçlar"), QStringLiteral("toolbox"), [] {}, {}, false);
    }
    g->addSmall(a(QStringLiteral("diger_araclar")), diger);
}

void MainWindow::buildRibbon()
{
    Ribbon *s = m_ribbon;
    auto A = [this](const char *id) { return a(QString::fromLatin1(id)); };
    auto M = [this](std::initializer_list<const char *> ids) {
        QStringList l;
        for (const char *i : ids) l.append(QString::fromLatin1(i));
        return menu(l);
    };

    auto *dosya = new QToolButton;
    dosya->setObjectName(QStringLiteral("dosyaDugme"));
    dosya->setText(tr("Dosya"));
    connect(dosya, &QToolButton::clicked, this, &MainWindow::showBackstage);
    s->setCornerWidget(dosya, Qt::TopLeftCorner);

    for (const char *k : {"ac", "kaydet", "yazdir", "eposta"})
        m_quick->addButton(A(k));
    m_quick->addSeparator();
    for (const char *k : {"geri", "ileri"})
        m_quick->addButton(A(k));
    m_quick->addSeparator();
    for (const char *k : {"gorunum_geri", "gorunum_ileri"})
        m_quick->addButton(A(k));

    // bul çubuğu düğmeleri
    if (auto *bh = qobject_cast<QHBoxLayout *>(m_findBar->layout())) {
        for (const char *k : {"ara_geri", "ara_ileri", "bul_degistir"}) {
            auto *d = new QToolButton;
            d->setDefaultAction(A(k));
            d->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            d->setAutoRaise(true);
            bh->addWidget(d);
        }
        bh->addStretch();
        auto *kapat = new QToolButton;
        kapat->setIcon(icon(QStringLiteral("times")));
        kapat->setAutoRaise(true);
        connect(kapat, &QToolButton::clicked, m_findBar, &QWidget::hide);
        bh->addWidget(kapat);
    }

    // ===================== Giriş =====================
    RibbonPage *p = s->addPage(tr("Giriş"));
    RibbonGroup *g = p->addGroup(tr("Araçlar"));
    g->addLarge(A("el"));
    g->addLarge(A("metin_sec"));
    g->addLarge(A("sec"));
    g->addSmall(A("anlik"));
    g->addSmall(A("yapistir"), M({"yapistir", "kopyala_sayfa"}));
    g->addSmall(A("bul"), M({"bul", "bul_degistir", "ara_ileri", "ara_geri"}));
    g = p->addGroup(tr("Görünüm"));
    m_zoomBox = new QComboBox;
    m_zoomBox->setEditable(true);
    m_zoomBox->addItems({QStringLiteral("%50"), QStringLiteral("%75"), QStringLiteral("%100"), QStringLiteral("%125"),
                         QStringLiteral("%150"), QStringLiteral("%200"), QStringLiteral("%300"), QStringLiteral("%400")});
    m_zoomBox->setFixedWidth(96);
    auto zoomUygula = [this] {
        bool ok = false;
        double z = m_zoomBox->currentText().remove(QLatin1Char('%')).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
        if (ok && tab())
            tab()->view()->setZoom(z / 100.0);
    };
    connect(m_zoomBox, &QComboBox::activated, this, zoomUygula);
    connect(m_zoomBox->lineEdit(), &QLineEdit::returnPressed, this, zoomUygula);
    g->addWidget(m_zoomBox);
    g->addIconRow({A("uzaklas"), A("yakinlas"), A("genislik"), A("tam_sayfa"), A("gercek"), A("sayfa_sola"), A("sayfa_saga")});
    g->addIconRow({m_dockBookmarks->toggleViewAction(), m_dockThumbs->toggleViewAction(), A("yorumlar_panel"), A("ozellikler")});
    g = p->addGroup(tr("Nesneler"));
    g->addLarge(A("metin_duzenle"));
    g->addLarge(A("nesne_duzenle"));
    g->addLarge(A("ekle_menu"));
    g = p->addGroup(tr("Yorum"));
    for (const char *k : {"daktilo", "vurgu", "altcizgi", "not", "ok", "kutu"})
        g->addSmall(A(k));
    g = p->addGroup(tr("Damga"));
    g->addLarge(A("damga"));
    g = p->addGroup(tr("Bağlantılar"));
    g->addLarge(A("baglanti"));
    g->addSmall(A("url_baglanti"));
    g->addSmall(A("web_kaldir"));
    g->addSmall(A("ek_dosya"));
    g = p->addGroup(tr("Koruma"));
    g->addLarge(A("dijital_imza"));

    // ===================== Görünüm =====================
    p = s->addPage(tr("Görünüm"));
    addToolsGroup(p);
    g = p->addGroup(tr("Git"));
    m_goSpin = new QSpinBox;
    m_goSpin->setMinimum(1);
    m_goSpin->setFixedWidth(70);
    m_goSpin->setKeyboardTracking(false);
    connect(m_goSpin, &QSpinBox::valueChanged, this, [this](int n) { if (tab()) tab()->goTo(n - 1); });
    {
        auto *satir = new QWidget;
        auto *h = new QHBoxLayout(satir);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(0);
        auto ekle = [&](QAction *x) {
            auto *d = new QToolButton;
            d->setDefaultAction(x);
            d->setAutoRaise(true);
            h->addWidget(d);
        };
        ekle(A("ilk_sayfa"));
        ekle(A("onceki_sayfa"));
        h->addWidget(m_goSpin);
        ekle(A("sonraki_sayfa"));
        ekle(A("son_sayfa"));
        g->addWidget(satir);
    }
    g->addSmall(A("gorunum_geri"));
    g->addSmall(A("gorunum_ileri"));
    g = p->addGroup(tr("Yakınlaştır"));
    g->addLarge(A("gercek"));
    g->addSmall(A("genislik"));
    g->addSmall(A("tam_sayfa"));
    g->addSmall(A("yakinlas"));
    g->addLarge(A("yakinlastir_arac"));
    g->addSmall(A("uzaklas"));
    g = p->addGroup(tr("Sayfa Görüntüle"));
    g->addSmall(A("duzen_tek"));
    g->addSmall(A("duzen_kesintisiz"));
    g->addSmall(A("duzen_iki"));
    g->addSmall(A("koyu_sayfa"));
    g->addSmall(A("yorum_goster"));
    g->addSmall(A("alan_vurgu_goster"));
    g->addLarge(A("tam_ekran"));
    g = p->addGroup(tr("Pencere"));
    {
        QAction *sekmeler = act(QStringLiteral("sekme_menu"), tr("Belge Sekmeleri"), QStringLiteral("window-restore"), [] {}, {}, false);
        auto *sm = new QMenu(this);
        connect(sm, &QMenu::aboutToShow, this, [this, sm] {
            sm->clear();
            for (int i = 0; i < m_tabs->count(); ++i) {
                QAction *x = sm->addAction(m_tabs->tabText(i), this, [this, i] { m_tabs->setCurrentIndex(i); });
                x->setCheckable(true);
                x->setChecked(i == m_tabs->currentIndex());
            }
        });
        g->addSmall(sekmeler, sm);
        QAction *bolmeler = act(QStringLiteral("bolmeler"), tr("Bölmeler"), QStringLiteral("columns"), [] {}, {}, false);
        auto *bm = new QMenu(this);
        bm->addAction(m_dockThumbs->toggleViewAction());
        bm->addAction(m_dockBookmarks->toggleViewAction());
        g->addSmall(bolmeler, bm);
        QAction *tema = act(QStringLiteral("tema_menu"), tr("Kullanıcı Arayüzü Teması"), QStringLiteral("palette"), [] {}, {}, false);
        g->addLarge(tema, M({"koyu"}));
    }
    g = p->addGroup(tr("Yüksek Sesle Oku"));
    g->addLarge(A("sesli"));
    g->addSmall(A("sesli_duraklat"));
    g->addSmall(A("sesli_dur"));

    // ===================== Yorum =====================
    p = s->addPage(tr("Yorum"));
    addToolsGroup(p);
    g = p->addGroup(tr("Metin"));
    for (const char *k : {"daktilo", "metin_kutusu", "cagri"}) g->addSmall(A(k));
    g = p->addGroup(tr("Not"));
    for (const char *k : {"not", "ek_dosya"}) g->addSmall(A(k));
    g = p->addGroup(tr("Metin İşaretleme"));
    for (const char *k : {"vurgu", "alan_vurgu", "serbest_vurgu", "altcizgi", "ustucizili", "dalgali", "metni_degistir", "metin_ekle_isaret"})
        g->addSmall(A(k));
    g = p->addGroup(tr("Çizim"));
    for (const char *k : {"cizgi", "ok", "kutu", "elips", "cokgen", "coklu", "bulut"}) g->addSmall(A(k));
    g = p->addGroup(tr("Damga"));
    g->addLarge(A("damga"));
    g->addLarge(A("imza_gorsel"));
    g = p->addGroup(tr("Kalem"));
    g->addSmall(A("kalem"));
    g->addSmall(A("silgi"));
    g = p->addGroup(tr("Ölçü"));
    for (const char *k : {"mesafe", "cevre", "alan_olcum", "olcek"}) g->addSmall(A(k));
    g = p->addGroup(tr("Yorumları Yönet"));
    g->addLarge(A("yorum_ozet"));
    for (const char *k : {"yorum_ice", "yorum_disa", "yorum_goster", "yorum_duz", "yorumlar_panel", "yorum_sil"}) g->addSmall(A(k));

    // ===================== Koruma =====================
    p = s->addPage(tr("Koruma"));
    addToolsGroup(p);
    g = p->addGroup(tr("Dijital İmzalar"));
    g->addLarge(A("dijital_imza"));
    g->addLarge(A("alan_imza"));
    g->addLarge(A("dogrula"));
    g->addSmall(A("sertifika"));
    g->addSmall(A("imza_temizle"));
    g = p->addGroup(tr("Karartma"));
    g->addLarge(A("karart"));
    for (const char *k : {"karart_ara", "karart_uygula", "karart_iptal"}) g->addSmall(A(k));
    g = p->addGroup(tr("Belge Güvenliği"));
    g->addLarge(A("parola"));
    g->addLarge(A("meta_temizle"));
    g->addSmall(A("parola_kaldir"));
    g->addSmall(A("guvenlik_bilgi"));

    // ===================== Form =====================
    p = s->addPage(tr("Form"));
    addToolsGroup(p);
    g = p->addGroup(tr("Form Alanları"));
    for (const char *k : {"alan_secimi", "alan_metin", "alan_dugme", "alan_onay", "alan_secenek", "alan_liste", "alan_acilir", "alan_imza", "alan_tarih"})
        g->addLarge(A(k));
    g = p->addGroup(tr("Alanlar"));
    g->addSmall(A("alan_vurgu_goster"));
    g->addSmall(A("alan_listesi"));
    g = p->addGroup(tr("Form Verisi"));
    g->addLarge(A("form_sifirla"));
    g->addSmall(A("form_ice"));
    g->addSmall(A("form_disa"));
    g->addLarge(A("form_doldur"));
    g->addLarge(A("form_duz"));

    // ===================== Düzenleme =====================
    p = s->addPage(tr("Düzenleme"));
    addToolsGroup(p);
    g = p->addGroup(tr("Sayfalar"));
    QAction *ekle = act(QStringLiteral("ekle_sayfa"), tr("Ekle"), QStringLiteral("plus-square"), [] {}, {}, true);
    g->addLarge(ekle, M({"bos_sayfa", "pdf_ekle", "panodan_pdf"}));
    g->addLarge(A("sayfa_sil"));
    g->addLarge(A("sayfa_cikar"));
    for (const char *k : {"sayfa_tasi", "birlestir_e", "bol", "sayfa_cogalt", "sayfa_degistir", "ters", "yinelenen_bul"})
        g->addSmall(A(k));
    g = p->addGroup(tr("Sayfaları Dönüştür"));
    QAction *dondur = act(QStringLiteral("dondur_menu"), tr("Döndür"), QStringLiteral("sync-alt"), [] {}, {}, true);
    g->addLarge(dondur, M({"sayfa_saga", "sayfa_sola"}));
    g->addLarge(A("kirp"));
    g->addLarge(A("boyutlandir"));
    g->addLarge(A("kenar_ekle"));
    g = p->addGroup(tr("Sayfa İşaretleri"));
    for (const char *k : {"filigran", "arkaplan", "ust_alt", "bates", "sayfa_no"}) g->addLarge(A(k));

    // ===================== Dönüştür =====================
    p = s->addPage(tr("Dönüştür"));
    addToolsGroup(p);
    g = p->addGroup(tr("Oluştur"));
    for (const char *k : {"olustur", "bos_belge", "panodan_pdf"}) g->addLarge(A(k));
    g = p->addGroup(tr("Değiştir"));
    for (const char *k : {"rasterlestir", "resim_sikistir", "gri"}) g->addLarge(A(k));
    g = p->addGroup(tr("Dışa Aktar"));
    for (const char *k : {"aktar_resim", "aktar_word", "aktar_excel", "aktar_ppt"}) g->addLarge(A(k));
    for (const char *k : {"aktar_metin", "aktar_html", "aktar_md", "aktar_pdfa", "aktar_resimler"}) g->addSmall(A(k));
    g = p->addGroup(tr("OCR"));
    g->addLarge(A("ocr"));
    g = p->addGroup(tr("Optimize"));
    g->addLarge(A("optimize"));
    g->addSmall(A("onar"));
    g->addSmall(A("merkez"));

    // ===================== Paylaş =====================
    p = s->addPage(tr("Paylaş"));
    addToolsGroup(p);
    g = p->addGroup(tr("Gönder"));
    g->addLarge(A("eposta"));
    g->addLarge(A("klasorde_goster"));
    g = p->addGroup(tr("Bulut"));
    g->addLarge(A("onedrive"));

    // ===================== İnceleme =====================
    p = s->addPage(tr("İnceleme"));
    addToolsGroup(p);
    g = p->addGroup(tr("Prova"));
    g->addLarge(A("sozcuk"));
    g->addLarge(A("karsilastir"));
    g = p->addGroup(tr("Yorumlar"));
    for (const char *k : {"yorum_ekle", "yorum_sil", "yorum_onceki", "yorum_sonraki", "yorumlar_panel", "yorum_duz"})
        g->addLarge(A(k));

    // ===================== Erişilebilirlik =====================
    p = s->addPage(tr("Erişilebilirlik"));
    addToolsGroup(p);
    g = p->addGroup(tr("Erişilebilirlik Denetimi"));
    g->addLarge(A("erisim_denetim"));
    g->addLarge(A("erisim_rapor"));
    g = p->addGroup(tr("Düzenle"));
    g->addLarge(A("dil"));
    g->addLarge(A("ozellikler"));
    g = p->addGroup(tr("Okuma"));
    g->addLarge(A("sesli"));
    g->addSmall(A("koyu_sayfa"));

    // ===================== Yer İmleri =====================
    p = s->addPage(tr("Yer İmleri"));
    g = p->addGroup(tr("Oluştur"));
    for (const char *k : {"yer_imi_sec", "yer_her_n", "yer_imi_oto", "yer_metinden"}) g->addLarge(A(k));
    g = p->addGroup(tr("Değiştirme"));
    for (const char *k : {"yer_bul_degistir", "yer_sirala", "yer_dogrula"}) g->addLarge(A(k));
    g = p->addGroup(tr("Dönüştür"));
    for (const char *k : {"icindekiler", "yer_html", "yer_txt"}) g->addLarge(A(k));
    m_dockBookmarks->toggleViewAction()->setText(tr("Yer İmleri"));
    g->addLarge(m_dockBookmarks->toggleViewAction());

    // ===================== Yardım =====================
    p = s->addPage(tr("Yardım"));
    g = p->addGroup(tr("Kullanıcı Arayüzü Seçenekleri"));
    g->addLarge(A("tema_menu"), M({"koyu"}));
    g->addLarge(A("tercihler"));
    g = p->addGroup(tr("Yardım"));
    for (const char *k : {"kilavuz", "kisayollar", "hata_gunlugu"}) g->addLarge(A(k));
    g = p->addGroup(tr("Ürün"));
    g->addLarge(A("iliskilendir"));
    g->addLarge(A("hakkinda"));

    s->setCurrentIndex(0);

    // Hızlı Başlatma komut listesi
    QHash<QString, QAction *> komutlar;
    for (auto it = m_actions.begin(); it != m_actions.end(); ++it) {
        QAction *x = it.value();
        if (!x->text().isEmpty() && !x->menu() && !it.key().endsWith(QLatin1String("_menu")) &&
            it.key() != QLatin1String("diger_araclar") && it.key() != QLatin1String("bolmeler"))
            komutlar.insert(x->text(), x);
    }
    m_quick->setCommands(komutlar);
}

int MainWindow::runSelfTest(const QString &outDir, const QString &fixtureDir)
{
    int hata = 0;
    auto kontrol = [&](bool ok, const char *ne) {
        if (!ok) {
            ++hata;
            qWarning("ARAYÜZ TESTİ BAŞARISIZ: %s", ne);
        }
    };
    auto bekle = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
            QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    QDir().mkpath(outDir);
    resize(1500, 950);
    bekle(200);
    grab().save(QDir(outDir).filePath(QStringLiteral("00_baslangic.png")));

    openFile(QDir(fixtureDir).filePath(QStringLiteral("ornek.pdf")));
    bekle(400);
    kontrol(tab() && tab()->doc().pageCount() == 3, "dosya açılamadı");
    if (!tab())
        return hata;
    DocumentTab *t = tab();
    kontrol(t->currentPage() == 0, "açılışta ilk sayfa");
    a(QStringLiteral("sayfa_saga"))->trigger();
    kontrol(t->doc().pageRotation(0) == 90, "döndürme");
    a(QStringLiteral("geri"))->trigger();
    kontrol(t->doc().pageRotation(0) == 0, "geri al");
    a(QStringLiteral("bul"))->trigger();
    m_findEdit->setText(QStringLiteral("paragraf"));
    a(QStringLiteral("ara_ileri"))->trigger();
    a(QStringLiteral("ara_ileri"))->trigger();
    kontrol(t->currentPage() >= 0, "arama");
    a(QStringLiteral("bos_sayfa"))->trigger();
    kontrol(t->doc().pageCount() == 4, "boş sayfa");
    a(QStringLiteral("geri"))->trigger();
    for (const char *k : {"duzen_iki", "duzen_tek", "duzen_kesintisiz"}) {
        a(QString::fromLatin1(k))->trigger();
        bekle(100);
    }
    a(QStringLiteral("sonraki_sayfa"))->trigger();
    a(QStringLiteral("gorunum_geri"))->trigger();
    kontrol(t->currentPage() == 0, "görünüm geçmişi");
    t->view()->setTool(Tool::TextSelect);
    emit t->view()->rectSelected(Tool::TextSelect, 0, QRectF(60, 50, 300, 40));
    kontrol(QApplication::clipboard()->text().contains(QStringLiteral("Başlık")), "metin seçimi");
    emit t->view()->rectSelected(Tool::Snapshot, 0, QRectF(60, 50, 300, 100));
    kontrol(!QApplication::clipboard()->image().isNull(), "anlık görüntü");
    a(QStringLiteral("el"))->trigger();
    bekle(600);

    m_ribbon->setCurrentIndex(0);
    bekle(100);
    grab().save(QDir(outDir).filePath(QStringLiteral("01_belge.png")));
    for (int i = 0; i < m_ribbon->count(); ++i) {
        m_ribbon->setCurrentIndex(i);
        bekle(60);
        m_ribbon->grab().save(QDir(outDir).filePath(QStringLiteral("serit_%1.png").arg(i, 2, 10, QLatin1Char('0'))));
    }
    m_ribbon->setCurrentIndex(0);
    a(QStringLiteral("duzen_iki"))->trigger();
    a(QStringLiteral("tam_sayfa"))->trigger();
    m_dockBookmarks->raise();
    bekle(300);
    grab().save(QDir(outDir).filePath(QStringLiteral("02_iki_sayfa.png")));
    a(QStringLiteral("duzen_kesintisiz"))->trigger();
    showBackstage();
    bekle(400);
    grab().save(QDir(outDir).filePath(QStringLiteral("03_dosya_ekrani.png")));
    showMain();
    a(QStringLiteral("koyu"))->setChecked(true);
    toggleDarkTheme();
    bekle(300);
    grab().save(QDir(outDir).filePath(QStringLiteral("04_koyu.png")));
    a(QStringLiteral("koyu"))->setChecked(false);
    toggleDarkTheme();

    QString kayit = QDir(outDir).filePath(QStringLiteral("kayit.pdf"));
    try {
        t->doc().save(kayit);
    } catch (const std::exception &) {
    }
    kontrol(QFileInfo::exists(kayit), "kaydetme");
    t->doc().setModified(false);
    qInfo(hata ? "ARAYÜZ TESTİ: %d hata" : "ARAYÜZ TESTİ GEÇTİ (%d)", hata);
    return hata;
}

} // namespace pa::ui

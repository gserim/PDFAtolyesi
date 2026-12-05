// Ana pencere: düzenleme, formlar, güvenlik (karartma, dijital imza), sayfa işaretleri,
// dönüştürme, OCR, karşılaştırma, erişilebilirlik, sesli okuma ve Araçlar Merkezi.
#include <algorithm>
#include <QAction>
#include <QCursor>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QGridLayout>
#include <QLabel>
#include <QScrollArea>
#include <QListWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "core/Convert.h"
#include "core/Editing.h"
#include "core/Forms.h"
#include "core/PageMarks.h"
#include "core/PageOps.h"
#include "core/ScanClean.h"
#include "core/Signatures.h"
#include "core/Tagging.h"
#include "ui/AnnotDialogs.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/Panels.h"
#include "ui/Speech.h"

namespace pa::ui {

using K = QKeySequence;

namespace {
const QString SAYFA_IPUCU = QObject::tr("Boş bırakın = tüm sayfalar. Örnek: 1-3, 5, 8-, tek, çift");
const double MM = 72.0 / 25.4;

Field sayfaAlani(const QString &deger = {})
{
    return {Field::Text, QStringLiteral("sayfalar"), QObject::tr("Sayfalar"), deger, {}, SAYFA_IPUCU};
}

QStringList konumlar()
{
    return {QObject::tr("Alt sağ"), QObject::tr("Alt orta"), QObject::tr("Alt sol"), QObject::tr("Üst sağ"), QObject::tr("Üst orta"),
            QObject::tr("Üst sol")};
}
} // namespace

QList<int> MainWindow::askPages(const QVariantMap &v, const QString &key)
{
    DocumentTab *t = tab();
    return pages::parseRanges(v.value(key).toString(), t->doc().pageCount());
}

bool MainWindow::runWithProgress(const QString &title, const std::function<void(const std::function<bool(int, int)> &)> &fn)
{
    QProgressDialog pd(title, tr("İptal"), 0, 100, this);
    pd.setWindowModality(Qt::WindowModal);
    pd.setMinimumDuration(400);
    pd.setAutoClose(false);
    pd.setValue(0);
    QElapsedTimer zaman;
    zaman.start();
    auto ilerleme = [&](int yapilan, int toplam) {
        if (zaman.elapsed() > 80 || yapilan >= toplam) {
            pd.setMaximum(qMax(1, toplam));
            pd.setValue(qMin(yapilan, toplam));
            QApplication::processEvents();
            zaman.restart();
        }
        return !pd.wasCanceled();
    };
    QApplication::setOverrideCursor(Qt::BusyCursor);
    bool ok = true;
    try {
        fn(ilerleme);
    } catch (const std::exception &e) {
        ok = false;
        QApplication::restoreOverrideCursor();
        pd.close();
        if (!pd.wasCanceled())
            warn(this, tr("İşlem yapılamadı:\n%1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    QApplication::restoreOverrideCursor();
    pd.close();
    return ok && !pd.wasCanceled();
}

void MainWindow::openResult(const QString &path, const QString &message)
{
    QMessageBox kutu(this);
    kutu.setWindowTitle(tr("PDF Atölyesi"));
    kutu.setIcon(QMessageBox::Information);
    kutu.setText(message);
    kutu.setInformativeText(QDir::toNativeSeparators(path));
    QPushButton *ac = kutu.addButton(tr("Aç"), QMessageBox::AcceptRole);
    QPushButton *klasor = kutu.addButton(tr("Klasörde Göster"), QMessageBox::ActionRole);
    kutu.addButton(tr("Kapat"), QMessageBox::RejectRole);
    kutu.exec();
    if (kutu.clickedButton() == ac) {
        if (path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
            openFile(path);
        else
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else if (kutu.clickedButton() == klasor) {
        revealInFolder(path);
    }
}

QString MainWindow::saveTarget(const QString &title, const QString &suffix, const QString &filter)
{
    DocumentTab *t = tab();
    const QFileInfo fi(t->doc().path().isEmpty() ? QDir::home().filePath(t->suggestedName()) : t->doc().path());
    const QString oneri = fi.absoluteDir().filePath(fi.completeBaseName() + suffix);
    return QFileDialog::getSaveFileName(this, title, oneri, filter);
}

QString MainWindow::tessdataDir() const
{
    const QStringList adaylar = {QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tessdata")),
                                 settingsDir(QStringLiteral("tessdata")),
                                 qEnvironmentVariable("TESSDATA_PREFIX"),
                                 QStringLiteral("/usr/share/tesseract-ocr/5/tessdata"),
                                 QStringLiteral("/usr/share/tesseract-ocr/4.00/tessdata"),
                                 QStringLiteral("C:/Program Files/Tesseract-OCR/tessdata")};
    for (const QString &d : adaylar)
        if (!d.isEmpty() && QFileInfo::exists(QDir(d).filePath(QStringLiteral("eng.traineddata"))))
            return d;
    return {};
}

QAction *MainWindow::editToolAction(const QString &id, const QString &text, const QString &iconName, EditTool tool,
                                    const QString &hint, const QKeySequence &key)
{
    auto *x = new QAction(icon(iconName), text, this);
    x->setCheckable(true);
    if (!key.isEmpty())
        x->setShortcut(key);
    x->setToolTip(QStringLiteral("%1\n%2").arg(text, hint));
    connect(x, &QAction::triggered, this, [this, tool, text, hint] {
        m_annotTool = 0;
        if (DocumentTab *t = tab())
            t->setEditTool(tool);
        m_hint->setText(QStringLiteral("<b>%1:</b> %2").arg(text, hint));
        syncFormatWidgets();
    });
    m_toolGroup->addAction(x);
    addAction(x);
    m_actions.insert(id, x);
    m_docActions.append(x);
    return x;
}

// ================================================================ eylemler

void MainWindow::buildToolActions()
{
    auto T = [this] { return tab(); };
    m_speech = new Speech(this);

    // ---------------- düzenleme ----------------
    editToolAction(QStringLiteral("metin_duzenle"), tr("Metin Düzenle"), QStringLiteral("edit"), EditTool::TextEdit,
                   tr("Düzenlenecek satırı tıklayın"), K(QStringLiteral("Ctrl+Shift+E")));
    editToolAction(QStringLiteral("paragraf_duzenle"), tr("Paragraf Düzenle"), QStringLiteral("paragraph"), EditTool::ParagraphEdit,
                   tr("Düzenlenecek paragrafı tıklayın"));
    editToolAction(QStringLiteral("nesne_duzenle"), tr("Alanı Temizle"), QStringLiteral("eraser"), EditTool::ObjectDelete,
                   tr("İçeriğini sileceğiniz alanı çizin (metin, resim, çizim)"));
    editToolAction(QStringLiteral("nesne_sec"), tr("Nesneleri Düzenle"), QStringLiteral("object-ungroup"), EditTool::ObjectSelect,
                   tr("Şekil, resim veya metin bloğunu seçin; sürükleyin, boyutlandırın, sağ tıkla sıra/renk/saydamlık"));
    editToolAction(QStringLiteral("metin_ekle_kalici"), tr("Metin Ekle"), QStringLiteral("font"), EditTool::InsertText,
                   tr("Metnin ekleneceği yeri tıklayın; metin sayfa içeriğine yazılır"));
    QAction *resimArac = editToolAction(QStringLiteral("resim_yerlestir"), tr("Resmi Yerleştir"), QStringLiteral("image"), EditTool::InsertImage,
                                        tr("Resmin yerini tıklayın veya alanını çizin"));
    QImage *bekleyenResim = &m_pendingImage;
    act(QStringLiteral("resim"), tr("Resim Ekle"), QStringLiteral("image"), [this, resimArac, bekleyenResim] {
        const QString y = QFileDialog::getOpenFileName(this, tr("Eklenecek resim"), QString(),
                                                       tr("Resimler (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff *.webp)"));
        if (y.isEmpty())
            return;
        *bekleyenResim = QImage(y);
        if (bekleyenResim->isNull()) {
            warn(this, tr("Resim açılamadı."));
            return;
        }
        resimArac->setChecked(true);
        resimArac->trigger();
    });
    QAction *ekle = act(QStringLiteral("ekle_menu"), tr("Ekle"), QStringLiteral("plus-square"), [this] {
        if (QAction *x = a(QStringLiteral("ekle_menu")); x && x->menu())
            x->menu()->exec(QCursor::pos());
    });
    act(QStringLiteral("bul_degistir"), tr("Bul ve Değiştir"), QStringLiteral("exchange-alt"), [this, T] {
        QVariantMap v = askForm(this, tr("Bul ve Değiştir"),
                                {{Field::Text, QStringLiteral("bul"), tr("Aranan"), m_findEdit->text()},
                                 {Field::Text, QStringLiteral("yeni"), tr("Yerine"), QString()},
                                 sayfaAlani()},
                                tr("Sayfadaki metin yerinde değiştirilir. Yeni harfler özgün yazı tipinde varsa özgün yazı tipiyle, yoksa benzer boyut ve "
                                   "renkte standart yazı tipiyle yazılır."));
        if (v.isEmpty() || v[QStringLiteral("bul")].toString().isEmpty())
            return;
        int n = 0, korunan = 0;
        if (T()->run([&] { n = edit::findReplace(T()->doc(), v[QStringLiteral("bul")].toString(), v[QStringLiteral("yeni")].toString(), askPages(v), &korunan); }))
            showStatus(n ? tr("%1 yer değiştirildi (%2 yerde özgün yazı tipi korundu).").arg(n).arg(korunan)
                         : tr("'%1' bulunamadı.").arg(v[QStringLiteral("bul")].toString()), 6000);
    });

    // ---------------- formlar ----------------
    editToolAction(QStringLiteral("alan_secimi"), tr("Alan Seçimi"), QStringLiteral("mouse-pointer"), EditTool::FieldSelect,
                   tr("Form alanlarını seçin, taşıyın, boyutlandırın; çift tıklayarak özelliklerini düzenleyin"));
    struct A { const char *id, *ad, *ik; EditTool t; };
    for (const A &x : {A{"alan_metin", "Metin", "i-cursor", EditTool::FieldText}, A{"alan_dugme", "Düğme", "toggle-on", EditTool::FieldButton},
                       A{"alan_onay", "Onay Kutusu", "check-square", EditTool::FieldCheck}, A{"alan_secenek", "Radyo", "dot-circle", EditTool::FieldRadio},
                       A{"alan_liste", "Liste", "list", EditTool::FieldList}, A{"alan_acilir", "Açılır Liste", "caret-square-down", EditTool::FieldCombo},
                       A{"alan_imza", "İmza", "pen-nib", EditTool::FieldSignature}, A{"alan_tarih", "Tarih", "calendar-alt", EditTool::FieldDate}})
        editToolAction(QString::fromLatin1(x.id), tr(x.ad), QString::fromLatin1(x.ik), x.t, tr("Alanı çizin veya tıklayın"));
    act(QStringLiteral("alan_vurgu_goster"), tr("Form Alanlarını Vurgula"), QStringLiteral("border-style"), [this, T] {
        T()->setShowFields(a(QStringLiteral("alan_vurgu_goster"))->isChecked());
    })->setCheckable(true);
    act(QStringLiteral("alan_listesi"), tr("Alan Listesi"), QStringLiteral("list-alt"), [this, T] {
        QList<forms::FieldInfo> alanlar = forms::listAll(T()->doc());
        if (alanlar.isEmpty()) {
            info(this, tr("Bu belgede form alanı yok."));
            return;
        }
        QDialog d(this);
        d.setWindowTitle(tr("Form Alanları (%1)").arg(alanlar.size()));
        auto *v = new QVBoxLayout(&d);
        auto *agac = new QTreeWidget;
        agac->setHeaderLabels({tr("Ad"), tr("Tür"), tr("Sayfa"), tr("Değer"), tr("Özellikler")});
        agac->setRootIsDecorated(false);
        for (const forms::FieldInfo &f : alanlar) {
            QStringList oz;
            if (f.required) oz << tr("zorunlu");
            if (f.readOnly) oz << tr("salt okunur");
            if (f.isSigned) oz << tr("imzalı");
            const QString deger = (f.type == forms::FieldType::CheckBox || f.type == forms::FieldType::Radio)
                                      ? (f.checked ? tr("✓ işaretli") : QString()) : f.value;
            auto *it = new QTreeWidgetItem(agac, {f.name, forms::typeName(f.type), QString::number(f.page + 1), deger, oz.join(QStringLiteral(", "))});
            it->setData(0, Qt::UserRole, f.page);
            it->setData(0, Qt::UserRole + 1, f.id);
        }
        for (int i = 0; i < 5; ++i)
            agac->resizeColumnToContents(i);
        connect(agac, &QTreeWidget::itemDoubleClicked, &d, [&](QTreeWidgetItem *it) {
            T()->goTo(it->data(0, Qt::UserRole).toInt());
            a(QStringLiteral("alan_secimi"))->trigger();
            T()->view()->setSelection(it->data(0, Qt::UserRole).toInt(), it->data(0, Qt::UserRole + 1).toInt());
            d.accept();
        });
        v->addWidget(agac);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        v->addWidget(bb);
        d.resize(720, 440);
        d.exec();
    });
    act(QStringLiteral("form_disa"), tr("Veri Dışa Aktar"), QStringLiteral("file-export"), [this, T] {
        QString filtre;
        const QString y = QFileDialog::getSaveFileName(this, tr("Form verisini dışa aktar"),
                                                       QFileInfo(T()->doc().path()).absoluteDir().filePath(QFileInfo(T()->suggestedName()).completeBaseName() + QStringLiteral(".json")),
                                                       tr("JSON (*.json);;XFDF (*.xfdf);;CSV — Excel (*.csv)"), &filtre);
        if (y.isEmpty())
            return;
        QByteArray veri = y.endsWith(QLatin1String(".xfdf"), Qt::CaseInsensitive) ? forms::exportXfdf(T()->doc(), QFileInfo(T()->doc().path()).fileName())
                          : y.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive) ? forms::exportCsv(T()->doc()) : forms::exportJson(T()->doc());
        QFile f(y);
        if (!f.open(QIODevice::WriteOnly) || f.write(veri) != veri.size()) {
            warn(this, tr("Dosya yazılamadı."));
            return;
        }
        showStatus(tr("Form verisi dışa aktarıldı."), 4000);
    });
    act(QStringLiteral("form_ice"), tr("Veri İçe Aktar"), QStringLiteral("file-import"), [this, T] {
        const QString y = QFileDialog::getOpenFileName(this, tr("Form verisini içe aktar"), QFileInfo(T()->doc().path()).absolutePath(),
                                                       tr("Form verisi (*.json *.xfdf *.xml)"));
        if (y.isEmpty())
            return;
        QFile f(y);
        if (!f.open(QIODevice::ReadOnly))
            return;
        const QByteArray veri = f.readAll();
        int n = 0;
        if (T()->run([&] { n = forms::importData(T()->doc(), veri); }))
            showStatus(tr("%1 alan dolduruldu.").arg(n), 5000);
    });
    act(QStringLiteral("form_sifirla"), tr("Formu Sıfırla"), QStringLiteral("eraser"), [this, T] {
        if (confirm(this, tr("Tüm form alanları varsayılan değerlerine döndürülsün mü?")))
            T()->run([&] { forms::reset(T()->doc()); }, tr("Form sıfırlandı."));
    });
    act(QStringLiteral("form_doldur"), tr("Formları Doldur"), QStringLiteral("keyboard"), [this, T] {
        a(QStringLiteral("el"))->trigger();
        a(QStringLiteral("alan_vurgu_goster"))->setChecked(true);
        T()->setShowFields(true);
        showStatus(tr("Alanları tıklayarak doldurun. Metin alanlarında Enter ile onaylayın."), 6000);
    });
    act(QStringLiteral("form_duz"), tr("Formu Düzleştir"), QStringLiteral("layer-group"), [this, T] {
        if (confirm(this, tr("Form alanları sayfaya işlenecek ve artık doldurulamayacak. Devam edilsin mi? (Ctrl+Z ile geri alınabilir)")))
            T()->run([&] { forms::flatten(T()->doc()); }, tr("Form düzleştirildi."));
    });

    // ---------------- dijital imza ----------------
    editToolAction(QStringLiteral("imza_alani_ciz"), tr("İmza Alanı Çiz"), QStringLiteral("signature"), EditTool::SignArea,
                   tr("İmzanın görüneceği alanı çizin"));
    act(QStringLiteral("dijital_imza"), tr("Belgeyi İmzala"), QStringLiteral("signature"), [this, T] {
        // imzalanmamış alan varsa onu kullan
        for (const forms::FieldInfo &f : forms::listAll(T()->doc()))
            if (f.type == forms::FieldType::Signature && !f.isSigned) {
                if (confirm(this, tr("Belgede imzalanmamış '%1' alanı var (sayfa %2). Bu alan imzalansın mı?\n"
                                     "Hayır derseniz yeni bir imza alanı çizebilirsiniz.").arg(f.name).arg(f.page + 1))) {
                    signDocument(T(), f.page, f.rect, f.id);
                    return;
                }
                break;
            }
        a(QStringLiteral("imza_alani_ciz"))->trigger();
        showStatus(tr("İmzanın görüneceği alanı sayfada çizin."), 6000);
    }, {}, true, QColor(0x2e, 0x7d, 0x32));
    act(QStringLiteral("sertifika"), tr("Sertifika Oluştur"), QStringLiteral("id-card"), [this] { createCertificate(); }, {}, false);
    act(QStringLiteral("dogrula"), tr("Tüm İmzaları Doğrula"), QStringLiteral("check-double"), [this] { verifySignatures(); });
    act(QStringLiteral("ltv_ekle"), tr("Doğrulama Bilgisi Ekle (LTV)"), QStringLiteral("shield-alt"), [this] { addValidation(false); }, {}, false);
    act(QStringLiteral("zaman_damgasi"), tr("Belge Zaman Damgası"), QStringLiteral("clock"), [this] { addValidation(true); }, {}, false);
    act(QStringLiteral("imza_temizle"), tr("Tüm İmzaları Temizle"), QStringLiteral("minus-circle"), [this, T] {
        if (!confirm(this, tr("Belgedeki tüm dijital imzalar kaldırılsın mı? İmza alanları boş olarak kalır.")))
            return;
        int n = 0;
        if (T()->run([&] { n = sig::clearAll(T()->doc()); }))
            showStatus(tr("%1 imza temizlendi.").arg(n), 5000);
    });

    // ---------------- karartma ve temizleme ----------------
    editToolAction(QStringLiteral("karart"), tr("Düzenleme İçin İşaretle"), QStringLiteral("square-full"), EditTool::Redact,
                   tr("Karartılacak alanı çizin; 'Tümünü Uygula' ile kalıcı olarak silinir"));
    act(QStringLiteral("karart_ara"), tr("Bul ve Karart"), QStringLiteral("search"), [this, T] {
        std::vector<Field> alanlar = {{Field::Text, QStringLiteral("metin"), tr("Aranan metin"), QString(), {}, tr("Boş bırakıp aşağıdan kalıp seçebilirsiniz")},
                                      {Field::Check, QStringLiteral("re"), tr("Düzenli ifade olarak ara"), false},
                                      {Field::Section, QString(), tr("Hazır kalıplar")}};
        const auto kaliplar = edit::redactionPatterns();
        for (int i = 0; i < kaliplar.size(); ++i)
            alanlar.push_back({Field::Check, QStringLiteral("k%1").arg(i), kaliplar[i].first, false});
        alanlar.push_back(sayfaAlani());
        QVariantMap v = askForm(this, tr("Bul ve Karart"), alanlar, tr("Bulunan yerler karartma için işaretlenir; uygulamadan önce gözden geçirebilirsiniz."));
        if (v.isEmpty())
            return;
        int n = 0;
        const QList<int> sayfalar = askPages(v);
        if (!T()->run([&] {
                T()->doc().edit("Bul ve karart", [&] {
                    if (!v[QStringLiteral("metin")].toString().isEmpty())
                        n += edit::markSearch(T()->doc(), v[QStringLiteral("metin")].toString(), v[QStringLiteral("re")].toBool(), sayfalar);
                    for (int i = 0; i < kaliplar.size(); ++i)
                        if (v.value(QStringLiteral("k%1").arg(i)).toBool())
                            n += edit::markSearch(T()->doc(), kaliplar[i].second, true, sayfalar);
                });
            }))
            return;
        showStatus(n ? tr("%1 yer karartma için işaretlendi.").arg(n) : tr("Eşleşme bulunamadı."), 6000);
    });
    act(QStringLiteral("karart_uygula"), tr("Tümünü Uygula"), QStringLiteral("check"), [this, T] {
        const int bekleyen = edit::pendingRedactions(T()->doc());
        if (!bekleyen) {
            info(this, tr("Karartma için işaretlenmiş alan yok."));
            return;
        }
        QVariantMap v = askForm(this, tr("Karartmaları Uygula"),
                                {{Field::Check, QStringLiteral("siyah"), tr("Siyah kutu çiz"), true},
                                 {Field::Check, QStringLiteral("resim"), tr("Alttaki resim piksellerini sil"), true},
                                 {Field::Check, QStringLiteral("cizim"), tr("Tamamen kapsanan çizimleri sil"), true}},
                                tr("%1 işaretli alandaki içerik KALICI olarak silinecek. Kaydettikten sonra geri getirilemez.").arg(bekleyen));
        if (v.isEmpty())
            return;
        edit::RedactOptions o;
        o.blackBoxes = v[QStringLiteral("siyah")].toBool();
        o.images = v[QStringLiteral("resim")].toBool();
        o.lineArt = v[QStringLiteral("cizim")].toBool();
        T()->run([&] { edit::applyRedactions(T()->doc(), o); }, tr("Karartmalar uygulandı."));
    });
    act(QStringLiteral("karart_iptal"), tr("Tümünü İptal Et"), QStringLiteral("times"), [this, T] {
        int n = 0;
        if (T()->run([&] { n = edit::cancelRedactions(T()->doc()); }))
            showStatus(tr("%1 karartma işareti kaldırıldı.").arg(n), 4000);
    });
    act(QStringLiteral("meta_temizle"), tr("Belgeyi Temizle"), QStringLiteral("broom"), [this, T] {
        QVariantMap v = askForm(this, tr("Belgeyi Temizle"),
                                {{Field::Check, QStringLiteral("meta"), tr("Meta veriler (yazar, başlık, XMP)"), true},
                                 {Field::Check, QStringLiteral("js"), tr("Betikler ve otomatik eylemler"), true},
                                 {Field::Check, QStringLiteral("ek"), tr("Gömülü dosyalar ve ekler"), true},
                                 {Field::Check, QStringLiteral("kucuk"), tr("Küçük resimler"), true},
                                 {Field::Check, QStringLiteral("ozel"), tr("Uygulamaya özel veriler"), true},
                                 {Field::Check, QStringLiteral("yorum"), tr("Tüm yorumlar"), false},
                                 {Field::Check, QStringLiteral("bag"), tr("Tüm bağlantılar"), false},
                                 {Field::Check, QStringLiteral("katman"), tr("Katman (isteğe bağlı içerik) tanımları"), false},
                                 {Field::Check, QStringLiteral("form"), tr("Form alanlarını düzleştir"), false}},
                                tr("Paylaşmadan önce gizli bilgileri kaldırır. Kaydedince eski veriler dosyadan tamamen çıkar."));
        if (v.isEmpty())
            return;
        edit::SanitizeOptions o;
        o.metadata = v[QStringLiteral("meta")].toBool();
        o.javascript = v[QStringLiteral("js")].toBool();
        o.embeddedFiles = v[QStringLiteral("ek")].toBool();
        o.thumbnails = v[QStringLiteral("kucuk")].toBool();
        o.privateData = v[QStringLiteral("ozel")].toBool();
        o.comments = v[QStringLiteral("yorum")].toBool();
        o.links = v[QStringLiteral("bag")].toBool();
        o.hiddenLayers = v[QStringLiteral("katman")].toBool();
        o.forms = v[QStringLiteral("form")].toBool();
        QStringList yapilan;
        if (T()->run([&] { yapilan = edit::sanitize(T()->doc(), o); }))
            info(this, yapilan.isEmpty() ? tr("Temizlenecek bir şey bulunmadı.") : tr("Yapılanlar:\n• %1\n\nDeğişikliklerin dosyaya yansıması için kaydedin.").arg(yapilan.join(QStringLiteral("\n• "))));
    });

    // ---------------- sayfa işaretleri ----------------
    act(QStringLiteral("filigran"), tr("Filigranlar"), QStringLiteral("stamp"), [this, T] {
        QVariantMap v = askForm(this, tr("Filigran"),
                                {{Field::Choice, QStringLiteral("tur"), tr("Tür"), tr("Metin"), {tr("Metin"), tr("Resim")}},
                                 {Field::MultiLine, QStringLiteral("metin"), tr("Metin"), tr("GİZLİ")},
                                 {Field::File, QStringLiteral("resim"), tr("Resim dosyası"), QString(), {tr("Resimler (*.png *.jpg *.jpeg *.bmp)")}},
                                 {Field::Real, QStringLiteral("boyut"), tr("Yazı boyutu (pt)"), 72, {}, {}, 6, 400},
                                 {Field::Color, QStringLiteral("renk"), tr("Renk"), QColor(200, 30, 30)},
                                 {Field::Integer, QStringLiteral("opak"), tr("Opaklık (%)"), 25, {}, {}, 1, 100},
                                 {Field::Integer, QStringLiteral("aci"), tr("Dönüş (derece)"), 45, {}, {}, -180, 180},
                                 {Field::Integer, QStringLiteral("olcek"), tr("Resim genişliği (sayfanın %'si)"), 50, {}, {}, 2, 300},
                                 {Field::Choice, QStringLiteral("konum"), tr("Dikey konum"), tr("Orta"), {tr("Üst"), tr("Orta"), tr("Alt")}},
                                 {Field::Check, QStringLiteral("arka"), tr("Sayfa içeriğinin arkasına yerleştir"), false},
                                 sayfaAlani()},
                                tr("Mevcut filigran sayısı: %1").arg(marks::countMarks(T()->doc(), marks::Kind::Watermark)), 460,
                                tr("Filigranları Kaldır"));
        if (v.isEmpty())
            return;
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            int n = 0;
            if (T()->run([&] { n = marks::removeMarks(T()->doc(), marks::Kind::Watermark); }))
                showStatus(tr("%1 filigran kaldırıldı.").arg(n), 4000);
            return;
        }
        const QList<int> sayfalar = askPages(v);
        if (v[QStringLiteral("tur")].toString() == tr("Resim")) {
            marks::ImageWatermark w;
            w.image = QImage(v[QStringLiteral("resim")].toString());
            w.scale = v[QStringLiteral("olcek")].toInt() / 100.0;
            w.opacity = v[QStringLiteral("opak")].toInt() / 100.0;
            w.rotation = v[QStringLiteral("aci")].toInt();
            w.behind = v[QStringLiteral("arka")].toBool();
            T()->run([&] { marks::addImageWatermark(T()->doc(), sayfalar, w); }, tr("Filigran eklendi."));
        } else {
            marks::TextWatermark w;
            w.text = v[QStringLiteral("metin")].toString();
            w.fontSize = v[QStringLiteral("boyut")].toDouble();
            w.color = v[QStringLiteral("renk")].value<QColor>();
            w.opacity = v[QStringLiteral("opak")].toInt() / 100.0;
            w.rotation = v[QStringLiteral("aci")].toInt();
            w.behind = v[QStringLiteral("arka")].toBool();
            const QString k = v[QStringLiteral("konum")].toString();
            w.verticalPos = k == tr("Üst") ? 0.2 : k == tr("Alt") ? 0.8 : 0.5;
            T()->run([&] { marks::addTextWatermark(T()->doc(), sayfalar, w); }, tr("Filigran eklendi."));
        }
    });
    act(QStringLiteral("arkaplan"), tr("Arkaplan"), QStringLiteral("fill-drip"), [this, T] {
        QVariantMap v = askForm(this, tr("Arkaplan"), {{Field::Color, QStringLiteral("renk"), tr("Renk"), QColor(255, 250, 230)},
                                                        {Field::Integer, QStringLiteral("opak"), tr("Opaklık (%)"), 100, {}, {}, 1, 100},
                                                        sayfaAlani()},
                                QString(), 420, tr("Arkaplanı Kaldır"));
        if (v.isEmpty())
            return;
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            T()->run([&] { marks::removeMarks(T()->doc(), marks::Kind::Background); }, tr("Arkaplan kaldırıldı."));
            return;
        }
        QColor c = v[QStringLiteral("renk")].value<QColor>();
        c.setAlphaF(v[QStringLiteral("opak")].toInt() / 100.0);
        const QList<int> sayfalar = askPages(v);
        T()->run([&] { marks::addBackground(T()->doc(), sayfalar, c); }, tr("Arkaplan eklendi."));
    });
    act(QStringLiteral("ust_alt"), tr("Üstbilgi ve Altbilgi"), QStringLiteral("heading"), [this, T] {
        QVariantMap v = askForm(this, tr("Üstbilgi ve Altbilgi"),
                                {{Field::Section, QString(), tr("Üstbilgi")},
                                 {Field::Text, QStringLiteral("us"), tr("Sol"), QString()},
                                 {Field::Text, QStringLiteral("uo"), tr("Orta"), QString()},
                                 {Field::Text, QStringLiteral("ug"), tr("Sağ"), QString()},
                                 {Field::Section, QString(), tr("Altbilgi")},
                                 {Field::Text, QStringLiteral("as"), tr("Sol"), QString()},
                                 {Field::Text, QStringLiteral("ao"), tr("Orta"), tr("Sayfa <<sayfa>> / <<toplam>>")},
                                 {Field::Text, QStringLiteral("ag"), tr("Sağ"), QString()},
                                 {Field::Section, QString(), tr("Biçim")},
                                 {Field::Real, QStringLiteral("boyut"), tr("Yazı boyutu"), 10, {}, {}, 4, 72},
                                 {Field::Color, QStringLiteral("renk"), tr("Renk"), QColor(Qt::black)},
                                 {Field::Real, QStringLiteral("kenar"), tr("Kenar boşluğu (mm)"), 12, {}, {}, 0, 100},
                                 {Field::Integer, QStringLiteral("bas"), tr("Başlangıç numarası"), 1, {}, {}, 0, 100000},
                                 sayfaAlani()},
                                tr("Kullanılabilecek alanlar: <<sayfa>> <<toplam>> <<tarih>> <<saat>> <<dosya>>"), 480, tr("Mevcut Olanları Kaldır"));
        if (v.isEmpty())
            return;
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            T()->run([&] { marks::removeMarks(T()->doc(), marks::Kind::HeaderFooter); }, tr("Üstbilgi/altbilgi kaldırıldı."));
            return;
        }
        marks::HeaderFooter h;
        h.topLeft = v[QStringLiteral("us")].toString();
        h.topCenter = v[QStringLiteral("uo")].toString();
        h.topRight = v[QStringLiteral("ug")].toString();
        h.bottomLeft = v[QStringLiteral("as")].toString();
        h.bottomCenter = v[QStringLiteral("ao")].toString();
        h.bottomRight = v[QStringLiteral("ag")].toString();
        h.fontSize = v[QStringLiteral("boyut")].toDouble();
        h.color = v[QStringLiteral("renk")].value<QColor>();
        const double k = v[QStringLiteral("kenar")].toDouble() * MM;
        h.margins = QMarginsF(qMax(k, 18.0), k, qMax(k, 18.0), k);
        h.startNumber = v[QStringLiteral("bas")].toInt();
        h.fileName = QFileInfo(T()->suggestedName()).fileName();
        const QList<int> sayfalar = askPages(v);
        T()->run([&] { marks::addHeaderFooter(T()->doc(), sayfalar, h); }, tr("Üstbilgi ve altbilgi eklendi."));
    });
    act(QStringLiteral("bates"), tr("Bates Numaralandırma"), QStringLiteral("barcode"), [this, T] {
        QVariantMap v = askForm(this, tr("Bates Numaralandırma"),
                                {{Field::Text, QStringLiteral("on"), tr("Önek"), tr("BELGE-")},
                                 {Field::Text, QStringLiteral("son"), tr("Sonek"), QString()},
                                 {Field::Integer, QStringLiteral("bas"), tr("Başlangıç"), 1, {}, {}, 0, 99999999},
                                 {Field::Integer, QStringLiteral("hane"), tr("Basamak sayısı"), 6, {}, {}, 1, 12},
                                 {Field::Choice, QStringLiteral("konum"), tr("Konum"), konumlar().value(0), konumlar()},
                                 {Field::Real, QStringLiteral("boyut"), tr("Yazı boyutu"), 10, {}, {}, 4, 48},
                                 sayfaAlani()},
                                QString(), 420, tr("Bates Numaralarını Kaldır"));
        if (v.isEmpty())
            return;
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            T()->run([&] { marks::removeMarks(T()->doc(), marks::Kind::Bates); }, tr("Bates numaraları kaldırıldı."));
            return;
        }
        marks::Bates b;
        b.prefix = v[QStringLiteral("on")].toString();
        b.suffix = v[QStringLiteral("son")].toString();
        b.start = v[QStringLiteral("bas")].toInt();
        b.digits = v[QStringLiteral("hane")].toInt();
        b.pos = marks::Bates::Pos(konumlar().indexOf(v[QStringLiteral("konum")].toString()));
        b.fontSize = v[QStringLiteral("boyut")].toDouble();
        const QList<int> sayfalar = askPages(v);
        T()->run([&] { marks::addBates(T()->doc(), sayfalar, b); }, tr("Bates numaraları eklendi."));
    });
    act(QStringLiteral("sayfa_no"), tr("Sayfa Numarası"), QStringLiteral("list-ol"), [this, T] {
        const QStringList bicimler = {QStringLiteral("<<sayfa>>"), tr("Sayfa <<sayfa>>"), tr("Sayfa <<sayfa>> / <<toplam>>"),
                                      QStringLiteral("- <<sayfa>> -"), QStringLiteral("<<sayfa>> / <<toplam>>")};
        QVariantMap v = askForm(this, tr("Sayfa Numarası"),
                                {{Field::Choice, QStringLiteral("bicim"), tr("Biçim"), bicimler.value(2), bicimler},
                                 {Field::Choice, QStringLiteral("konum"), tr("Konum"), konumlar().value(1), konumlar()},
                                 {Field::Real, QStringLiteral("boyut"), tr("Yazı boyutu"), 10, {}, {}, 4, 48},
                                 {Field::Integer, QStringLiteral("bas"), tr("İlk numara"), 1, {}, {}, 0, 100000},
                                 sayfaAlani()},
                                QString(), 420, tr("Sayfa Numaralarını Kaldır"));
        if (v.isEmpty())
            return;
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            T()->run([&] { marks::removeMarks(T()->doc(), marks::Kind::PageNumber); }, tr("Sayfa numaraları kaldırıldı."));
            return;
        }
        const QList<int> sayfalar = askPages(v);
        T()->run([&] {
            marks::addPageNumbers(T()->doc(), sayfalar, v[QStringLiteral("bicim")].toString(),
                                  marks::Bates::Pos(konumlar().indexOf(v[QStringLiteral("konum")].toString())),
                                  v[QStringLiteral("boyut")].toDouble(), v[QStringLiteral("bas")].toInt());
        }, tr("Sayfa numaraları eklendi."));
    });

    // ---------------- sayfa geometrisi ----------------
    act(QStringLiteral("kirp"), tr("Kırp"), QStringLiteral("crop-alt"), [this, T] {
        QVariantMap v = askForm(this, tr("Sayfaları Kırp"),
                                {{Field::Check, QStringLiteral("oto"), tr("Boş beyaz kenarları otomatik kırp"), false},
                                 {Field::Real, QStringLiteral("pay"), tr("Otomatik kırpmada bırakılacak pay (mm)"), 5, {}, {}, 0, 50},
                                 {Field::Section, QString(), tr("Elle kırpma (mm)")},
                                 {Field::Real, QStringLiteral("ust"), tr("Üst"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("alt"), tr("Alt"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("sol"), tr("Sol"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("sag"), tr("Sağ"), 10, {}, {}, 0, 500},
                                 sayfaAlani()},
                                tr("Kırpma geri alınabilir: içerik silinmez, yalnızca görünür alan değişir."), 420, tr("Kırpmayı Kaldır"));
        if (v.isEmpty())
            return;
        const QList<int> sayfalar = askPages(v);
        if (v.value(QStringLiteral("__ekstra")).toBool()) {
            T()->run([&] { marks::resetCrop(T()->doc(), sayfalar); }, tr("Kırpma kaldırıldı."));
        } else if (v[QStringLiteral("oto")].toBool()) {
            T()->run([&] { marks::autoCrop(T()->doc(), sayfalar, v[QStringLiteral("pay")].toDouble() * MM); }, tr("Kenarlar kırpıldı."));
        } else {
            const QMarginsF m(v[QStringLiteral("sol")].toDouble() * MM, v[QStringLiteral("ust")].toDouble() * MM,
                              v[QStringLiteral("sag")].toDouble() * MM, v[QStringLiteral("alt")].toDouble() * MM);
            T()->run([&] { marks::cropMargins(T()->doc(), sayfalar, m); }, tr("Sayfalar kırpıldı."));
        }
    });
    act(QStringLiteral("boyutlandir"), tr("Yeniden Boyutlandır"), QStringLiteral("expand"), [this, T] {
        const QStringList kagitlar = {QStringLiteral("A3 (297 × 420 mm)"), QStringLiteral("A4 (210 × 297 mm)"), QStringLiteral("A5 (148 × 210 mm)"),
                                      QStringLiteral("Letter (216 × 279 mm)"), QStringLiteral("Legal (216 × 356 mm)"), tr("Özel")};
        QVariantMap v = askForm(this, tr("Sayfaları Yeniden Boyutlandır"),
                                {{Field::Choice, QStringLiteral("kagit"), tr("Kağıt"), kagitlar.value(1), kagitlar},
                                 {Field::Choice, QStringLiteral("yon"), tr("Yön"), tr("Sayfaya göre"), {tr("Sayfaya göre"), tr("Dikey"), tr("Yatay")}},
                                 {Field::Real, QStringLiteral("g"), tr("Özel genişlik (mm)"), 210, {}, {}, 10, 5000},
                                 {Field::Real, QStringLiteral("y"), tr("Özel yükseklik (mm)"), 297, {}, {}, 10, 5000},
                                 sayfaAlani()},
                                tr("İçerik oranı korunarak yeni kağıda sığdırılır."));
        if (v.isEmpty())
            return;
        static const QList<QSizeF> boyutlar = {{297, 420}, {210, 297}, {148, 210}, {215.9, 279.4}, {215.9, 355.6}};
        const int k = int(kagitlar.indexOf(v[QStringLiteral("kagit")].toString()));
        QSizeF mm = k >= 0 && k < boyutlar.size() ? boyutlar[k] : QSizeF(v[QStringLiteral("g")].toDouble(), v[QStringLiteral("y")].toDouble());
        const QList<int> sayfalar = askPages(v);
        const QString yon = v[QStringLiteral("yon")].toString();
        T()->run([&] {
            T()->doc().edit("Sayfaları yeniden boyutlandır", [&] {
                for (int s : sayfalar) {
                    QSizeF hedef = mm * MM;
                    const QSizeF ps = T()->doc().pageSize(s);
                    const bool yatay = yon == tr("Yatay") || (yon == tr("Sayfaya göre") && ps.width() > ps.height());
                    if (yatay != (hedef.width() > hedef.height()))
                        hedef.transpose();
                    marks::resizePages(T()->doc(), {s}, hedef);
                }
            });
        }, tr("Sayfalar yeniden boyutlandırıldı."));
    });
    act(QStringLiteral("kenar_ekle"), tr("Kenar Boşlukları"), QStringLiteral("border-all"), [this, T] {
        QVariantMap v = askForm(this, tr("Kenar Boşluğu Ekle"),
                                {{Field::Real, QStringLiteral("ust"), tr("Üst (mm)"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("alt"), tr("Alt (mm)"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("sol"), tr("Sol (mm)"), 10, {}, {}, 0, 500},
                                 {Field::Real, QStringLiteral("sag"), tr("Sağ (mm)"), 10, {}, {}, 0, 500},
                                 sayfaAlani()},
                                tr("Kağıt büyütülür, içerik küçültülmez (ör. ciltleme payı)."));
        if (v.isEmpty())
            return;
        const QMarginsF m(v[QStringLiteral("sol")].toDouble() * MM, v[QStringLiteral("ust")].toDouble() * MM,
                          v[QStringLiteral("sag")].toDouble() * MM, v[QStringLiteral("alt")].toDouble() * MM);
        const QList<int> sayfalar = askPages(v);
        T()->run([&] { marks::addMargins(T()->doc(), sayfalar, m); }, tr("Kenar boşlukları eklendi."));
    });
    act(QStringLiteral("sayfa_degistir"), tr("Sayfaları Değiştir"), QStringLiteral("retweet"), [this, T] {
        QVariantMap v = askForm(this, tr("Sayfaları Değiştir"),
                                {{Field::Text, QStringLiteral("sayfalar"), tr("Değiştirilecek sayfalar"), QString::number(T()->currentPage() + 1), {}, SAYFA_IPUCU},
                                 {Field::File, QStringLiteral("dosya"), tr("Yeni sayfaların alınacağı PDF"), QString(), {tr("PDF (*.pdf)")}},
                                 {Field::Integer, QStringLiteral("bas"), tr("Kaynak dosyada başlangıç sayfası"), 1, {}, {}, 1, 100000}});
        if (v.isEmpty() || v[QStringLiteral("dosya")].toString().isEmpty())
            return;
        const QList<int> sayfalar = askPages(v);
        T()->run([&] { pages::replace(T()->doc(), sayfalar, v[QStringLiteral("dosya")].toString(), v[QStringLiteral("bas")].toInt() - 1); },
                 tr("%1 sayfa değiştirildi.").arg(sayfalar.size()));
    });
    act(QStringLiteral("yinelenen_bul"), tr("Yinelenenleri Bul"), QStringLiteral("search-plus"), [this, T] {
        QList<QList<int>> gruplar;
        if (!runWithProgress(tr("Yinelenen sayfalar aranıyor…"), [&](auto &) { gruplar = marks::findDuplicatePages(T()->doc()); }))
            return;
        if (gruplar.isEmpty()) {
            info(this, tr("Yinelenen sayfa bulunamadı."));
            return;
        }
        QStringList satirlar;
        QList<int> silinecek;
        for (const auto &g : gruplar) {
            QStringList s;
            for (int p : g)
                s.append(QString::number(p + 1));
            satirlar.append(tr("Sayfa %1").arg(s.join(QStringLiteral(", "))));
            silinecek.append(g.mid(1));
        }
        if (confirm(this, tr("Aynı görünen sayfa grupları:\n• %1\n\nHer gruptan ilki dışındaki %2 sayfa silinsin mi?")
                              .arg(satirlar.join(QStringLiteral("\n• "))).arg(silinecek.size())))
            T()->run([&] { pages::remove(T()->doc(), silinecek); }, tr("%1 yinelenen sayfa silindi.").arg(silinecek.size()));
    });
    act(QStringLiteral("icindekiler"), tr("İçindekiler Tablosu Oluştur"), QStringLiteral("list"), [this, T] {
        std::vector<OutlineItem> ogeler = T()->doc().outline();
        const bool yerImi = !ogeler.empty();
        if (!yerImi)
            ogeler = edit::headingsOutline(T()->doc());
        if (ogeler.empty()) {
            info(this, tr("Yer imi ya da belirgin başlık bulunamadı."));
            return;
        }
        bool ok = false;
        const QString baslik = QInputDialog::getText(this, tr("İçindekiler"), tr("Başlık:"), QLineEdit::Normal, tr("İçindekiler"), &ok);
        if (!ok)
            return;
        int n = 0;
        if (T()->run([&] { n = edit::insertTableOfContents(T()->doc(), ogeler, baslik); })) {
            T()->goTo(0);
            showStatus(tr("%1 sayfalık içindekiler eklendi (%2 öğe, %3).").arg(n).arg(ogeler.size())
                           .arg(yerImi ? tr("yer imlerinden") : tr("başlıklardan")), 6000);
        }
    });
    act(QStringLiteral("yer_imi_oto"), tr("Başlıklardan"), QStringLiteral("magic"), [this, T] {
        std::vector<OutlineItem> bas;
        if (!runWithProgress(tr("Başlıklar aranıyor…"), [&](auto &) { bas = edit::headingsOutline(T()->doc()); }))
            return;
        if (bas.empty()) {
            info(this, tr("Belirgin başlık bulunamadı. Başlıkların gövde metninden büyük yazılmış olması gerekir."));
            return;
        }
        std::vector<OutlineItem> mevcut = T()->doc().outline();
        if (!mevcut.empty() && !confirm(this, tr("%1 başlık bulundu. Mevcut %2 yer imi bunlarla değiştirilsin mi?").arg(bas.size()).arg(mevcut.size())))
            return;
        T()->run([&] { T()->doc().setOutline(bas); }, tr("%1 yer imi oluşturuldu.").arg(bas.size()));
    });

    // ---------------- dönüştürme ----------------
    act(QStringLiteral("aktar_word"), tr("Word'e"), QStringLiteral("file-word"), [this, T] {
        const QString y = saveTarget(tr("Word belgesi olarak kaydet"), QStringLiteral(".docx"), tr("Word (*.docx);;OpenDocument metin (*.odt)"));
        if (y.isEmpty())
            return;
        const QString bicim = y.endsWith(QLatin1String(".odt"), Qt::CaseInsensitive) ? QStringLiteral("odt") : QStringLiteral("docx");
        convert::WordMode kip = convert::WordMode::Editable;
        if (bicim == QLatin1String("docx")) {
            const QString duzenlenebilir = tr("Düzenlenebilir (paragraf, başlık, liste, tablo)");
            const QString sadik = tr("Sayfa görünümüne sadık (metin kutuları)");
            QVariantMap v = askForm(this, tr("Word'e Dönüştür"),
                                    {{Field::Choice, QStringLiteral("kip"), tr("Dönüştürme biçimi"), duzenlenebilir, {duzenlenebilir, sadik}}},
                                    tr("Düzenlenebilir biçim metni gerçek paragraf, başlık, madde işareti, tablo ve resim olarak kurar; "
                                       "sayfa görünümüne sadık biçim her satırı sayfadaki yerinde tutar ama düzenlemesi zordur."), 560);
            if (v.isEmpty())
                return;
            kip = v[QStringLiteral("kip")].toString() == sadik ? convert::WordMode::Layout : convert::WordMode::Editable;
        }
        if (runWithProgress(tr("Word belgesine dönüştürülüyor…"), [&](auto &p) { convert::exportWord(T()->doc(), y, bicim, p, kip); }))
            openResult(y, tr("Word belgesi oluşturuldu. Taranmış sayfalar için önce OCR uygulayın."));
    }, {}, true, QColor(0x2b, 0x57, 0x9a));
    act(QStringLiteral("aktar_excel"), tr("Excel'e"), QStringLiteral("file-excel"), [this, T] {
        const QString y = saveTarget(tr("Excel çalışma kitabı olarak kaydet"), QStringLiteral(".xlsx"), tr("Excel (*.xlsx)"));
        if (y.isEmpty())
            return;
        const QString tablo = tr("Tablolar (önerilen): her tablo bir çalışma sayfası");
        const QString sayfa = tr("Sayfa başına bir çalışma sayfası");
        QVariantMap v = askForm(this, tr("Excel'e Dönüştür"),
                                {{Field::Choice, QStringLiteral("kip"), tr("Dönüştürme biçimi"), tablo, {tablo, sayfa}}},
                                tr("Tablo biçiminde çizgili ve çizgisiz tablolar bulunur; sayfalara yayılan tablolar birleştirilir, "
                                   "sayılar sayı olarak yazılır. Tablo bulunamazsa sayfa başına çıktı verilir."), 560);
        if (v.isEmpty())
            return;
        const auto kip = v[QStringLiteral("kip")].toString() == sayfa ? convert::ExcelMode::PerPage : convert::ExcelMode::Tables;
        if (runWithProgress(tr("Excel'e dönüştürülüyor…"), [&](auto &) { convert::exportExcel(T()->doc(), y, {}, kip); }))
            openResult(y, tr("Excel dosyası oluşturuldu."));
    }, {}, true, QColor(0x21, 0x73, 0x46));
    act(QStringLiteral("aktar_ppt"), tr("PowerPoint'e"), QStringLiteral("file-powerpoint"), [this, T] {
        const QString y = saveTarget(tr("PowerPoint sunusu olarak kaydet"), QStringLiteral(".pptx"), tr("PowerPoint (*.pptx)"));
        if (y.isEmpty())
            return;
        const QString duz = tr("Düzenlenebilir (metin kutuları ve tablolar)");
        const QString resim = tr("Yalnızca resim (her sayfa tek resim)");
        QVariantMap v = askForm(this, tr("PowerPoint'e Dönüştür"),
                                {{Field::Choice, QStringLiteral("kip"), tr("Dönüştürme biçimi"), duz, {duz, resim}}},
                                tr("Düzenlenebilir biçimde sayfanın görünümü (metin silinmiş) arka plan olarak kalır; metinler ve tablolar "
                                   "üstte düzenlenebilir kutular olarak yer alır."), 560);
        if (v.isEmpty())
            return;
        const bool duzenlenebilir = v[QStringLiteral("kip")].toString() == duz;
        if (runWithProgress(tr("PowerPoint'e dönüştürülüyor…"), [&](auto &p) { convert::exportPowerPoint(T()->doc(), y, 150, p, duzenlenebilir); }))
            openResult(y, tr("PowerPoint sunusu oluşturuldu (her sayfa bir slayt)."));
    }, {}, true, QColor(0xc4, 0x3e, 0x1c));
    act(QStringLiteral("aktar_resim"), tr("Resim(ler)e Aktar"), QStringLiteral("file-image"), [this, T] {
        QVariantMap v = askForm(this, tr("Resimlere Aktar"),
                                {{Field::Choice, QStringLiteral("bicim"), tr("Biçim"), QStringLiteral("PNG"), {QStringLiteral("PNG"), QStringLiteral("JPG"), QStringLiteral("TIFF"), QStringLiteral("BMP")}},
                                 {Field::Integer, QStringLiteral("dpi"), tr("Çözünürlük (DPI)"), 150, {}, {}, 36, 1200},
                                 {Field::Integer, QStringLiteral("kalite"), tr("JPEG kalitesi"), 90, {}, {}, 10, 100},
                                 {Field::Folder, QStringLiteral("klasor"), tr("Klasör"), QFileInfo(T()->doc().path()).absolutePath()},
                                 sayfaAlani()});
        if (v.isEmpty())
            return;
        QStringList dosyalar;
        const QList<int> sayfalar = askPages(v);
        const QString klasor = v[QStringLiteral("klasor")].toString().isEmpty() ? QDir::homePath() : v[QStringLiteral("klasor")].toString();
        if (runWithProgress(tr("Resimler oluşturuluyor…"), [&](auto &p) {
                dosyalar = convert::exportImages(T()->doc(), sayfalar, klasor, QFileInfo(T()->suggestedName()).completeBaseName(),
                                                 v[QStringLiteral("bicim")].toString(), v[QStringLiteral("dpi")].toInt(), v[QStringLiteral("kalite")].toInt(), p);
            }) && !dosyalar.isEmpty())
            openResult(dosyalar.first(), tr("%1 resim oluşturuldu.").arg(dosyalar.size()));
    });
    act(QStringLiteral("aktar_metin"), tr("Metin"), QStringLiteral("align-left"), [this, T] {
        const QString y = saveTarget(tr("Metin olarak kaydet"), QStringLiteral(".txt"), tr("Metin (*.txt)"));
        if (!y.isEmpty() && T()->run([&] { convert::exportText(T()->doc(), y); }))
            openResult(y, tr("Metin dosyası oluşturuldu."));
    });
    act(QStringLiteral("aktar_html"), tr("HTML"), QStringLiteral("code"), [this, T] {
        const QString y = saveTarget(tr("HTML olarak kaydet"), QStringLiteral(".html"), tr("HTML (*.html)"));
        if (!y.isEmpty() && runWithProgress(tr("HTML oluşturuluyor…"), [&](auto &) { convert::exportHtml(T()->doc(), y); }))
            openResult(y, tr("HTML dosyası oluşturuldu."));
    });
    act(QStringLiteral("aktar_md"), tr("Markdown"), QStringLiteral("brands:markdown"), [this, T] {
        const QString y = saveTarget(tr("Markdown olarak kaydet"), QStringLiteral(".md"), tr("Markdown (*.md)"));
        if (!y.isEmpty() && runWithProgress(tr("Markdown oluşturuluyor…"), [&](auto &) { convert::exportMarkdown(T()->doc(), y); }))
            openResult(y, tr("Markdown dosyası oluşturuldu."));
    });
    act(QStringLiteral("aktar_pdfa"), tr("PDF/A"), QStringLiteral("archive"), [this, T] {
        const QString y = saveTarget(tr("PDF/A olarak kaydet"), QStringLiteral("_PDFA.pdf"), tr("PDF (*.pdf)"));
        if (y.isEmpty())
            return;
        QStringList notlar;
        if (runWithProgress(tr("PDF/A oluşturuluyor…"), [&](auto &) { notlar = convert::exportPdfA(T()->doc(), y); }))
            openResult(y, tr("PDF/A dosyası oluşturuldu.\n\n%1").arg(notlar.join(QStringLiteral("\n"))));
    });
    act(QStringLiteral("aktar_resimler"), tr("Resimleri Çıkar"), QStringLiteral("photo-video"), [this, T] {
        const QString k = QFileDialog::getExistingDirectory(this, tr("Resimlerin kaydedileceği klasör"), QFileInfo(T()->doc().path()).absolutePath());
        if (k.isEmpty())
            return;
        QStringList dosyalar;
        if (runWithProgress(tr("Resimler çıkarılıyor…"), [&](auto &) { dosyalar = convert::extractImages(T()->doc(), k); })) {
            if (dosyalar.isEmpty())
                info(this, tr("Belgede çıkarılacak resim bulunamadı."));
            else
                openResult(dosyalar.first(), tr("%1 resim çıkarıldı.").arg(dosyalar.size()));
        }
    });
    act(QStringLiteral("rasterlestir"), tr("Sayfaları Rasterleştir"), QStringLiteral("th"), [this, T] {
        QVariantMap v = askForm(this, tr("Sayfaları Rasterleştir"), {{Field::Integer, QStringLiteral("dpi"), tr("Çözünürlük (DPI)"), 150, {}, {}, 50, 600}, sayfaAlani()},
                                tr("Sayfalar resme dönüştürülür: metin seçilemez hale gelir, gizli içerik görünür çıktıya indirgenir. Yorumlar korunur."));
        if (v.isEmpty())
            return;
        const QList<int> sayfalar = askPages(v);
        runWithProgress(tr("Rasterleştiriliyor…"), [&](auto &) { T()->doc(); });
        T()->run([&] { marks::rasterizePages(T()->doc(), sayfalar, v[QStringLiteral("dpi")].toInt()); }, tr("Sayfalar rasterleştirildi."));
    });
    act(QStringLiteral("resim_sikistir"), tr("Resimleri Yeniden Sıkıştır"), QStringLiteral("compress"), [this, T] {
        QVariantMap v = askForm(this, tr("Resimleri Sıkıştır"), {{Field::Integer, QStringLiteral("dpi"), tr("En fazla çözünürlük (DPI)"), 150, {}, {}, 36, 600},
                                                                 {Field::Integer, QStringLiteral("kalite"), tr("JPEG kalitesi"), 75, {}, {}, 10, 100}},
                                tr("Yüksek çözünürlüklü resimler küçültülür ve JPEG resimler yeniden sıkıştırılır. Dosya boyutu kaydettikten sonra küçülür."));
        if (v.isEmpty())
            return;
        if (runWithProgress(tr("Resimler sıkıştırılıyor…"), [&](auto &) {
                convert::recompressImages(T()->doc(), v[QStringLiteral("dpi")].toInt(), v[QStringLiteral("kalite")].toInt());
            })) {
            T()->refresh();
            showStatus(tr("Resimler sıkıştırıldı. Kaydedince dosya küçülür (Dosya > Optimize Olarak Kaydet önerilir)."), 7000);
        }
    });
    act(QStringLiteral("gri"), tr("Gri Tonlamaya Dönüştür"), QStringLiteral("tint-slash"), [this, T] {
        if (confirm(this, tr("Tüm sayfalar gri tonlamaya dönüştürülsün mü? (Ctrl+Z ile geri alınabilir)")))
            T()->run([&] { convert::toGrayscale(T()->doc()); }, tr("Belge gri tonlamaya dönüştürüldü."));
    });
    act(QStringLiteral("onar"), tr("Onar"), QStringLiteral("tools"), [this, T] {
        const QString y = saveTarget(tr("Onarılmış kopyayı kaydet"), QStringLiteral("_onarilmis.pdf"), tr("PDF (*.pdf)"));
        if (y.isEmpty())
            return;
        if (T()->run([&] {
                Document kopya;
                kopya.setJournalEnabled(false);
                kopya.openFromBuffer(T()->doc().toBytes(), y);
                SaveOptions o;
                o.garbage = true;
                kopya.save(y, o);
            }))
            openResult(y, tr("Belge yeniden yapılandırılarak kaydedildi (bozuk başvuru tablosu ve kullanılmayan nesneler onarıldı)."));
    });
    act(QStringLiteral("bol"), tr("Böl"), QStringLiteral("cut"), [this, T] {
        QVariantMap v = askForm(this, tr("Belgeyi Böl"),
                                {{Field::Choice, QStringLiteral("yontem"), tr("Yöntem"), tr("Her N sayfada bir"), {tr("Her N sayfada bir"), tr("Aralıklara göre"), tr("Üst düzey yer imlerine göre")}},
                                 {Field::Integer, QStringLiteral("n"), tr("N"), 1, {}, {}, 1, 10000},
                                 {Field::Text, QStringLiteral("araliklar"), tr("Aralıklar (; ile ayırın)"), QStringLiteral("1-3; 4-"), {}, tr("Örnek: 1-5; 6-10; 11-")},
                                 {Field::Folder, QStringLiteral("klasor"), tr("Klasör"), QFileInfo(T()->doc().path()).absolutePath()}});
        if (v.isEmpty())
            return;
        int n = 0;
        QString araliklar;
        const QString yontem = v[QStringLiteral("yontem")].toString();
        if (yontem == tr("Her N sayfada bir")) {
            n = v[QStringLiteral("n")].toInt();
        } else if (yontem == tr("Aralıklara göre")) {
            araliklar = v[QStringLiteral("araliklar")].toString();
        } else {
            QList<int> baslar;
            for (const OutlineItem &o : T()->doc().outline())
                if (o.level == 1 && o.page >= 0 && !baslar.contains(o.page))
                    baslar.append(o.page);
            std::sort(baslar.begin(), baslar.end());
            if (baslar.isEmpty()) {
                info(this, tr("Belgede üst düzey yer imi yok."));
                return;
            }
            if (baslar.first() != 0)
                baslar.prepend(0);
            QStringList p;
            for (int i = 0; i < baslar.size(); ++i)
                p.append(i + 1 < baslar.size() ? QStringLiteral("%1-%2").arg(baslar[i] + 1).arg(baslar[i + 1]) : QStringLiteral("%1-").arg(baslar[i] + 1));
            araliklar = p.join(QLatin1Char(';'));
        }
        QStringList dosyalar;
        const QString klasor = v[QStringLiteral("klasor")].toString().isEmpty() ? QDir::homePath() : v[QStringLiteral("klasor")].toString();
        if (runWithProgress(tr("Bölünüyor…"), [&](auto &) {
                dosyalar = pages::split(T()->doc(), n, araliklar, klasor, QFileInfo(T()->suggestedName()).completeBaseName());
            }) && !dosyalar.isEmpty())
            openResult(dosyalar.first(), tr("Belge %1 parçaya bölündü.").arg(dosyalar.size()));
    });
    act(QStringLiteral("ocr"), tr("OCR Sayfa(lar)"), QStringLiteral("font"), [this] { runOcr(); });
    act(QStringLiteral("karsilastir"), tr("Belgeleri Karşılaştır"), QStringLiteral("columns"), [this] { compareDocuments(); });

    // ---------------- erişilebilirlik ve okuma ----------------
    act(QStringLiteral("erisim_denetim"), tr("Erişilebilirlik Denetimi"), QStringLiteral("check-circle"), [this, T] {
        QList<convert::Check> l;
        if (!runWithProgress(tr("Denetleniyor…"), [&](auto &) { l = convert::accessibilityCheck(T()->doc()); }))
            return;
        QDialog d(this);
        d.setWindowTitle(tr("Erişilebilirlik Denetimi"));
        auto *v = new QVBoxLayout(&d);
        auto *tb = new QTextBrowser;
        tb->setHtml(convert::accessibilityReportHtml(T()->doc(), l));
        v->addWidget(tb);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
        QPushButton *kaydet = bb->addButton(tr("Raporu Kaydet…"), QDialogButtonBox::ActionRole);
        connect(kaydet, &QPushButton::clicked, &d, [&] { a(QStringLiteral("erisim_rapor"))->trigger(); });
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        v->addWidget(bb);
        d.resize(760, 560);
        d.exec();
    });
    act(QStringLiteral("erisim_rapor"), tr("Erişilebilirlik Raporu"), QStringLiteral("universal-access"), [this, T] {
        const QString y = saveTarget(tr("Erişilebilirlik raporunu kaydet"), QStringLiteral("_erisilebilirlik.html"), tr("HTML (*.html)"));
        if (y.isEmpty())
            return;
        const QString html = convert::accessibilityReportHtml(T()->doc(), convert::accessibilityCheck(T()->doc()));
        QFile f(y);
        if (f.open(QIODevice::WriteOnly) && f.write(html.toUtf8()) > 0)
            openResult(y, tr("Erişilebilirlik raporu kaydedildi."));
    });
    act(QStringLiteral("etiketle"), tr("Erişilebilir PDF Yap (Etiketle)"), QStringLiteral("universal-access"), [this, T] {
        const bool zaten = tagging::isTagged(T()->doc());
        const QString mevcutBaslik = T()->doc().metadata(FZ_META_INFO_TITLE);
        QVariantMap v = askForm(this, tr("Erişilebilir PDF Yap"),
                                {{Field::Choice, QStringLiteral("dil"), tr("Belge dili"), QStringLiteral("tr-TR"),
                                  {QStringLiteral("tr-TR"), QStringLiteral("en-US"), QStringLiteral("de-DE"), QStringLiteral("fr-FR"), QStringLiteral("ar")}},
                                 {Field::Text, QStringLiteral("baslik"), tr("Belge başlığı"), mevcutBaslik.isEmpty() ? QFileInfo(T()->suggestedName()).completeBaseName() : mevcutBaslik},
                                 {Field::Check, QStringLiteral("th"), tr("Tabloların ilk satırı başlık hücresi olsun"), true},
                                 {Field::Text, QStringLiteral("alt"), tr("Alternatif metni olmayan şekiller için geçici metin"), QString(),
                                  {}, tr("Boş bırakırsanız şekiller denetimde eksik görünür; sonra Şekil Alternatif Metinleri ile girin.")},
                                 {Field::Check, QStringLiteral("yeniden"), tr("Mevcut etiketleri silip yeniden etiketle"), zaten}},
                                zaten ? tr("Belge zaten etiketli. Yeniden etiketlemek mevcut yapı ağacını ve alternatif metinleri değiştirir.")
                                      : tr("Başlık, paragraf, liste, tablo ve şekiller mizanpaj çözümlemesiyle algılanır; çizgiler, üst/alt bilgi ve arka planlar süs içerik olarak işaretlenir."), 600);
        if (v.isEmpty())
            return;
        tagging::Options o;
        o.language = v[QStringLiteral("dil")].toString();
        o.title = v[QStringLiteral("baslik")].toString();
        o.firstRowHeader = v[QStringLiteral("th")].toBool();
        o.placeholderAlt = v[QStringLiteral("alt")].toString();
        o.replace = v[QStringLiteral("yeniden")].toBool();
        if (zaten && !o.replace) {
            warn(this, tr("Belge zaten etiketli. Yeniden etiketlemek için ilgili seçeneği işaretleyin."));
            return;
        }
        tagging::Report r;
        const bool ok = runWithProgress(tr("Etiketleniyor…"), [&](auto &p) {
            if (zaten)
                tagging::removeTags(T()->doc());
            o.replace = false;
            r = tagging::autoTag(T()->doc(), o, p);
        });
        T()->refresh();
        if (!ok)
            return;
        QString ozet = tr("%1 başlık, %2 paragraf, %3 liste, %4 tablo, %5 şekil, %6 bağlantı, %7 form alanı etiketlendi; %8 süs içerik ayrıldı.")
                           .arg(r.headings).arg(r.paragraphs).arg(r.lists).arg(r.tables).arg(r.figures).arg(r.links).arg(r.forms).arg(r.artifacts);
        if (!r.warnings.isEmpty())
            ozet += QStringLiteral("\n\n• ") + r.warnings.join(QStringLiteral("\n• "));
        QMessageBox::information(this, tr("Erişilebilir PDF"), ozet + tr("\n\nKaydetmeyi unutmayın. Sonuç için Erişilebilirlik Denetimi'ni çalıştırabilirsiniz."));
    });
    act(QStringLiteral("sekil_alt"), tr("Şekil Alternatif Metinleri"), QStringLiteral("image"), [this, T] {
        QList<tagging::FigureInfo> fl;
        if (!tagging::isTagged(T()->doc())) {
            warn(this, tr("Belge etiketli değil. Önce \"Erişilebilir PDF Yap\" komutunu çalıştırın."));
            return;
        }
        fl = tagging::figures(T()->doc());
        if (fl.isEmpty()) {
            QMessageBox::information(this, tr("Şekil Alternatif Metinleri"), tr("Yapı ağacında şekil yok."));
            return;
        }
        QDialog d(this);
        d.setWindowTitle(tr("Şekil Alternatif Metinleri"));
        auto *v = new QVBoxLayout(&d);
        v->addWidget(new QLabel(tr("Görme engelli kullanıcılar için her şeklin ne anlattığını yazın. Süs amaçlı şekilleri boş bırakmak yerine kısa bir açıklama girin.")));
        auto *alan = new QScrollArea;
        alan->setWidgetResizable(true);
        auto *ic = new QWidget;
        auto *g = new QGridLayout(ic);
        QList<QLineEdit *> girdiler;
        for (int i = 0; i < fl.size(); ++i) {
            auto *kucuk = new QLabel;
            kucuk->setFixedSize(120, 90);
            kucuk->setAlignment(Qt::AlignCenter);
            kucuk->setFrameShape(QFrame::StyledPanel);
            if (!fl[i].box.isEmpty()) {
                const double olcek = 1.5;
                QImage tam = T()->doc().render(fl[i].page, olcek);
                const QRect kes = QRectF(fl[i].box.x() * olcek, fl[i].box.y() * olcek, fl[i].box.width() * olcek, fl[i].box.height() * olcek).toAlignedRect().intersected(tam.rect());
                if (!kes.isEmpty())
                    kucuk->setPixmap(QPixmap::fromImage(tam.copy(kes)).scaled(kucuk->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
            auto *e = new QLineEdit(fl[i].alt);
            e->setPlaceholderText(tr("Alternatif metin"));
            girdiler.append(e);
            g->addWidget(kucuk, i, 0);
            g->addWidget(new QLabel(tr("Sayfa %1").arg(fl[i].page + 1)), i, 1);
            g->addWidget(e, i, 2);
        }
        g->setColumnStretch(2, 1);
        alan->setWidget(ic);
        v->addWidget(alan, 1);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        v->addWidget(bb);
        d.resize(720, 520);
        if (d.exec() != QDialog::Accepted)
            return;
        T()->run([&] {
            for (int i = 0; i < fl.size(); ++i)
                if (girdiler[i]->text().trimmed() != fl[i].alt.trimmed())
                    tagging::setFigureAlt(T()->doc(), fl[i].objNum, girdiler[i]->text().trimmed());
        }, tr("Alternatif metinler kaydedildi."));
    });
    act(QStringLiteral("etiket_kaldir"), tr("Etiketleri Kaldır"), QStringLiteral("eraser"), [this, T] {
        if (!tagging::isTagged(T()->doc())) {
            QMessageBox::information(this, tr("Etiketleri Kaldır"), tr("Belge etiketli değil."));
            return;
        }
        if (QMessageBox::question(this, tr("Etiketleri Kaldır"), tr("Yapı ağacı ve işaretli içerik kaldırılacak; görünüm değişmez ama ekran okuyucu desteği kaybolur. Devam edilsin mi?")) != QMessageBox::Yes)
            return;
        T()->run([&] { tagging::removeTags(T()->doc()); }, tr("Etiketler kaldırıldı."));
    });
    act(QStringLiteral("sesli"), tr("Okumaya Başla"), QStringLiteral("volume-up"), [this] { readAloud(); });
    act(QStringLiteral("sesli_dur"), tr("Durdur"), QStringLiteral("stop"), [this] {
        m_speech->stop();
        showStatus(tr("Okuma durduruldu."), 2000);
    }, {}, false);
    act(QStringLiteral("sesli_duraklat"), tr("Duraklat / Devam"), QStringLiteral("pause"), [this] {
        if (m_speech->paused())
            m_speech->resume();
        else
            m_speech->pause();
    }, {}, false);
    act(QStringLiteral("merkez"), tr("Araçlar Merkezi"), QStringLiteral("th-large"), [this] { showToolsCenter(); }, {K(QStringLiteral("Ctrl+Shift+T"))}, false);
    ekle->setMenu(menu({QStringLiteral("resim"), QStringLiteral("metin_ekle_kalici"), QStringLiteral("-"), QStringLiteral("imza_gorsel"),
                        QStringLiteral("damga"), QStringLiteral("-"), QStringLiteral("filigran"), QStringLiteral("ust_alt"), QStringLiteral("sayfa_no")}));
    act(QStringLiteral("kilavuz"), tr("Kılavuz"), QStringLiteral("question-circle"), [this] { showGuide(); }, {K(Qt::Key_F1)}, false);
}

// ================================================================ dijital imza

// Ağ işlevi: curl ile GET (contentType boş) ya da POST. Windows 10+ ve Linux/macOS'ta curl hazır gelir.
static sig::HttpFn imzaAgi()
{
    return [](const QString &url, const QByteArray &govde, const QString &contentType) -> QByteArray {
        if (!url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) && !url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
            return {};
        QProcess p;
        QStringList a = {QStringLiteral("-s"), QStringLiteral("-L"), QStringLiteral("--max-time"), QStringLiteral("30")};
        if (!contentType.isEmpty())
            a << QStringLiteral("-H") << QStringLiteral("Content-Type: %1").arg(contentType) << QStringLiteral("--data-binary") << QStringLiteral("@-");
        a << url;
        p.start(QStringLiteral("curl"), a);
        if (!p.waitForStarted(5000))
            return {};
        if (!contentType.isEmpty())
            p.write(govde);
        p.closeWriteChannel();
        p.waitForFinished(35000);
        return p.readAllStandardOutput();
    };
}

static const QStringList &tsaListesi()
{
    static const QStringList l = {QStringLiteral("http://timestamp.digicert.com"), QStringLiteral("http://timestamp.sectigo.com"),
                                  QStringLiteral("http://time.certum.pl"), QStringLiteral("http://ts.ssl.com")};
    return l;
}


void MainWindow::signDocument(DocumentTab *t, int page, QRectF rect, int fieldId)
{
    if (!sig::supported()) {
        warn(this, tr("Bu derlemede dijital imza desteklenmiyor."));
        return;
    }
    if (t->doc().modified() || t->doc().path().isEmpty()) {
        if (!confirm(this, tr("İmzalamadan önce belgedeki değişiklikler kaydedilmeli. Şimdi kaydedilsin mi?")) || !save(t))
            return;
    }
    const QList<sig::CertInfo> depo = sig::storeCertificates();
    QStringList kaynaklar;
    for (const sig::CertInfo &c : depo)
        kaynaklar.append(c.displayName());
    kaynaklar.append(tr("PFX / P12 dosyası…"));
    const QString sonPfx = m_settings.value(QStringLiteral("imza/pfx")).toString();
    const QStringList tsalar = {tr("(zaman damgası yok)"), QStringLiteral("http://timestamp.digicert.com"),
                                QStringLiteral("http://timestamp.sectigo.com"), QStringLiteral("http://time.certum.pl"),
                                QStringLiteral("http://ts.ssl.com"), tr("Özel adres…")};
    const QFileInfo fi(t->doc().path());
    const QString imzaResmi = QDir(settingsDir()).filePath(QStringLiteral("imza.png"));
    QVariantMap v = askForm(this, tr("Belgeyi İmzala"),
                            {{Field::Choice, QStringLiteral("kaynak"), tr("Sertifika"), kaynaklar.value(depo.isEmpty() ? 0 : 0), kaynaklar,
                              tr("USB token / akıllı kart e-imza sertifikaları, sürücüleri kuruluysa Windows deposunda listelenir")},
                             {Field::File, QStringLiteral("pfx"), tr("PFX dosyası"), sonPfx, {tr("Sertifika (*.pfx *.p12)")}},
                             {Field::Password, QStringLiteral("parola"), tr("PFX parolası"), QString()},
                             {Field::Text, QStringLiteral("neden"), tr("Neden"), m_settings.value(QStringLiteral("imza/neden"), tr("Bu belgeyi onaylıyorum")).toString()},
                             {Field::Text, QStringLiteral("yer"), tr("Yer"), m_settings.value(QStringLiteral("imza/yer")).toString()},
                             {Field::Choice, QStringLiteral("tsa"), tr("Zaman damgası"), m_settings.value(QStringLiteral("imza/tsa"), tsalar.value(0)).toString(), tsalar},
                             {Field::Text, QStringLiteral("tsaozel"), tr("Özel zaman damgası adresi"), m_settings.value(QStringLiteral("imza/tsaozel")).toString()},
                             {Field::Choice, QStringLiteral("sertifikala"), tr("Sertifikalama (DocMDP)"), tr("Yok (onay imzası)"),
                              {tr("Yok (onay imzası)"), tr("1 — Hiçbir değişikliğe izin verme"), tr("2 — Form doldurma ve imzalamaya izin ver"),
                               tr("3 — Form doldurma, imzalama ve açıklamaya izin ver")},
                              tr("Sertifikalı belge, imzadan sonra izin verilenin dışında değiştirilirse okuyucularda uyarı verir. Yalnızca belgedeki ilk imza sertifikalama olabilir.")},
                             {Field::Check, QStringLiteral("ltv"), tr("Uzun süreli doğrulama (LTV) bilgisi ve belge zaman damgası ekle"), false,
                              {}, tr("Sertifika zinciri ve iptal yanıtları (OCSP/CRL) belgeye gömülür; imza yıllar sonra da doğrulanabilir. İnternet gerekir.")},
                             {Field::Check, QStringLiteral("resim"), tr("Kayıtlı imza resmini görünüme ekle"), QFileInfo::exists(imzaResmi)},
                             {Field::Check, QStringLiteral("dn"), tr("Sertifika ayrıntılarını göster"), false},
                             {Field::SaveFile, QStringLiteral("cikti"), tr("İmzalı dosya"), fi.absoluteDir().filePath(fi.completeBaseName() + tr("_imzali.pdf")), {tr("PDF (*.pdf)")}}},
                            tr("İmza, belgenin bu andaki hâlini korur. İmzadan sonra yapılan değişiklikler doğrulamada görünür."), 520);
    if (v.isEmpty())
        return;
    sig::SignerSource src;
    const int secim = int(kaynaklar.indexOf(v[QStringLiteral("kaynak")].toString()));
    if (secim >= 0 && secim < depo.size()) {
        src.kind = sig::SignerSource::Kind::Store;
        src.thumbprint = depo[secim].thumbprint;
    } else {
        src.kind = sig::SignerSource::Kind::PfxFile;
        src.pfxPath = v[QStringLiteral("pfx")].toString();
        src.password = v[QStringLiteral("parola")].toString();
        if (src.pfxPath.isEmpty()) {
            warn(this, tr("Bir PFX dosyası seçin ya da Koruma > Sertifika Oluştur ile yeni bir sertifika oluşturun."));
            return;
        }
        m_settings.setValue(QStringLiteral("imza/pfx"), src.pfxPath);
    }
    sig::SignOptions o;
    o.reason = v[QStringLiteral("neden")].toString();
    o.location = v[QStringLiteral("yer")].toString();
    const QString tsa = v[QStringLiteral("tsa")].toString();
    o.tsaUrl = tsa == tsalar.first() ? QString() : tsa == tsalar.last() ? v[QStringLiteral("tsaozel")].toString().trimmed() : tsa;
    o.showDn = v[QStringLiteral("dn")].toBool();
    {
        const QString sd = v[QStringLiteral("sertifikala")].toString();
        o.certify = sd.isEmpty() || sd.startsWith(tr("Yok")) ? 0 : sd.left(1).toInt();
    }
    const bool ltvIstendi = v[QStringLiteral("ltv")].toBool();
    if (v[QStringLiteral("resim")].toBool())
        o.graphic = QImage(imzaResmi);
    // Windows dışında zaman damgası curl ile alınır
    const sig::HttpFn ag = imzaAgi();
    o.tsaPost = [ag](const QString &url, const QByteArray &istek) { return ag(url, istek, QStringLiteral("application/timestamp-query")); };
    m_settings.setValue(QStringLiteral("imza/neden"), o.reason);
    m_settings.setValue(QStringLiteral("imza/yer"), o.location);
    m_settings.setValue(QStringLiteral("imza/tsa"), tsa);
    m_settings.setValue(QStringLiteral("imza/tsaozel"), v[QStringLiteral("tsaozel")].toString());

    QString cikti = v[QStringLiteral("cikti")].toString();
    if (cikti.isEmpty())
        return;
    const bool ustune = QFileInfo(cikti).absoluteFilePath() == QFileInfo(t->doc().path()).absoluteFilePath();
    const QString yazilacak = ustune ? cikti + QStringLiteral(".imza-tmp") : cikti;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        if (fieldId > 0)
            sig::signField(t->doc(), page, fieldId, src, o, yazilacak);
        else
            sig::signNew(t->doc(), page, rect, src, o, yazilacak);
    } catch (const std::exception &e) {
        QApplication::restoreOverrideCursor();
        QFile::remove(yazilacak);
        warn(this, tr("İmzalanamadı:\n%1").arg(QString::fromUtf8(e.what())));
        t->refresh();
        return;
    }
    QApplication::restoreOverrideCursor();
    QString ltvNotu;
    if (ltvIstendi) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const QString gecici = yazilacak + QStringLiteral(".ltv-tmp");
        try {
            sig::LtvReport r;
            {
                Document imzali; // kapsam dışına çıkınca dosya serbest kalır (Windows'ta yeniden adlandırma için)
                imzali.open(yazilacak);
                sig::LtvOptions lo;
                lo.http = ag;
                lo.tsaUrl = o.tsaUrl.isEmpty() ? tsaListesi().first() : o.tsaUrl;
                r = sig::addValidationInfo(imzali, lo, gecici);
            }
            QFile::remove(yazilacak);
            QFile::rename(gecici, yazilacak);
            ltvNotu = tr(" LTV: %1 sertifika, %2 OCSP, %3 CRL gömüldü; belge zaman damgası eklendi.").arg(r.certs).arg(r.ocsps).arg(r.crls);
            if (!r.warnings.isEmpty())
                ltvNotu += tr(" Uyarı: %1").arg(r.warnings.first());
        } catch (const std::exception &e) {
            QFile::remove(gecici);
            ltvNotu = tr(" LTV bilgisi eklenemedi: %1").arg(QString::fromUtf8(e.what()));
        }
        QApplication::restoreOverrideCursor();
    }
    a(QStringLiteral("el"))->trigger();
    // açık belge dosyayı tutar: önce sekmeyi kapat, sonra dosyayı yerleştir
    const int i = m_tabs->indexOf(t);
    t->doc().setModified(false);
    if (ustune) {
        m_tabs->removeTab(i);
        delete t;
        QFile::remove(cikti);
        QFile::rename(yazilacak, cikti);
    } else {
        m_tabs->removeTab(i);
        delete t;
    }
    openFile(cikti);
    showStatus(tr("Belge imzalandı: %1.%2").arg(QDir::toNativeSeparators(cikti), ltvNotu), 12000);
}

void MainWindow::verifySignatures()
{
    DocumentTab *t = tab();
    QList<sig::SigStatus> l;
    try {
        l = sig::verifyAll(t->doc());
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    if (l.isEmpty()) {
        info(this, tr("Bu belgede imza alanı yok."));
        return;
    }
    const QString rapor = sig::verificationReportHtml(t->doc(), l);
    QDialog d(this);
    d.setWindowTitle(tr("İmza Doğrulama"));
    auto *v = new QVBoxLayout(&d);
    auto *tb = new QTextBrowser;
    tb->setHtml(rapor + QStringLiteral("<p style='color:#666'>%1</p>")
                            .arg(tr("Türk e-imza sertifikalarında 'güvenilir değil' uyarısı alırsanız, sertifika sağlayıcınızın "
                                    "kök sertifikasını Windows'un 'Güvenilen Kök Sertifika Yetkilileri' deposuna yükleyin.")));
    v->addWidget(tb);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton *kaydet = bb->addButton(tr("Raporu Kaydet…"), QDialogButtonBox::ActionRole);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(kaydet, &QPushButton::clicked, &d, [&] {
        const QFileInfo fi(t->doc().path());
        const QString yol = QFileDialog::getSaveFileName(&d, tr("Doğrulama raporunu kaydet"),
                                                         fi.absoluteDir().filePath(fi.completeBaseName() + tr("_imza_raporu.html")),
                                                         tr("HTML (*.html)"));
        if (yol.isEmpty())
            return;
        QFile f(yol);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(rapor.toUtf8());
            f.close();
            QDesktopServices::openUrl(QUrl::fromLocalFile(yol));
        } else {
            warn(&d, tr("Rapor yazılamadı."));
        }
    });
    v->addWidget(bb);
    d.resize(700, 540);
    d.exec();
}

// LTV (doğrulama bilgisi + belge zaman damgası) ya da yalnızca belge zaman damgası
void MainWindow::addValidation(bool onlyTimestamp)
{
    DocumentTab *t = tab();
    if (t->doc().modified() || t->doc().path().isEmpty()) {
        if (!confirm(this, tr("Önce belgedeki değişiklikler kaydedilmeli. Şimdi kaydedilsin mi?")) || !save(t))
            return;
    }
    if (!onlyTimestamp) {
        bool imzaVar = false;
        for (const sig::SigStatus &s : sig::verifyAll(t->doc()))
            imzaVar = imzaVar || (s.isSigned && !s.isDocTimestamp);
        if (!imzaVar) {
            warn(this, tr("Belgede dijital imza yok. Önce 'Belgeyi İmzala' ile imzalayın."));
            return;
        }
    }
    const QStringList tsalar = tsaListesi() + QStringList{tr("Özel adres…")};
    const QFileInfo fi(t->doc().path());
    QVariantMap v = askForm(this, onlyTimestamp ? tr("Belge Zaman Damgası") : tr("Doğrulama Bilgisi Ekle (LTV)"),
                            {{Field::Choice, QStringLiteral("tsa"), tr("Zaman damgası sunucusu"), m_settings.value(QStringLiteral("imza/tsa_ltv"), tsalar.first()).toString(), tsalar},
                             {Field::Text, QStringLiteral("tsaozel"), tr("Özel adres"), m_settings.value(QStringLiteral("imza/tsaozel")).toString()},
                             {Field::SaveFile, QStringLiteral("cikti"), tr("Çıktı dosyası"),
                              fi.absoluteDir().filePath(fi.completeBaseName() + (onlyTimestamp ? tr("_damgali.pdf") : tr("_ltv.pdf"))), {tr("PDF (*.pdf)")}}},
                            onlyTimestamp ? tr("Belgenin bu andaki hâline görünmez bir RFC 3161 zaman damgası eklenir; belgenin o tarihte var olduğunu kanıtlar. İnternet gerekir.")
                                          : tr("İmzacının sertifika zinciri ve iptal yanıtları (OCSP/CRL) belgeye gömülür, ardından belge zaman damgası eklenir. "
                                               "Böylece imza, sertifikalar sona erdikten sonra da doğrulanabilir (PAdES-LTV). İnternet gerekir."),
                            520);
    if (v.isEmpty())
        return;
    const QString secim = v[QStringLiteral("tsa")].toString();
    const QString tsa = secim == tsalar.last() ? v[QStringLiteral("tsaozel")].toString().trimmed() : secim;
    m_settings.setValue(QStringLiteral("imza/tsa_ltv"), secim);
    const QString cikti = v[QStringLiteral("cikti")].toString();
    if (cikti.isEmpty())
        return;
    if (QFileInfo(cikti).absoluteFilePath() == fi.absoluteFilePath()) {
        warn(this, tr("Çıktı dosyası, açık belgeden farklı olmalı."));
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString not_;
    try {
        if (onlyTimestamp) {
            sig::addDocumentTimestamp(t->doc(), tsa, imzaAgi(), cikti);
            not_ = tr("Belge zaman damgası eklendi.");
        } else {
            sig::LtvOptions lo;
            lo.http = imzaAgi();
            lo.tsaUrl = tsa;
            const sig::LtvReport r = sig::addValidationInfo(t->doc(), lo, cikti);
            not_ = tr("%1 imza için %2 sertifika, %3 OCSP yanıtı, %4 CRL gömüldü; belge zaman damgası eklendi.")
                       .arg(r.signatures).arg(r.certs).arg(r.ocsps).arg(r.crls);
            if (!r.warnings.isEmpty())
                not_ += QStringLiteral("\n\n") + tr("Uyarılar:") + QStringLiteral("\n• ") + r.warnings.join(QStringLiteral("\n• "));
        }
    } catch (const std::exception &e) {
        QApplication::restoreOverrideCursor();
        QFile::remove(cikti);
        warn(this, tr("İşlem yapılamadı:\n%1").arg(QString::fromUtf8(e.what())));
        t->refresh();
        return;
    }
    QApplication::restoreOverrideCursor();
    openResult(cikti, not_);
}

void MainWindow::createCertificate()
{
    QVariantMap v = askForm(this, tr("Kendinden İmzalı Sertifika Oluştur"),
                            {{Field::Text, QStringLiteral("ad"), tr("Ad Soyad"), authorName()},
                             {Field::Text, QStringLiteral("kurum"), tr("Kuruluş"), QString()},
                             {Field::Text, QStringLiteral("eposta"), tr("E-posta"), QString()},
                             {Field::Integer, QStringLiteral("yil"), tr("Geçerlilik (yıl)"), 3, {}, {}, 1, 30},
                             {Field::Password, QStringLiteral("p1"), tr("Parola"), QString()},
                             {Field::Password, QStringLiteral("p2"), tr("Parola (tekrar)"), QString()},
                             {Field::SaveFile, QStringLiteral("yol"), tr("Kayıt yeri"), QDir(settingsDir(QStringLiteral("sertifikalar"))).filePath(QStringLiteral("imza.pfx")), {tr("Sertifika (*.pfx)")}}},
                            tr("Kendinden imzalı sertifika kişisel ve kurum içi kullanım içindir; yasal geçerliliği olan nitelikli "
                               "elektronik imza için e-imza sağlayıcınızın USB token sertifikasını kullanın."), 480);
    if (v.isEmpty())
        return;
    if (v[QStringLiteral("p1")].toString() != v[QStringLiteral("p2")].toString()) {
        warn(this, tr("Parolalar aynı değil."));
        return;
    }
    if (v[QStringLiteral("p1")].toString().size() < 4) {
        warn(this, tr("Parola en az 4 karakter olmalı."));
        return;
    }
    const QString yol = v[QStringLiteral("yol")].toString();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        sig::createSelfSigned(yol, v[QStringLiteral("p1")].toString(), v[QStringLiteral("ad")].toString(), v[QStringLiteral("kurum")].toString(),
                              v[QStringLiteral("eposta")].toString(), v[QStringLiteral("yil")].toInt());
    } catch (const std::exception &e) {
        QApplication::restoreOverrideCursor();
        warn(this, tr("Sertifika oluşturulamadı:\n%1").arg(QString::fromUtf8(e.what())));
        return;
    }
    QApplication::restoreOverrideCursor();
    m_settings.setValue(QStringLiteral("imza/pfx"), yol);
    openResult(yol, tr("Sertifika oluşturuldu. 'Belgeyi İmzala' penceresinde bu dosyayı ve parolasını kullanın."));
}

// ================================================================ OCR ve karşılaştırma

void MainWindow::runOcr()
{
    DocumentTab *t = tab();
    if (!convert::ocrAvailable()) {
        warn(this, tr("Bu derlemede OCR yok (MuPDF Tesseract olmadan derlenmiş)."));
        return;
    }
    const QString veri = tessdataDir();
    if (veri.isEmpty()) {
        const QString hedef = settingsDir(QStringLiteral("tessdata"));
        QMessageBox kutu(this);
        kutu.setIcon(QMessageBox::Information);
        kutu.setWindowTitle(tr("OCR dil verisi"));
        kutu.setText(tr("OCR için Tesseract dil dosyaları gerekli (tur.traineddata ve eng.traineddata)."));
        kutu.setInformativeText(tr("Dosyaları tessdata_fast deposundan indirip şu klasöre koyun:\n%1").arg(QDir::toNativeSeparators(hedef)));
        QPushButton *indir = kutu.addButton(tr("İndirme Sayfasını Aç"), QMessageBox::ActionRole);
        QPushButton *klasor = kutu.addButton(tr("Klasörü Aç"), QMessageBox::ActionRole);
        kutu.addButton(QMessageBox::Close);
        kutu.exec();
        if (kutu.clickedButton() == indir)
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/tesseract-ocr/tessdata_fast")));
        else if (kutu.clickedButton() == klasor)
            QDesktopServices::openUrl(QUrl::fromLocalFile(hedef));
        return;
    }
    QStringList diller = {tr("Türkçe + İngilizce"), tr("Türkçe"), tr("İngilizce")};
    QVariantMap v = askForm(this, tr("OCR — Metin Tanıma"),
                            {{Field::Choice, QStringLiteral("dil"), tr("Dil"), diller.value(0), diller},
                             {Field::Integer, QStringLiteral("dpi"), tr("Tarama çözünürlüğü (DPI)"), 300, {}, {}, 100, 600},
                             {Field::Check, QStringLiteral("atla"), tr("Zaten metni olan sayfaları atla"), true},
                             {Field::Check, QStringLiteral("iyi"), tr("Önce taramayı iyileştir (eğrilik, leke, gölge; sayfa siyah-beyaz resim olur)"), false},
                             sayfaAlani()},
                            tr("Sayfalara görünmez bir metin katmanı eklenir: görünüm değişmez, metin aranabilir ve kopyalanabilir olur."));
    if (v.isEmpty())
        return;
    const QString dil = v[QStringLiteral("dil")].toString() == diller[1] ? QStringLiteral("tur")
                        : v[QStringLiteral("dil")].toString() == diller[2] ? QStringLiteral("eng") : QStringLiteral("tur+eng");
    if (dil.contains(QLatin1String("tur")) && !QFileInfo::exists(QDir(veri).filePath(QStringLiteral("tur.traineddata")))) {
        warn(this, tr("Türkçe dil dosyası (tur.traineddata) bulunamadı:\n%1").arg(QDir::toNativeSeparators(veri)));
        return;
    }
    QList<int> sayfalar = askPages(v);
    if (v[QStringLiteral("atla")].toBool()) {
        QList<int> l;
        for (int s : sayfalar)
            if (t->doc().pageText(s).trimmed().size() < 20)
                l.append(s);
        if (l.isEmpty()) {
            info(this, tr("Seçilen sayfaların hepsinde zaten metin var."));
            return;
        }
        sayfalar = l;
    }
    if (v[QStringLiteral("iyi")].toBool()) {
        scan::EnhanceOptions eo;
        eo.mode = scan::EnhanceOptions::Mode::Gray;
        const int idpi = v[QStringLiteral("dpi")].toInt();
        if (!runWithProgress(tr("Sayfalar iyileştiriliyor…"), [&](auto &p) { scan::enhancePages(t->doc(), sayfalar, idpi, eo, p); })) {
            t->refresh();
            return;
        }
        t->refresh();
    }
    int n = 0;
    if (runWithProgress(tr("Metin tanınıyor (%1 sayfa)…").arg(sayfalar.size()), [&](auto &p) {
            n = convert::ocrPages(t->doc(), sayfalar, dil, veri, v[QStringLiteral("dpi")].toInt(), p);
        })) {
        t->refresh();
        showStatus(tr("OCR tamamlandı: %1 sayfaya metin katmanı eklendi.").arg(n), 7000);
    } else {
        t->refresh();
    }
}

void MainWindow::compareDocuments()
{
    DocumentTab *t = tab();
    const QString eski = QFileDialog::getOpenFileName(this, tr("Karşılaştırılacak ESKİ sürümü seçin"), QFileInfo(t->doc().path()).absolutePath(),
                                                      tr("PDF (*.pdf)"));
    if (eski.isEmpty())
        return;
    Document eskiBelge;
    eskiBelge.setJournalEnabled(false);
    try {
        eskiBelge.open(eski);
        if (eskiBelge.needsPassword()) {
            bool ok = false;
            const QString p = askPassword(this, QFileInfo(eski).fileName(), &ok);
            if (!ok || !eskiBelge.authenticate(p))
                return;
        }
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    auto *sonuc = new DocumentTab;
    try {
        sonuc->openBuffer(t->doc().toBytes(), tr("Karşılaştırma - %1").arg(t->suggestedName()), true);
    } catch (const std::exception &e) {
        delete sonuc;
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    QList<convert::PageDiff> farklar;
    if (!runWithProgress(tr("Karşılaştırılıyor…"), [&](auto &) { farklar = convert::compareDocuments(eskiBelge, sonuc->doc()); })) {
        delete sonuc;
        return;
    }
    addDocumentTab(sonuc);
    int eklenen = 0, silinen = 0, sayfa = 0;
    for (const auto &f : farklar) {
        eklenen += f.inserted;
        silinen += f.deleted;
        if (f.inserted || f.deleted)
            ++sayfa;
    }
    m_dockComments->show();
    info(this, sayfa == 0 ? tr("Metin farkı bulunamadı.")
                          : tr("%1 sayfada fark var: %2 sözcük eklenmiş, %3 sözcük silinmiş.\n\n"
                               "Eklenenler yeşil vurgulandı; silinenler sayfa başındaki notlarda. Yorumlar panelinden gezinebilirsiniz.")
                                .arg(sayfa).arg(eklenen).arg(silinen));
}

void MainWindow::readAloud()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    if (!m_speech->available()) {
        warn(this, tr("Bu sistemde konuşma motoru bulunamadı.%1").arg(
#ifdef _WIN32
            QString()
#else
            tr("\nespeak-ng paketini kurun.")
#endif
                ));
        return;
    }
    QString metin = t->doc().pageText(t->currentPage()).simplified();
    if (metin.isEmpty()) {
        showStatus(tr("Bu sayfada okunacak metin yok (taranmış sayfalar için önce OCR)."), 5000);
        return;
    }
    disconnect(m_speech, &Speech::finished, this, nullptr);
    // sayfa bitince sonraki sayfaya geç
    connect(m_speech, &Speech::finished, this, [this] {
        DocumentTab *tt = tab();
        if (!tt || tt->currentPage() + 1 >= tt->doc().pageCount())
            return;
        tt->goTo(tt->currentPage() + 1);
        const QString sonraki = tt->doc().pageText(tt->currentPage()).simplified();
        if (!sonraki.isEmpty())
            m_speech->speak(sonraki);
    });
    m_speech->speak(metin);
    showStatus(tr("Sayfa %1 okunuyor… (Durdurmak için: Görünüm > Durdur)").arg(t->currentPage() + 1), 5000);
}

// ================================================================ Araçlar Merkezi ve kılavuz

void MainWindow::showToolsCenter()
{
    struct Kat { QString ad; QStringList ids; };
    const QList<Kat> kategoriler = {
        {tr("Düzenle"), {"metin_duzenle", "paragraf_duzenle", "bul_degistir", "resim", "metin_ekle_kalici", "nesne_sec", "nesne_duzenle"}},
        {tr("Sayfalar"), {"birlestir_e", "bol", "nup", "kitapcik", "poster", "sayfa_sil", "sayfa_cikar", "sayfa_tasi", "sayfa_cogalt", "sayfa_degistir", "yinelenen_bul", "ters", "sayfa_saga", "kirp", "boyutlandir", "kenar_ekle"}},
        {tr("Dönüştür"), {"aktar_word", "aktar_excel", "aktar_ppt", "aktar_resim", "aktar_metin", "aktar_html", "aktar_md", "aktar_pdfa", "aktar_resimler", "olustur", "panodan_pdf"}},
        {tr("İyileştir"), {"optimize", "resim_sikistir", "rasterlestir", "gri", "onar", "tara", "tarama_iyilestir", "ocr", "toplu"}},
        {tr("İşaretle"), {"filigran", "arkaplan", "ust_alt", "sayfa_no", "bates", "damga", "imza_gorsel", "barkod", "ek_ekle"}},
        {tr("Güvenlik"), {"parola", "parola_kaldir", "dijital_imza", "dogrula", "ltv_ekle", "zaman_damgasi", "sertifika", "karart", "karart_ara", "karart_uygula", "meta_temizle"}},
        {tr("Formlar"), {"alan_metin", "alan_onay", "alan_secenek", "alan_acilir", "alan_tarih", "alan_imza", "form_doldur", "form_disa", "form_ice", "form_duz", "alan_betik", "sekme_sirasi", "belge_js"}},
        {tr("İnceleme"), {"yorumlar_panel", "yorum_ozet", "karsilastir", "gorsel_karsilastir", "yazim", "sozcuk", "erisim_denetim", "etiketle", "sekil_alt", "sesli", "icindekiler", "yer_imi_oto"}},
    };
    QDialog d(this);
    d.setWindowTitle(tr("Araçlar Merkezi"));
    auto *v = new QVBoxLayout(&d);
    auto *ust = new QHBoxLayout;
    auto *ara = new QLineEdit;
    ara->setPlaceholderText(tr("Araç ara… (ör. birleştir, word, imza)"));
    ara->setClearButtonEnabled(true);
    auto *kat = new QComboBox;
    kat->addItem(tr("Tümü"));
    for (const Kat &k : kategoriler)
        kat->addItem(k.ad);
    ust->addWidget(ara, 1);
    ust->addWidget(kat);
    v->addLayout(ust);
    auto *liste = new QListWidget;
    liste->setViewMode(QListView::IconMode);
    liste->setIconSize(QSize(34, 34));
    liste->setGridSize(QSize(136, 104));
    liste->setTextElideMode(Qt::ElideNone);
    liste->setResizeMode(QListView::Adjust);
    liste->setMovement(QListView::Static);
    liste->setWordWrap(true);
    liste->setSpacing(4);
    for (const Kat &k : kategoriler)
        for (const QString &id : k.ids) {
            QAction *x = m_actions.value(id);
            if (!x)
                continue;
            auto *it = new QListWidgetItem(x->icon(), x->text().remove(QLatin1Char('&')));
            it->setData(Qt::UserRole, id);
            it->setData(Qt::UserRole + 1, k.ad);
            it->setToolTip(x->toolTip());
            it->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            it->setSizeHint(QSize(128, 96));
            liste->addItem(it);
        }
    auto suz = [=] {
        const QString s = ara->text().trimmed();
        for (int i = 0; i < liste->count(); ++i) {
            QListWidgetItem *it = liste->item(i);
            const bool katUygun = kat->currentIndex() == 0 || it->data(Qt::UserRole + 1).toString() == kat->currentText();
            const bool metinUygun = s.isEmpty() || it->text().contains(s, Qt::CaseInsensitive) || it->toolTip().contains(s, Qt::CaseInsensitive);
            it->setHidden(!(katUygun && metinUygun));
        }
    };
    connect(ara, &QLineEdit::textChanged, &d, suz);
    connect(kat, &QComboBox::currentIndexChanged, &d, suz);
    QString secilen;
    connect(liste, &QListWidget::itemActivated, &d, [&](QListWidgetItem *it) {
        secilen = it->data(Qt::UserRole).toString();
        d.accept();
    });
    v->addWidget(liste, 1);
    d.resize(860, 560);
    ara->setFocus();
    if (d.exec() != QDialog::Accepted || secilen.isEmpty())
        return;
    QAction *x = m_actions.value(secilen);
    if (!x)
        return;
    if (!x->isEnabled()) {
        showStatus(tr("Bu araç için önce bir PDF açın."), 4000);
        return;
    }
    if (x->menu())
        x->menu()->exec(QCursor::pos());
    else
        x->trigger();
}

void MainWindow::showGuide()
{
    QDialog d(this);
    d.setWindowTitle(tr("PDF Atölyesi Kılavuzu"));
    auto *v = new QVBoxLayout(&d);
    auto *tb = new QTextBrowser;
    tb->setOpenExternalLinks(true);
    QFile f(QStringLiteral(":/kilavuz.html"));
    if (f.open(QIODevice::ReadOnly))
        tb->setHtml(QString::fromUtf8(f.readAll()));
    v->addWidget(tb);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    d.resize(820, 640);
    d.exec();
}

} // namespace pa::ui

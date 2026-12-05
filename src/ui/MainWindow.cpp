#include "ui/MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QLocale>
#include <QPageLayout>
#include <QRegularExpression>
#include <QSet>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "core/PageOps.h"
#include "ui/Backstage.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"
#include "ui/Panels.h"
#include "ui/SidePanels.h"
#include "ui/QuickBar.h"
#include "ui/Ribbon.h"
#include "ui/StartPage.h"
#include "ui/Theme.h"

namespace pa::ui {

namespace {
const QString AD = QStringLiteral("PDF Atölyesi");
const QString ACILABILIR = QObject::tr(
    "PDF ve desteklenen dosyalar (*.pdf *.xps *.oxps *.epub *.cbz *.fb2 *.mobi *.svg *.png *.jpg *.jpeg "
    "*.bmp *.gif *.tif *.tiff *.webp *.txt);;PDF (*.pdf);;Tüm dosyalar (*)");
} // namespace

MainWindow::MainWindow()
{
    setWindowTitle(AD);
    setWindowIcon(QIcon(QStringLiteral(":/app.png")));
    resize(1400, 900);
    setAcceptDrops(true);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks);

    auto *dis = new QWidget;
    auto *dv = new QVBoxLayout(dis);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(0);
    m_quick = new QuickBar;
    dv->addWidget(m_quick);
    m_stack = new QStackedWidget;
    dv->addWidget(m_stack, 1);

    auto *merkez = new QWidget;
    auto *v = new QVBoxLayout(merkez);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_ribbon = new Ribbon;
    v->addWidget(m_ribbon);

    m_findBar = new QWidget;
    m_findBar->setObjectName(QStringLiteral("bulCubugu"));
    m_findBar->setAttribute(Qt::WA_StyledBackground, true);
    auto *bh = new QHBoxLayout(m_findBar);
    bh->setContentsMargins(8, 3, 8, 3);
    bh->addWidget(new QLabel(tr("Bul:")));
    m_findEdit = new QLineEdit;
    m_findEdit->setPlaceholderText(tr("Belgede ara… (Enter: sonraki, Shift+Enter: önceki)"));
    m_findEdit->setClearButtonEnabled(true);
    m_findEdit->setFixedWidth(340);
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this] {
        if (tab())
            tab()->find(m_findEdit->text(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    bh->addWidget(m_findEdit);
    v->addWidget(m_findBar);
    m_findBar->hide();

    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int i) { closeTab(i); });
    v->addWidget(m_tabs, 1);
    m_stack->addWidget(merkez);

    m_backstage = new Backstage;
    m_backstage->recentFiles = [this] { return recentFiles(); };
    m_backstage->pinnedFiles = [this] { return pinnedFiles(); };
    m_backstage->setPinned = [this](const QString &y, bool s) { setPinned(y, s); };
    m_backstage->removeRecent = [this](const QString &y) { addRecent(y, true); };
    connect(m_backstage, &Backstage::back, this, &MainWindow::showMain);
    connect(m_backstage, &Backstage::command, this, &MainWindow::handleCommand);
    connect(m_backstage, &Backstage::openFile, this, &MainWindow::openFile);
    m_stack->addWidget(m_backstage);
    setCentralWidget(dis);

    m_start = new StartPage;
    connect(m_start, &StartPage::command, this, &MainWindow::handleCommand);
    connect(m_start, &StartPage::openFile, this, &MainWindow::openFile);
    m_tabs->addTab(m_start, icon(QStringLiteral("home")), tr("Başlangıç"));
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);

    m_thumbs = new ThumbnailPanel;
    m_bookmarks = new BookmarkPanel;
    m_dockThumbs = new QDockWidget(tr("Sayfalar"), this);
    m_dockThumbs->setObjectName(QStringLiteral("dock_sayfalar"));
    m_dockThumbs->setWidget(m_thumbs);
    m_dockThumbs->setMinimumWidth(205);
    m_dockBookmarks = new QDockWidget(tr("Yer İmleri"), this);
    m_dockBookmarks->setObjectName(QStringLiteral("dock_yerimleri"));
    m_dockBookmarks->setWidget(m_bookmarks);
    addDockWidget(Qt::LeftDockWidgetArea, m_dockThumbs);
    addDockWidget(Qt::LeftDockWidgetArea, m_dockBookmarks);
    tabifyDockWidget(m_dockThumbs, m_dockBookmarks);
    m_dockThumbs->raise();
    m_comments = new CommentsPanel;
    m_dockComments = new QDockWidget(tr("Yorumlar"), this);
    m_dockComments->setObjectName(QStringLiteral("dock_yorumlar"));
    m_dockComments->setWidget(m_comments);
    m_dockComments->setMinimumWidth(260);
    addDockWidget(Qt::RightDockWidgetArea, m_dockComments);
    m_dockComments->hide();
    m_dockThumbs->toggleViewAction()->setIcon(icon(QStringLiteral("copy")));
    m_dockBookmarks->toggleViewAction()->setIcon(icon(QStringLiteral("bookmark")));

    // durum çubuğu
    m_hint = new QLabel;
    statusBar()->addWidget(m_hint, 1);
    statusBar()->addPermanentWidget(new QLabel(tr("Sayfa")));
    m_pageSpin = new QSpinBox;
    m_pageSpin->setMinimum(1);
    m_pageSpin->setKeyboardTracking(false);
    connect(m_pageSpin, &QSpinBox::valueChanged, this, [this](int n) { if (tab()) tab()->goTo(n - 1); });
    statusBar()->addPermanentWidget(m_pageSpin);
    m_pageTotal = new QLabel(QStringLiteral("/ 0"));
    statusBar()->addPermanentWidget(m_pageTotal);
    m_zoomLabel = new QLabel;
    m_zoomLabel->setMinimumWidth(50);
    statusBar()->addPermanentWidget(m_zoomLabel);

    buildActions();
    buildRibbon();
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    m_thumbs->fillContextMenu = [this](QMenu &m) {
        for (const char *k : {"sayfa_sola", "sayfa_saga", "sayfa_sil", "sayfa_cikar", "sayfa_cogalt", "bos_sayfa",
                              "pdf_ekle"})
            m.addAction(a(QString::fromLatin1(k)));
    };

    restoreGeometry(m_settings.value(QStringLiteral("geometri")).toByteArray());
    restoreState(m_settings.value(QStringLiteral("durum")).toByteArray());
    m_start->setRecent(recentFiles());
    onTabChanged();
    if (m_settings.value(QStringLiteral("oturum_ac"), false).toBool())
        QTimer::singleShot(300, this, &MainWindow::restoreSession);
}

// ---------------------------------------------------------------- sekmeler

DocumentTab *MainWindow::tab() const
{
    return qobject_cast<DocumentTab *>(m_tabs->currentWidget());
}

DocumentTab *MainWindow::addDocumentTab(DocumentTab *t)
{
    connect(t, &DocumentTab::changed, this, [this, t] { onDocumentChanged(t); });
    connect(t, &DocumentTab::pageChanged, this, [this, t](int n) { onPageChanged(t, n); });
    connect(t, &DocumentTab::status, this, &MainWindow::showStatus);
    connect(t->view(), &PageView::zoomChanged, this, [this] { updateState(); });
    t->selectedPages = [this] { return selectedPages(); };
    connectCommentTab(t);
    t->pendingImage = [this] { return m_pendingImage; };
    t->signRequest = [this, t](int page, QRectF rect, int fieldId) { signDocument(t, page, rect, fieldId); };
    QString varsayilan = m_settings.value(QStringLiteral("varsayilan_duzen")).toString();
    if (varsayilan == QLatin1String("tek"))
        t->view()->setLayout(PageView::Layout::Single);
    else if (varsayilan == QLatin1String("iki"))
        t->view()->setLayout(PageView::Layout::TwoUp);
    QString zoom = m_settings.value(QStringLiteral("varsayilan_zoom"), QStringLiteral("genislik")).toString();
    t->view()->setFit(zoom == QLatin1String("sayfa") ? PageView::Fit::Page : PageView::Fit::Width);
    if (zoom == QLatin1String("100"))
        t->view()->setZoom(96.0 / 72.0);
    int i = m_tabs->addTab(t, icon(QStringLiteral("file-pdf"), QColor(0xe5, 0x53, 0x3d)), t->title());
    m_tabs->setTabToolTip(i, QDir::toNativeSeparators(t->doc().path()));
    m_tabs->setCurrentIndex(i);
    return t;
}

void MainWindow::onTabChanged()
{
    DocumentTab *t = tab();
    for (QAction *x : m_docActions)
        x->setEnabled(t != nullptr);
    // Başlangıç sekmesinde yan panelleri gizle
    QList<QDockWidget *> docklar = {m_dockThumbs, m_dockBookmarks, m_dockComments, m_dockProps, m_dockAttach, m_dockLayers};
    if (!t && !m_docksHidden) {
        m_dockState.clear();
        for (auto *d : docklar) {
            m_dockState.append(!d->isHidden());
            d->hide();
        }
        m_docksHidden = true;
    } else if (t && m_docksHidden) {
        for (int i = 0; i < docklar.size(); ++i)
            docklar[i]->setVisible(m_dockState.value(i, i == 0));
        m_docksHidden = false;
    }
    m_thumbs->setTab(t);
    m_bookmarks->setTab(t);
    m_comments->setTab(t);
    m_props->setTab(t);
    m_attach->setTab(t);
    m_layers->setTab(t);
    if (t) {
        PageView *v = t->view();
        a(QStringLiteral("koyu_sayfa"))->setChecked(v->invert());
        a(QStringLiteral("yorum_goster"))->setChecked(v->showAnnotations());
        const char *duzen = v->layout() == PageView::Layout::Single ? "duzen_tek"
                            : v->layout() == PageView::Layout::TwoUp ? "duzen_iki" : "duzen_kesintisiz";
        a(QString::fromLatin1(duzen))->setChecked(true);
        // seçili aracı yeni sekmeye uygula
        if (QAction *secili = m_toolGroup->checkedAction())
            secili->trigger();
    }
    updateState();
}

void MainWindow::onDocumentChanged(DocumentTab *t)
{
    int i = m_tabs->indexOf(t);
    if (i >= 0) {
        m_tabs->setTabText(i, t->title());
        m_tabs->setTabToolTip(i, QDir::toNativeSeparators(t->doc().path()));
    }
    if (t == tab()) {
        m_thumbs->refresh();
        m_bookmarks->refresh();
        m_comments->refresh();
        m_attach->refresh();
        m_layers->refresh();
        syncFormatWidgets();
        updateState();
    }
}

void MainWindow::onPageChanged(DocumentTab *t, int page)
{
    if (t != tab())
        return;
    m_thumbs->markPage(page);
    for (QSpinBox *s : {m_pageSpin, m_goSpin}) {
        QSignalBlocker b(s);
        s->setValue(page + 1);
    }
}

void MainWindow::updateState()
{
    DocumentTab *t = tab();
    QString baslik = t ? t->title() + QStringLiteral(" — ") + AD : AD;
    setWindowTitle(baslik);
    m_quick->setTitle(baslik);
    if (!t || !t->doc().isOpen()) {
        m_pageSpin->setEnabled(false);
        m_pageTotal->setText(QStringLiteral("/ 0"));
        m_zoomLabel->clear();
        return;
    }
    const int n = t->doc().pageCount();
    for (QSpinBox *s : {m_pageSpin, m_goSpin}) {
        QSignalBlocker b(s);
        s->setEnabled(true);
        s->setMaximum(n);
        s->setValue(t->currentPage() + 1);
    }
    m_pageTotal->setText(QStringLiteral("/ %1").arg(n));
    const QString z = QStringLiteral("%%1").arg(qRound(t->view()->zoom() * 100));
    m_zoomLabel->setText(z);
    m_zoomBox->setEditText(z);
    Document &d = t->doc();
    a(QStringLiteral("geri"))->setEnabled(d.canUndo());
    a(QStringLiteral("ileri"))->setEnabled(d.canRedo());
    a(QStringLiteral("geri"))->setToolTip(d.canUndo() ? tr("Geri al: %1 (Ctrl+Z)").arg(d.undoName()) : tr("Geri al"));
    a(QStringLiteral("ileri"))->setToolTip(d.canRedo() ? tr("Yinele: %1 (Ctrl+Y)").arg(d.redoName()) : tr("Yinele"));
}

void MainWindow::showStatus(const QString &text, int ms) { statusBar()->showMessage(text, ms); }

void MainWindow::showBackstage()
{
    m_backstage->showPage(tab() != nullptr);
    if (!m_docksHidden) {
        m_dockState = {!m_dockThumbs->isHidden(), !m_dockBookmarks->isHidden()};
        m_dockThumbs->hide();
        m_dockBookmarks->hide();
        m_docksHidden = true;
    }
    m_stack->setCurrentIndex(1);
}

void MainWindow::showMain()
{
    if (m_stack->currentIndex() == 1) {
        m_stack->setCurrentIndex(0);
        if (tab() && m_docksHidden) {
            m_dockThumbs->setVisible(m_dockState.value(0, true));
            m_dockBookmarks->setVisible(m_dockState.value(1, false));
            m_docksHidden = false;
        }
    }
}

void MainWindow::handleCommand(const QString &id)
{
    if (id.startsWith(QLatin1String("goster:"))) {
        revealInFolder(id.mid(7));
        return;
    }
    static const QHash<QString, QString> esle = {
        {QStringLiteral("ac"), QStringLiteral("ac")}, {QStringLiteral("ac_diyalog"), QStringLiteral("ac")},
        {QStringLiteral("optimize"), QStringLiteral("optimize")}, {QStringLiteral("geri_al"), QStringLiteral("geri")},
        {QStringLiteral("baslangic"), QStringLiteral("baslangic")},
    };
    const QString k = esle.value(id, id);
    if (k == QLatin1String("oturum")) {
        restoreSession();
    } else if (k == QLatin1String("birlestir_yeni")) {
        QStringList yollar = QFileDialog::getOpenFileNames(this, tr("Birleştirilecek dosyalar (sırayla)"), QString(), ACILABILIR);
        if (yollar.size() < 1)
            return;
        auto *t = new DocumentTab;
        t->createNew(1, QSizeF(595.28, 841.89));
        bool ok = t->run([&] {
            for (const QString &y : yollar)
                pages::insertFromFile(t->doc(), y, -1);
            pages::remove(t->doc(), {0});
        });
        if (ok) {
            t->setProperty("oneri", tr("Birlestirilmis.pdf"));
            addDocumentTab(t);
        } else {
            delete t;
        }
    } else if (QAction *x = a(k)) {
        if (x->isEnabled())
            x->trigger();
        else
            showStatus(x->toolTip(), 6000);
    }
}

// ---------------------------------------------------------------- dosya

void MainWindow::openDialog()
{
    QStringList yollar = QFileDialog::getOpenFileNames(this, tr("Aç"), m_settings.value(QStringLiteral("son_klasor")).toString(), ACILABILIR);
    for (const QString &y : yollar)
        openFile(y);
}

void MainWindow::openFile(const QString &path)
{
    const QString yol = QFileInfo(path).absoluteFilePath();
    if (!QFileInfo::exists(yol)) {
        warn(this, tr("Dosya bulunamadı:\n%1").arg(QDir::toNativeSeparators(yol)));
        addRecent(yol, true);
        return;
    }
    for (int i = 1; i < m_tabs->count(); ++i)
        if (auto *t = qobject_cast<DocumentTab *>(m_tabs->widget(i)))
            if (QFileInfo(t->doc().path()) == QFileInfo(yol)) {
                m_tabs->setCurrentIndex(i);
                return;
            }
    auto *t = new DocumentTab;
    if (!t->open(yol)) {
        delete t;
        return;
    }
    addDocumentTab(t);
    if (!t->doc().modified()) {
        addRecent(yol);
        m_settings.setValue(QStringLiteral("son_klasor"), QFileInfo(yol).absolutePath());
    }
    showStatus(tr("%1 açıldı — %2 sayfa").arg(QFileInfo(yol).fileName()).arg(t->doc().pageCount()), 4000);
}

void MainWindow::newDocument()
{
    QVariantMap d = askForm(this, tr("Yeni boş PDF"),
                            {{Field::Integer, QStringLiteral("sayfa"), tr("Sayfa sayısı"), 1, {}, {}, 1, 1000},
                             {Field::Choice, QStringLiteral("boyut"), tr("Sayfa boyutu"), QStringLiteral("A4"),
                              {QStringLiteral("A4"), QStringLiteral("A3"), QStringLiteral("A5"), QStringLiteral("Letter")}},
                             {Field::Check, QStringLiteral("yatay"), tr("Yatay"), false}});
    if (d.isEmpty())
        return;
    static const QHash<QString, QSizeF> boyut = {{QStringLiteral("A4"), {595.28, 841.89}}, {QStringLiteral("A3"), {841.89, 1190.55}},
                                                 {QStringLiteral("A5"), {419.53, 595.28}}, {QStringLiteral("Letter"), {612, 792}}};
    QSizeF s = boyut.value(d[QStringLiteral("boyut")].toString());
    if (d[QStringLiteral("yatay")].toBool())
        s.transpose();
    auto *t = new DocumentTab;
    t->createNew(d[QStringLiteral("sayfa")].toInt(), s);
    addDocumentTab(t);
}

void MainWindow::createFromFiles()
{
    QStringList yollar = QFileDialog::getOpenFileNames(
        this, tr("PDF'ye dönüştürülecek dosyalar"), QString(),
        tr("Desteklenen (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff *.webp *.txt *.xps *.epub *.svg *.cbz *.fb2)"));
    if (yollar.isEmpty())
        return;
    auto *t = new DocumentTab;
    t->createNew(1, QSizeF(595.28, 841.89));
    bool ok = t->run([&] {
        for (const QString &y : yollar)
            pages::insertFromFile(t->doc(), y, -1);
        pages::remove(t->doc(), {0});
    });
    if (!ok) {
        delete t;
        return;
    }
    t->setProperty("oneri", yollar.size() == 1 ? QFileInfo(yollar[0]).completeBaseName() + ".pdf" : tr("Belge.pdf"));
    addDocumentTab(t);
}

bool MainWindow::save(DocumentTab *t)
{
    if (!t)
        return false;
    if (t->doc().path().isEmpty())
        return saveAs(t);
    try {
        SaveOptions o;
        // imzalı belgelerde artımlı kayıt imzaları korur
        o.incremental = t->property("imzali").toBool();
        t->doc().save(t->doc().path(), o);
    } catch (const std::exception &e) {
        warn(this, tr("Kaydedilemedi:\n%1\n\nDosya başka bir programda açık olabilir; 'Farklı Kaydet' deneyin.")
                       .arg(QString::fromUtf8(e.what())));
        return false;
    }
    onDocumentChanged(t);
    addRecent(t->doc().path());
    showStatus(tr("Kaydedildi."), 3000);
    return true;
}

bool MainWindow::saveAs(DocumentTab *t)
{
    if (!t)
        return false;
    QString oneri = t->doc().path().isEmpty()
                        ? QDir(m_settings.value(QStringLiteral("son_klasor"), QDir::homePath()).toString()).filePath(t->suggestedName())
                        : t->doc().path();
    QString y = QFileDialog::getSaveFileName(this, tr("Farklı Kaydet"), oneri, tr("PDF (*.pdf)"));
    if (y.isEmpty())
        return false;
    if (!y.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
        y += QStringLiteral(".pdf");
    try {
        t->doc().save(y);
    } catch (const std::exception &e) {
        warn(this, tr("Kaydedilemedi:\n%1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    onDocumentChanged(t);
    addRecent(y);
    showStatus(tr("Kaydedildi."), 3000);
    return true;
}

void MainWindow::saveOptimized()
{
    DocumentTab *t = tab();
    QString temel = t->doc().path().isEmpty() ? QDir::home().filePath(QStringLiteral("Belge")) : t->doc().path().chopped(4);
    QString y = QFileDialog::getSaveFileName(this, tr("Optimize edilmiş kopyayı kaydet"), temel + tr("_optimize.pdf"), tr("PDF (*.pdf)"));
    if (y.isEmpty())
        return;
    try {
        const qint64 once = QFileInfo(t->doc().path()).size();
        // kopya üzerinden kaydet: açık belgenin yolu değişmesin
        Document kopya;
        kopya.openFromBuffer(t->doc().toBytes(), y);
        SaveOptions o;
        o.garbage = true;
        o.compress = true;
        kopya.save(y, o);
        info(this, tr("Kaydedildi: %1\nBoyut: %2 KB → %3 KB")
                       .arg(QFileInfo(y).fileName()).arg(once / 1024).arg(QFileInfo(y).size() / 1024));
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
    }
}

bool MainWindow::closeTab(int index)
{
    auto *t = qobject_cast<DocumentTab *>(m_tabs->widget(index));
    if (!t)
        return true;
    if (t->doc().modified()) {
        m_tabs->setCurrentIndex(index);
        auto c = QMessageBox::question(this, AD, tr("'%1' içindeki değişiklikler kaydedilsin mi?").arg(t->suggestedName()),
                                       QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (c == QMessageBox::Cancel || (c == QMessageBox::Save && !save(t)))
            return false;
    }
    m_tabs->removeTab(index);
    t->deleteLater();
    return true;
}

bool MainWindow::closeAll()
{
    for (int i = m_tabs->count() - 1; i > 0; --i)
        if (!closeTab(i))
            return false;
    return true;
}

void MainWindow::printDocument()
{
    DocumentTab *t = tab();
    QPrinter yazici(QPrinter::HighResolution);
    QPrintDialog dlg(&yazici, this);
    dlg.setMinMax(1, t->doc().pageCount());
    dlg.setOption(QAbstractPrintDialog::PrintPageRange, true);
    dlg.setOption(QAbstractPrintDialog::PrintCurrentPage, true);
    if (dlg.exec() != QDialog::Accepted)
        return;
    int bas = 0, son = t->doc().pageCount() - 1;
    if (yazici.printRange() == QPrinter::PageRange) {
        bas = yazici.fromPage() - 1;
        son = yazici.toPage() - 1;
    } else if (yazici.printRange() == QPrinter::CurrentPage) {
        bas = son = t->currentPage();
    }
    QPainter p;
    if (!p.begin(&yazici)) {
        warn(this, tr("Yazıcı başlatılamadı."));
        return;
    }
    const double dpi = qMin(yazici.resolution(), 300);
    for (int n = bas; n <= son; ++n) {
        if (n > bas)
            yazici.newPage();
        QImage img = t->doc().render(n, dpi / 72.0, t->view()->showAnnotations());
        QRect alan = p.viewport();
        QSize boyut = img.size().scaled(alan.size(), Qt::KeepAspectRatio);
        p.drawImage(QRect(alan.x() + (alan.width() - boyut.width()) / 2, alan.y(), boyut.width(), boyut.height()), img);
        QApplication::processEvents();
    }
    p.end();
    showStatus(tr("Yazdırma gönderildi."), 4000);
}

void MainWindow::documentProperties()
{
    DocumentTab *t = tab();
    Document &d = t->doc();
    QSizeF s = d.pageCount() ? d.pageSize(0) : QSizeF();
    QString bilgi = tr("Dosya: %1\nSayfa: %2 — İlk sayfa: %3 × %4 mm\nBiçim: %5 — Şifreleme: %6\nOluşturan: %7 / %8")
                        .arg(d.path().isEmpty() ? tr("(kaydedilmedi)") : QDir::toNativeSeparators(d.path()))
                        .arg(d.pageCount()).arg(qRound(s.width() * 25.4 / 72)).arg(qRound(s.height() * 25.4 / 72))
                        .arg(d.pdfVersion(), d.isEncrypted() ? tr("var") : tr("yok"),
                             d.metadata(FZ_META_INFO_CREATOR), d.metadata(FZ_META_INFO_PRODUCER));
    QVariantMap m = askForm(this, tr("Belge Özellikleri"),
                            {{Field::Text, QStringLiteral("t"), tr("Başlık"), d.metadata(FZ_META_INFO_TITLE)},
                             {Field::Text, QStringLiteral("a"), tr("Yazar"), d.metadata(FZ_META_INFO_AUTHOR)},
                             {Field::Text, QStringLiteral("s"), tr("Konu"), d.metadata(FZ_META_INFO_SUBJECT)},
                             {Field::Text, QStringLiteral("k"), tr("Anahtar kelimeler"), d.metadata(FZ_META_INFO_KEYWORDS)}},
                            bilgi, 520);
    if (m.isEmpty())
        return;
    t->run([&] {
        d.edit("Belge özellikleri", [&] {
            d.setMetadata(FZ_META_INFO_TITLE, m[QStringLiteral("t")].toString());
            d.setMetadata(FZ_META_INFO_AUTHOR, m[QStringLiteral("a")].toString());
            d.setMetadata(FZ_META_INFO_SUBJECT, m[QStringLiteral("s")].toString());
            d.setMetadata(FZ_META_INFO_KEYWORDS, m[QStringLiteral("k")].toString());
        });
    });
}

void MainWindow::renameFile()
{
    DocumentTab *t = tab();
    if ((t->doc().modified() || t->doc().path().isEmpty()) && !save(t))
        return;
    QFileInfo fi(t->doc().path());
    bool ok = false;
    QString ad = QInputDialog::getText(this, tr("Yeniden adlandır"), tr("Yeni ad:"), QLineEdit::Normal, fi.completeBaseName(), &ok);
    if (!ok || ad.trimmed().isEmpty())
        return;
    QString yeni = fi.dir().filePath(ad.trimmed().remove(QRegularExpression(QStringLiteral("\\.pdf$"))) + ".pdf");
    if (QFileInfo::exists(yeni)) {
        warn(this, tr("Bu adda bir dosya zaten var."));
        return;
    }
    if (!QFile::rename(fi.absoluteFilePath(), yeni)) {
        warn(this, tr("Dosya yeniden adlandırılamadı."));
        return;
    }
    addRecent(fi.absoluteFilePath(), true);
    t->doc().setPath(yeni);
    addRecent(yeni);
    onDocumentChanged(t);
}

void MainWindow::moveFile()
{
    DocumentTab *t = tab();
    if ((t->doc().modified() || t->doc().path().isEmpty()) && !save(t))
        return;
    QFileInfo fi(t->doc().path());
    QString klasor = QFileDialog::getExistingDirectory(this, tr("Hedef klasör"), fi.absolutePath());
    if (klasor.isEmpty())
        return;
    QString yeni = QDir(klasor).filePath(fi.fileName());
    if (QFileInfo::exists(yeni) || !QFile::rename(fi.absoluteFilePath(), yeni)) {
        warn(this, tr("Dosya taşınamadı (hedefte aynı adda dosya olabilir)."));
        return;
    }
    addRecent(fi.absoluteFilePath(), true);
    t->doc().setPath(yeni);
    addRecent(yeni);
    onDocumentChanged(t);
}

void MainWindow::moveToTrash()
{
    DocumentTab *t = tab();
    QString yol = t->doc().path();
    if (yol.isEmpty() || !confirm(this, tr("'%1' çöp kutusuna taşınsın mı?").arg(QFileInfo(yol).fileName())))
        return;
    t->doc().setModified(false);
    closeTab(m_tabs->indexOf(t));
    if (QFile::moveToTrash(yol)) {
        addRecent(yol, true);
        showStatus(tr("Dosya çöp kutusuna taşındı."), 4000);
    } else {
        warn(this, tr("Dosya çöp kutusuna taşınamadı."));
    }
}

void MainWindow::restoreSession()
{
    const QStringList oturum = m_settings.value(QStringLiteral("oturum")).toStringList();
    if (oturum.isEmpty())
        info(this, tr("Kayıtlı oturum yok."));
    for (const QString &y : oturum)
        if (QFileInfo::exists(y))
            openFile(y);
}

void MainWindow::revealInFolder(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        warn(this, tr("Dosya henüz kaydedilmemiş veya bulunamadı."));
        return;
    }
#ifdef Q_OS_WIN
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void MainWindow::sendByEmail()
{
    DocumentTab *t = tab();
    if ((t->doc().modified() || t->doc().path().isEmpty()) && !save(t))
        return;
    const QString yol = t->doc().path();
    QDesktopServices::openUrl(QUrl(QStringLiteral("mailto:?subject=%1").arg(QFileInfo(yol).fileName())));
    revealInFolder(yol);
    info(this, tr("E-posta programınız açıldı. Dosya klasörde seçili olarak gösteriliyor; "
                  "e-postaya sürükleyip bırakarak ekleyebilirsiniz."));
}

QStringList MainWindow::recentFiles() const
{
    QStringList s;
    for (const QString &y : m_settings.value(QStringLiteral("son_dosyalar")).toStringList())
        if (QDir::isAbsolutePath(y))
            s.append(y);
    return s;
}

void MainWindow::addRecent(const QString &path, bool remove)
{
    QStringList s = recentFiles();
    s.removeAll(path);
    if (!remove)
        s.prepend(path);
    while (s.size() > 20)
        s.removeLast();
    m_settings.setValue(QStringLiteral("son_dosyalar"), s);
    m_start->setRecent(s);
}

QStringList MainWindow::pinnedFiles() const { return m_settings.value(QStringLiteral("sabit_dosyalar")).toStringList(); }

void MainWindow::setPinned(const QString &path, bool pinned)
{
    QStringList s = pinnedFiles();
    s.removeAll(path);
    if (pinned)
        s.prepend(path);
    m_settings.setValue(QStringLiteral("sabit_dosyalar"), s);
}

// ---------------------------------------------------------------- sayfalar

QList<int> MainWindow::selectedPages() const
{
    DocumentTab *t = tab();
    if (!t)
        return {};
    QList<int> s = m_thumbs->selectedPages();
    return s.size() > 1 ? s : QList<int>{t->currentPage()};
}

void MainWindow::insertPagesFromFile()
{
    DocumentTab *t = tab();
    QStringList yollar = QFileDialog::getOpenFileNames(this, tr("Eklenecek dosyalar"), QString(), ACILABILIR);
    int konum = t->currentPage() + 1;
    for (const QString &y : yollar) {
        int eklenen = 0;
        bool ok = t->run([&] { eklenen = pages::insertFromFile(t->doc(), y, konum); });
        if (!ok)
            break;
        konum += eklenen;
    }
}

void MainWindow::deletePages()
{
    DocumentTab *t = tab();
    QList<int> s = selectedPages();
    QStringList adlar;
    for (int i = 0; i < qMin(10, int(s.size())); ++i)
        adlar.append(QString::number(s[i] + 1));
    if (confirm(this, tr("%1 sayfa silinsin mi? (Sayfa %2%3)").arg(s.size()).arg(adlar.join(QStringLiteral(", ")),
                                                                                s.size() > 10 ? QStringLiteral("…") : QString())))
        t->run([&] { pages::remove(t->doc(), s); });
}

void MainWindow::extractPages()
{
    DocumentTab *t = tab();
    QStringList varsayilan;
    for (int n : selectedPages())
        varsayilan.append(QString::number(n + 1));
    QVariantMap d = askForm(this, tr("Sayfaları ayrı PDF yap"),
                            {{Field::Text, QStringLiteral("s"), tr("Sayfalar"), varsayilan.join(QStringLiteral(", ")), {}, tr("Örnek: 1-3, 5, tek, çift")}});
    if (d.isEmpty())
        return;
    QList<int> nolar;
    try {
        nolar = pages::parseRanges(d[QStringLiteral("s")].toString(), t->doc().pageCount());
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    QString temel = t->doc().path().isEmpty() ? QDir::home().filePath(QStringLiteral("Belge")) : t->doc().path().chopped(4);
    QString y = QFileDialog::getSaveFileName(this, tr("Kaydet"), temel + tr("_sayfalar.pdf"), tr("PDF (*.pdf)"));
    if (!y.isEmpty())
        t->run([&] { pages::extract(t->doc(), nolar, y); }, tr("%1 sayfa kaydedildi.").arg(nolar.size()));
}

void MainWindow::movePages()
{
    DocumentTab *t = tab();
    QList<int> s = selectedPages();
    bool ok = false;
    int hedef = QInputDialog::getInt(this, tr("Sayfaları taşı"),
                                     tr("%1 sayfa hangi sayfanın önüne taşınsın? (sona taşımak için %2)")
                                         .arg(s.size()).arg(t->doc().pageCount() + 1),
                                     1, 1, t->doc().pageCount() + 1, 1, &ok);
    if (ok)
        t->run([&] { pages::move(t->doc(), s, hedef - 1); });
}

// ---------------------------------------------------------------- yer imleri

void MainWindow::bookmarksEveryN()
{
    DocumentTab *t = tab();
    QVariantMap d = askForm(this, tr("Her N sayfaya yer imi"),
                            {{Field::Integer, QStringLiteral("n"), tr("Kaç sayfada bir"), 1, {}, {}, 1, 10000},
                             {Field::Text, QStringLiteral("s"), tr("Başlık şablonu"), tr("Sayfa {n}"), {}, tr("{n}: sayfa numarası")}},
                            tr("Mevcut yer imlerinin yerine geçer."));
    if (d.isEmpty())
        return;
    std::vector<OutlineItem> ol;
    for (int i = 0; i < t->doc().pageCount(); i += d[QStringLiteral("n")].toInt())
        ol.push_back({1, d[QStringLiteral("s")].toString().replace(QStringLiteral("{n}"), QString::number(i + 1)), i});
    t->run([&] { t->doc().setOutline(ol); }, tr("%1 yer imi oluşturuldu.").arg(ol.size()));
}

void MainWindow::bookmarksFromTextFile()
{
    DocumentTab *t = tab();
    QString y = QFileDialog::getOpenFileName(this, tr("Yer imi metin dosyası"), QString(), tr("Metin (*.txt)"));
    if (y.isEmpty())
        return;
    QFile f(y);
    if (!f.open(QIODevice::ReadOnly))
        return;
    std::vector<OutlineItem> ol;
    const int n = t->doc().pageCount();
    for (const QString &satir : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
        if (satir.trimmed().isEmpty())
            continue;
        int girinti = 0;
        while (girinti < satir.size() && (satir[girinti] == QLatin1Char('\t') || satir[girinti] == QLatin1Char(' ')))
            ++girinti;
        int duzey = 1 + (satir.startsWith(QLatin1Char('\t')) ? girinti : girinti / 2);
        QStringList parca = satir.trimmed().split(QRegularExpression(QStringLiteral("\\t+|\\s{2,}|\\.{3,}")), Qt::SkipEmptyParts);
        bool ok = false;
        int sayfa = parca.size() > 1 ? parca.last().trimmed().toInt(&ok) : 1;
        if (!ok)
            sayfa = 1;
        ol.push_back({duzey, parca.value(0).trimmed(), qBound(1, sayfa, n) - 1});
    }
    t->run([&] { t->doc().setOutline(ol); }, tr("%1 yer imi içe aktarıldı.").arg(ol.size()));
}

void MainWindow::bookmarksExport(bool html)
{
    DocumentTab *t = tab();
    auto ol = t->doc().outline();
    if (ol.empty()) {
        info(this, tr("Belgede yer imi yok."));
        return;
    }
    QString temel = t->doc().path().isEmpty() ? QDir::home().filePath(QStringLiteral("Belge")) : t->doc().path().chopped(4);
    QString y = QFileDialog::getSaveFileName(this, tr("Yer imlerini aktar"), temel + (html ? tr("_yer_imleri.html") : tr("_yer_imleri.txt")),
                                             html ? tr("HTML (*.html)") : tr("Metin (*.txt)"));
    if (y.isEmpty())
        return;
    QString cikti;
    if (html) {
        cikti = QStringLiteral("<html><head><meta charset='utf-8'><title>İçindekiler</title></head><body><h1>İçindekiler</h1><ul>");
        int onceki = 1;
        for (const auto &o : ol) {
            cikti += QStringLiteral("<ul>").repeated(qMax(0, o.level - onceki)) + QStringLiteral("</ul>").repeated(qMax(0, onceki - o.level));
            cikti += QStringLiteral("<li>%1 — s. %2</li>").arg(o.title.toHtmlEscaped()).arg(o.page + 1);
            onceki = o.level;
        }
        cikti += QStringLiteral("</ul>").repeated(onceki) + QStringLiteral("</body></html>");
    } else {
        for (const auto &o : ol)
            cikti += QString(o.level - 1, QLatin1Char('\t')) + o.title + QLatin1Char('\t') + QString::number(o.page + 1) + QLatin1Char('\n');
    }
    QFile f(y);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(cikti.toUtf8());
        showStatus(tr("Kaydedildi: %1").arg(QFileInfo(y).fileName()), 4000);
    }
}

void MainWindow::bookmarksReplace()
{
    DocumentTab *t = tab();
    QVariantMap d = askForm(this, tr("Yer imlerinde bul ve değiştir"),
                            {{Field::Text, QStringLiteral("a"), tr("Aranan")}, {Field::Text, QStringLiteral("y"), tr("Yeni")}});
    if (d.isEmpty() || d[QStringLiteral("a")].toString().isEmpty())
        return;
    auto ol = t->doc().outline();
    for (auto &o : ol)
        o.title.replace(d[QStringLiteral("a")].toString(), d[QStringLiteral("y")].toString());
    t->run([&] { t->doc().setOutline(ol); }, tr("Yer imleri güncellendi."));
}

void MainWindow::bookmarksSort()
{
    DocumentTab *t = tab();
    auto ol = t->doc().outline();
    std::stable_sort(ol.begin(), ol.end(), [](const OutlineItem &x, const OutlineItem &y) { return x.page < y.page; });
    t->run([&] { t->doc().setOutline(ol); }, tr("Yer imleri sayfa sırasına göre dizildi."));
}

void MainWindow::bookmarksValidate()
{
    DocumentTab *t = tab();
    auto ol = t->doc().outline();
    std::vector<OutlineItem> temiz;
    QSet<QString> gorulen;
    for (const auto &o : ol) {
        QString anahtar = o.title + QLatin1Char('|') + QString::number(o.page);
        if (o.page < 0 || o.page >= t->doc().pageCount() || gorulen.contains(anahtar))
            continue;
        gorulen.insert(anahtar);
        temiz.push_back(o);
    }
    const int silinen = int(ol.size() - temiz.size());
    if (silinen == 0) {
        info(this, tr("Tüm yer imleri geçerli."));
        return;
    }
    t->run([&] { t->doc().setOutline(temiz); }, tr("%1 geçersiz veya yinelenen yer imi kaldırıldı.").arg(silinen));
}

// ---------------------------------------------------------------- güvenlik

void MainWindow::setPassword()
{
    DocumentTab *t = tab();
    QVariantMap d = askForm(this, tr("Parola Koy"),
                            {{Field::Password, QStringLiteral("p"), tr("Açma parolası")},
                             {Field::Password, QStringLiteral("p2"), tr("Parola (tekrar)")},
                             {Field::Password, QStringLiteral("o"), tr("Sahip parolası (isteğe bağlı)")},
                             {Field::Check, QStringLiteral("yaz"), tr("İzin ver: yazdırma"), true},
                             {Field::Check, QStringLiteral("deg"), tr("İzin ver: değiştirme"), true},
                             {Field::Check, QStringLiteral("kop"), tr("İzin ver: metin kopyalama"), true},
                             {Field::Check, QStringLiteral("yor"), tr("İzin ver: yorum ve form"), true}},
                            tr("AES-256 şifreleme kullanılır. Parolayı unutursanız dosya açılamaz!"));
    if (d.isEmpty())
        return;
    const QString p = d[QStringLiteral("p")].toString();
    if (p.isEmpty() || p != d[QStringLiteral("p2")].toString()) {
        warn(this, tr("Parolalar boş veya birbiriyle aynı değil."));
        return;
    }
    int izin = 0;
    if (d[QStringLiteral("yaz")].toBool()) izin |= PDF_PERM_PRINT | PDF_PERM_PRINT_HQ;
    if (d[QStringLiteral("deg")].toBool()) izin |= PDF_PERM_MODIFY | PDF_PERM_ASSEMBLE;
    if (d[QStringLiteral("kop")].toBool()) izin |= PDF_PERM_COPY | PDF_PERM_ACCESSIBILITY;
    if (d[QStringLiteral("yor")].toBool()) izin |= PDF_PERM_ANNOTATE | PDF_PERM_FORM;
    QString y = QFileDialog::getSaveFileName(this, tr("Parolalı kopyayı kaydet"),
                                             t->doc().path().isEmpty() ? t->suggestedName() : t->doc().path(), tr("PDF (*.pdf)"));
    if (y.isEmpty())
        return;
    SaveOptions o;
    o.encrypt = SaveOptions::Encrypt::Aes256;
    o.userPassword = p;
    o.ownerPassword = d[QStringLiteral("o")].toString();
    o.permissions = izin;
    if (t->run([&] { t->doc().save(y, o); }, tr("Parolalı olarak kaydedildi.")))
        addRecent(y);
}

void MainWindow::removePassword()
{
    DocumentTab *t = tab();
    if (!t->doc().isEncrypted()) {
        info(this, tr("Bu belgede parola yok."));
        return;
    }
    QString y = QFileDialog::getSaveFileName(this, tr("Parolasız kopyayı kaydet"), t->doc().path(), tr("PDF (*.pdf)"));
    if (y.isEmpty())
        return;
    SaveOptions o;
    o.encrypt = SaveOptions::Encrypt::None;
    t->run([&] { t->doc().save(y, o); }, tr("Parola kaldırılarak kaydedildi."));
}

void MainWindow::securityInfo()
{
    Document &d = tab()->doc();
    info(this, tr("Şifreleme: %1\nBiçim: %2\nArtımlı kayıt (imzaları korur): %3")
                   .arg(d.metadata(FZ_META_ENCRYPTION).isEmpty() ? tr("Yok") : d.metadata(FZ_META_ENCRYPTION), d.pdfVersion(),
                        d.canSaveIncrementally() ? tr("mümkün") : tr("mümkün değil")),
         tr("Güvenlik özellikleri"));
}

void MainWindow::wordCount()
{
    Document &d = tab()->doc();
    qint64 sozcuk = 0, karakter = 0;
    for (int i = 0; i < d.pageCount(); ++i) {
        QString s = d.pageText(i);
        sozcuk += s.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
        karakter += s.size() - s.count(QLatin1Char('\n'));
    }
    QLocale tr_(QLocale::Turkish);
    info(this, tr("Sayfa: %1\nSözcük: %2\nKarakter (boşluklar dahil): %3").arg(d.pageCount())
                   .arg(tr_.toString(sozcuk), tr_.toString(karakter)), tr("Sözcük sayısı"));
}

// ---------------------------------------------------------------- görünüm ve yardım

void MainWindow::preferences()
{
    QVariantMap d = askForm(this, tr("Tercihler"), {
        {Field::Choice, QStringLiteral("zoom"), tr("Belge açılışında"),
         m_settings.value(QStringLiteral("varsayilan_zoom"), QStringLiteral("genislik")).toString() == QLatin1String("sayfa") ? tr("Sayfaya sığdır") : tr("Genişliğe sığdır"),
         {tr("Genişliğe sığdır"), tr("Sayfaya sığdır"), tr("%100")}},
        {Field::Choice, QStringLiteral("duzen"), tr("Varsayılan sayfa düzeni"), QString(), {tr("Kesintisiz"), tr("Tek sayfa"), tr("İki sayfa")}},
        {Field::Check, QStringLiteral("oturum"), tr("Açılışta son oturumu geri yükle"), m_settings.value(QStringLiteral("oturum_ac"), false)},
        {Field::Text, QStringLiteral("yazar"), tr("Yorum yazarı adı"), m_settings.value(QStringLiteral("yazar"), qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"))).toString()},
    });
    if (d.isEmpty())
        return;
    const QString z = d[QStringLiteral("zoom")].toString();
    m_settings.setValue(QStringLiteral("varsayilan_zoom"), z == tr("Sayfaya sığdır") ? QStringLiteral("sayfa") : z == tr("%100") ? QStringLiteral("100") : QStringLiteral("genislik"));
    const QString l = d[QStringLiteral("duzen")].toString();
    m_settings.setValue(QStringLiteral("varsayilan_duzen"), l == tr("Tek sayfa") ? QStringLiteral("tek") : l == tr("İki sayfa") ? QStringLiteral("iki") : QStringLiteral("kesintisiz"));
    m_settings.setValue(QStringLiteral("oturum_ac"), d[QStringLiteral("oturum")]);
    m_settings.setValue(QStringLiteral("yazar"), d[QStringLiteral("yazar")]);
}

void MainWindow::toggleDarkTheme()
{
    const bool koyu = a(QStringLiteral("koyu"))->isChecked();
    applyTheme(koyu);
    m_settings.setValue(QStringLiteral("koyu"), koyu);
    for (QWidget *w : QApplication::allWidgets())
        w->update();
}

void MainWindow::toggleFullScreen()
{
    if (isFullScreen())
        showNormal();
    else
        showFullScreen();
}

void MainWindow::showShortcuts()
{
    QString s = QStringLiteral("<table cellpadding=3>");
    QList<QAction *> liste = m_actions.values();
    std::sort(liste.begin(), liste.end(), [](QAction *x, QAction *y) { return x->text() < y->text(); });
    for (QAction *x : liste)
        if (!x->shortcut().isEmpty())
            s += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td></tr>").arg(x->shortcut().toString(QKeySequence::NativeText), x->text());
    s += tr("<tr><td><b>Ctrl + tekerlek</b></td><td>Yakınlaştır / uzaklaştır</td></tr></table>");
    QMessageBox::information(this, tr("Klavye kısayolları"), s);
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, AD,
                       tr("<h2>PDF Atölyesi %1</h2><p>C++ / Qt ile yazılmış PDF görüntüleme ve düzenleme programı.</p>"
                          "<p>Tüm işlemler bilgisayarınızda yapılır; dosyalarınız hiçbir yere gönderilmez.</p>"
                          "<p>MuPDF (AGPL-3.0), Qt (LGPL-3.0), Font Awesome simgeleri (CC BY 4.0 / OFL).</p>"
                          "<p>Bu program AGPL-3.0 lisansı ile dağıtılır.</p>").arg(QApplication::applicationVersion()));
}

void MainWindow::registerFileAssociation()
{
#ifdef Q_OS_WIN
    const QString exe = QDir::toNativeSeparators(QApplication::applicationFilePath());
    QSettings kayit(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes"), QSettings::NativeFormat);
    kayit.setValue(QStringLiteral("PDFAtolyesi.Belge/Default"), tr("PDF Belgesi (PDF Atölyesi)"));
    kayit.setValue(QStringLiteral("PDFAtolyesi.Belge/DefaultIcon/Default"), QStringLiteral("\"%1\",0").arg(exe));
    kayit.setValue(QStringLiteral("PDFAtolyesi.Belge/shell/open/command/Default"), QStringLiteral("\"%1\" \"%2\"").arg(exe, QStringLiteral("%1")));
    kayit.setValue(QStringLiteral(".pdf/OpenWithProgids/PDFAtolyesi.Belge"), QString());
    kayit.sync();
    info(this, tr("PDF Atölyesi 'Birlikte aç' listesine eklendi.\n\nVarsayılan PDF programı yapmak için açılacak "
                  "Ayarlar penceresinde .pdf uzantısını seçip PDF Atölyesi'ni işaretleyin."));
    QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:defaultapps")));
#else
    info(this, tr("Bu özellik yalnızca Windows'ta kullanılabilir."));
#endif
}

// ---------------------------------------------------------------- olaylar

void MainWindow::closeEvent(QCloseEvent *e)
{
    QStringList oturum;
    for (int i = 1; i < m_tabs->count(); ++i)
        if (auto *t = qobject_cast<DocumentTab *>(m_tabs->widget(i)))
            if (!t->doc().path().isEmpty())
                oturum.append(t->doc().path());
    m_settings.setValue(QStringLiteral("oturum"), oturum);
    if (!closeAll()) {
        e->ignore();
        return;
    }
    m_settings.setValue(QStringLiteral("geometri"), saveGeometry());
    m_settings.setValue(QStringLiteral("durum"), saveState());
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile())
            openFile(u.toLocalFile());
}

} // namespace pa::ui

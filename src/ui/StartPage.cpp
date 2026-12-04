#include "ui/StartPage.h"

#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include "ui/Icons.h"

namespace pa::ui {

StartPage::StartPage(QWidget *parent) : QWidget(parent)
{
    auto *ana = new QHBoxLayout(this);
    ana->setContentsMargins(0, 0, 0, 0);
    ana->setSpacing(0);

    auto *sol = new QFrame;
    sol->setObjectName(QStringLiteral("seritSayfa"));
    sol->setAttribute(Qt::WA_StyledBackground, true);
    sol->setFixedWidth(280);
    auto *sv = new QVBoxLayout(sol);
    sv->setContentsMargins(16, 20, 16, 16);
    auto *logo = new QLabel(tr("PDF Atölyesi"));
    logo->setObjectName(QStringLiteral("baslikBuyuk"));
    sv->addWidget(logo);
    sv->addWidget(new QLabel(tr("<span style='color:gray'>Görüntüle · Düzenle · Dönüştür · Koru</span>")));
    sv->addSpacing(14);
    const QList<QStringList> dugmeler = {
        {tr("PDF Aç"), QStringLiteral("folder-open"), QStringLiteral("ac")},
        {tr("Yeni Boş PDF"), QStringLiteral("file"), QStringLiteral("yeni")},
        {tr("Dosyadan PDF Oluştur"), QStringLiteral("file-import"), QStringLiteral("olustur")},
        {tr("PDF Birleştir"), QStringLiteral("object-group"), QStringLiteral("birlestir_yeni")},
    };
    for (const QStringList &d : dugmeler) {
        auto *b = new QPushButton(QStringLiteral("  ") + d[0]);
        b->setIcon(icon(d[1], accentColor()));
        b->setIconSize(QSize(18, 18));
        b->setStyleSheet(QStringLiteral("text-align:left;padding:8px;font-size:13px"));
        b->setCursor(Qt::PointingHandCursor);
        const QString id = d[2];
        connect(b, &QPushButton::clicked, this, [this, id] { emit command(id); });
        sv->addWidget(b);
    }
    sv->addSpacing(16);
    sv->addWidget(new QLabel(tr("<b>Son açılanlar</b>")));
    m_recent = new QListWidget;
    connect(m_recent, &QListWidget::itemActivated, this,
            [this](QListWidgetItem *it) { emit openFile(it->data(Qt::UserRole).toString()); });
    connect(m_recent, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *it) { emit openFile(it->data(Qt::UserRole).toString()); });
    sv->addWidget(m_recent, 1);
    ana->addWidget(sol);

    auto *sag = new QWidget;
    auto *rv = new QVBoxLayout(sag);
    rv->setContentsMargins(28, 22, 28, 12);
    auto *b = new QLabel(tr("Hoş geldiniz"));
    b->setObjectName(QStringLiteral("baslikBuyuk"));
    rv->addWidget(b);
    auto *aciklama = new QLabel(tr(
        "Bir PDF'yi açmak için soldaki düğmeleri kullanın veya dosyayı bu pencereye sürükleyin.<br><br>"
        "<b>C++ sürümü — taşıma durumu</b><br>"
        "✔ Aşama 1: görüntüleyici, sekmeler, şerit menü, Dosya ekranı, sayfa işlemleri, yer imleri, "
        "arama, parola, yazdırma<br>"
        "◻ Aşama 2: yorum ve çizim araçları, damga, imza görseli, ölçüm<br>"
        "◻ Aşama 3: metin ve resim düzenleme, formlar, karartma, dijital imza (e-imza dahil)<br>"
        "◻ Aşama 4: OCR, dönüştürmeler ve Araçlar Merkezi<br><br>"
        "Henüz taşınmamış komutlar şerit menüde soluk görünür. Bu özellikler için şimdilik "
        "Python sürümünü kullanabilirsiniz."));
    aciklama->setWordWrap(true);
    aciklama->setTextFormat(Qt::RichText);
    rv->addWidget(aciklama);
    rv->addStretch();
    ana->addWidget(sag, 1);
}

void StartPage::setRecent(const QStringList &files)
{
    m_recent->clear();
    for (const QString &y : files) {
        auto *it = new QListWidgetItem(icon(QStringLiteral("file-pdf"), QColor(0xe5, 0x53, 0x3d)), QFileInfo(y).fileName());
        it->setToolTip(QDir::toNativeSeparators(y));
        it->setData(Qt::UserRole, y);
        m_recent->addItem(it);
    }
}

} // namespace pa::ui

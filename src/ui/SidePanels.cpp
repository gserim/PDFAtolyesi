#include "ui/SidePanels.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "core/DocExtras.h"
#include "ui/AnnotDialogs.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"

namespace pa::ui {

namespace {
QString boyut(qint64 b)
{
    return QLocale(QLocale::Turkish).formattedDataSize(b, 1, QLocale::DataSizeTraditionalFormat);
}
} // namespace

// ================================================================ Özellikler

PropertiesPanel::PropertiesPanel(QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    m_title = new QLabel;
    m_title->setWordWrap(true);
    v->addWidget(m_title);
    m_form = new QWidget;
    auto *f = new QFormLayout(m_form);
    f->setContentsMargins(0, 0, 0, 0);
    m_type = new QLabel;
    f->addRow(tr("Tür"), m_type);
    m_contents = new QPlainTextEdit;
    m_contents->setFixedHeight(90);
    f->addRow(tr("Metin"), m_contents);
    m_author = new QLineEdit;
    f->addRow(tr("Yazar"), m_author);
    m_subject = new QLineEdit;
    f->addRow(tr("Konu"), m_subject);
    m_color = new ColorButton(false);
    f->addRow(tr("Renk"), m_color);
    m_fill = new ColorButton(true);
    f->addRow(tr("Dolgu"), m_fill);
    m_opacity = new QSpinBox;
    m_opacity->setRange(5, 100);
    m_opacity->setSuffix(QStringLiteral(" %"));
    f->addRow(tr("Opaklık"), m_opacity);
    m_width = new QDoubleSpinBox;
    m_width->setRange(0, 40);
    m_width->setSingleStep(0.5);
    m_width->setSuffix(tr(" pt"));
    f->addRow(tr("Çizgi kalınlığı"), m_width);
    m_apply = new QPushButton(tr("Uygula"));
    connect(m_apply, &QPushButton::clicked, this, &PropertiesPanel::apply);
    f->addRow(m_apply);
    v->addWidget(m_form);
    v->addStretch();
    clear(tr("Özelliklerini görmek için sayfada bir yorum seçin (Seç aracı)."));
}

void PropertiesPanel::clear(const QString &message)
{
    m_page = -1;
    m_id = 0;
    m_title->setText(message);
    m_form->hide();
}

void PropertiesPanel::setTab(DocumentTab *tab)
{
    m_tab = tab;
    clear(tab ? tr("Özelliklerini görmek için sayfada bir yorum seçin (Seç aracı).") : tr("Açık belge yok."));
}

void PropertiesPanel::showAnnot(int page, int id)
{
    if (!m_tab || !id) {
        clear(tr("Bir yorum seçilmedi."));
        return;
    }
    AnnotInfo a;
    try {
        if (!annots::find(m_tab->doc(), page, id, a)) {
            clear(tr("Bir yorum seçilmedi."));
            return;
        }
    } catch (const std::exception &) {
        clear(tr("Bir yorum seçilmedi."));
        return;
    }
    m_page = page;
    m_id = id;
    m_info = a;
    m_title->setText(tr("<b>%1</b> — sayfa %2").arg(a.subtype.toHtmlEscaped()).arg(page + 1));
    m_type->setText(a.intent.isEmpty() ? a.subtype : QStringLiteral("%1 (%2)").arg(a.subtype, a.intent));
    m_contents->setPlainText(a.contents);
    m_author->setText(a.author);
    m_subject->setText(a.subject);
    m_color->setColor(a.color.isValid() ? a.color : QColor(Qt::black));
    m_fill->setColor(a.fill);
    m_fill->setEnabled(a.hasFill);
    m_opacity->setValue(qRound(a.opacity * 100));
    m_width->setValue(a.width);
    m_width->setEnabled(a.hasWidth);
    m_form->show();
}

void PropertiesPanel::apply()
{
    if (!m_tab || !m_id)
        return;
    AnnotInfo a = m_info;
    a.contents = m_contents->toPlainText();
    a.author = m_author->text();
    a.subject = m_subject->text();
    a.color = m_color->color();
    if (a.hasFill)
        a.fill = m_fill->color();
    a.opacity = m_opacity->value() / 100.0;
    if (a.hasWidth)
        a.width = m_width->value();
    const int page = m_page, id = m_id;
    m_tab->run([&] { annots::setProperties(m_tab->doc(), page, id, a); }, tr("Özellikler uygulandı."));
    showAnnot(page, id);
}

// ================================================================ Ekler

AttachmentsPanel::AttachmentsPanel(QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    auto *bar = new QHBoxLayout;
    auto dugme = [&](const QString &yazi, auto fn) {
        auto *b = new QPushButton(yazi);
        connect(b, &QPushButton::clicked, this, fn);
        bar->addWidget(b);
    };
    dugme(tr("Ekle…"), [this] { addFiles(); });
    dugme(tr("Kaydet…"), [this] { extractSelected(); });
    dugme(tr("Sil"), [this] { removeSelected(); });
    v->addLayout(bar);
    m_tree = new QTreeWidget;
    m_tree->setRootIsDecorated(false);
    m_tree->setHeaderLabels({tr("Ad"), tr("Boyut"), tr("Yer")});
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this] { openSelected(); });
    v->addWidget(m_tree, 1);
    m_empty = new QLabel(tr("Bu belgede ek yok."));
    m_empty->setAlignment(Qt::AlignCenter);
    v->addWidget(m_empty);
    m_timer.setSingleShot(true);
    m_timer.setInterval(150);
    connect(&m_timer, &QTimer::timeout, this, &AttachmentsPanel::rebuild);
}

void AttachmentsPanel::setTab(DocumentTab *t)
{
    m_tab = t;
    refresh();
}

void AttachmentsPanel::refresh() { m_timer.start(); }

void AttachmentsPanel::rebuild()
{
    m_tree->clear();
    if (!m_tab) {
        m_empty->show();
        return;
    }
    try {
        for (const auto &a : attach::list(m_tab->doc())) {
            auto *it = new QTreeWidgetItem({a.name, boyut(a.size), a.page >= 0 ? tr("Sayfa %1").arg(a.page + 1) : tr("Belge")});
            it->setToolTip(0, a.description.isEmpty() ? a.mime : QStringLiteral("%1\n%2").arg(a.description, a.mime));
            it->setData(0, Qt::UserRole, a.name);
            it->setData(1, Qt::UserRole, a.page);
            it->setData(2, Qt::UserRole, a.annotId);
            m_tree->addTopLevelItem(it);
        }
    } catch (const std::exception &) {
    }
    m_empty->setVisible(m_tree->topLevelItemCount() == 0);
}

void AttachmentsPanel::addFiles()
{
    if (!m_tab)
        return;
    const QStringList y = QFileDialog::getOpenFileNames(this, tr("Eklenecek dosyalar"));
    if (y.isEmpty())
        return;
    m_tab->run(
        [&] {
            m_tab->doc().edit("Ek ekle", [&] {
                for (const QString &f : y)
                    attach::add(m_tab->doc(), f);
            });
        },
        tr("%1 dosya eklendi.").arg(y.size()));
    rebuild();
}

namespace {
attach::Attachment bul(const DocumentTab *t, QTreeWidgetItem *it)
{
    for (const auto &a : attach::list(t->doc()))
        if (a.name == it->data(0, Qt::UserRole).toString() && a.page == it->data(1, Qt::UserRole).toInt() &&
            a.annotId == it->data(2, Qt::UserRole).toInt())
            return a;
    throw MuError("Ek bulunamadı.");
}
} // namespace

void AttachmentsPanel::extractSelected()
{
    if (!m_tab)
        return;
    const auto secili = m_tree->selectedItems();
    if (secili.isEmpty())
        return;
    try {
        if (secili.size() == 1) {
            const auto a = bul(m_tab, secili.first());
            const QString y = QFileDialog::getSaveFileName(this, tr("Eki kaydet"), QDir::home().filePath(a.name));
            if (!y.isEmpty())
                attach::extract(m_tab->doc(), a, y);
        } else {
            const QString d = QFileDialog::getExistingDirectory(this, tr("Eklerin kaydedileceği klasör"));
            if (d.isEmpty())
                return;
            for (auto *it : secili) {
                const auto a = bul(m_tab, it);
                attach::extract(m_tab->doc(), a, QDir(d).filePath(a.name));
            }
        }
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
    }
}

void AttachmentsPanel::openSelected()
{
    if (!m_tab || m_tree->selectedItems().isEmpty())
        return;
    try {
        const auto a = bul(m_tab, m_tree->selectedItems().first());
        const QString dir = QDir::temp().filePath(QStringLiteral("pdfatolyesi_ek"));
        QDir().mkpath(dir);
        const QString y = QDir(dir).filePath(a.name);
        attach::extract(m_tab->doc(), a, y);
        QDesktopServices::openUrl(QUrl::fromLocalFile(y));
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
    }
}

void AttachmentsPanel::removeSelected()
{
    if (!m_tab)
        return;
    const auto secili = m_tree->selectedItems();
    if (secili.isEmpty() || !confirm(this, tr("Seçili %1 ek belgeden kaldırılsın mı?").arg(secili.size())))
        return;
    QList<attach::Attachment> liste;
    try {
        for (auto *it : secili)
            liste.append(bul(m_tab, it));
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    m_tab->run(
        [&] {
            m_tab->doc().edit("Ek sil", [&] {
                for (const auto &a : liste)
                    attach::remove(m_tab->doc(), a);
            });
        },
        tr("Ek kaldırıldı."));
    rebuild();
}

// ================================================================ Katmanlar

LayersPanel::LayersPanel(QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    auto *bar = new QHBoxLayout;
    auto *hepsi = new QPushButton(tr("Tümünü göster"));
    auto *hicbiri = new QPushButton(tr("Tümünü gizle"));
    bar->addWidget(hepsi);
    bar->addWidget(hicbiri);
    v->addLayout(bar);
    connect(hepsi, &QPushButton::clicked, this, [this] {
        if (m_tab) {
            m_tab->run([&] { layers::showAll(m_tab->doc()); });
            rebuild();
        }
    });
    connect(hicbiri, &QPushButton::clicked, this, [this] {
        if (m_tab) {
            m_tab->run([&] { layers::hideAll(m_tab->doc()); });
            rebuild();
        }
    });
    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setIndentation(16);
    v->addWidget(m_tree, 1);
    m_empty = new QLabel(tr("Bu belgede katman yok."));
    m_empty->setAlignment(Qt::AlignCenter);
    v->addWidget(m_empty);
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it) {
        if (m_building || !m_tab)
            return;
        const int ui = it->data(0, Qt::UserRole).toInt();
        const bool gorunur = it->checkState(0) == Qt::Checked;
        m_tab->run([&] { layers::setVisible(m_tab->doc(), ui, gorunur); });
        rebuild();
    });
    m_timer.setSingleShot(true);
    m_timer.setInterval(150);
    connect(&m_timer, &QTimer::timeout, this, &LayersPanel::rebuild);
}

void LayersPanel::setTab(DocumentTab *t)
{
    m_tab = t;
    refresh();
}

void LayersPanel::refresh() { m_timer.start(); }

void LayersPanel::rebuild()
{
    m_building = true;
    m_tree->clear();
    if (m_tab) {
        try {
            for (const auto &l : layers::list(m_tab->doc())) {
                auto *it = new QTreeWidgetItem({QString(l.depth * 2, QLatin1Char(' ')) + (l.name.isEmpty() ? tr("(adsız)") : l.name)});
                it->setData(0, Qt::UserRole, l.ui);
                if (l.checkable && !l.locked) {
                    it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
                    it->setCheckState(0, l.visible ? Qt::Checked : Qt::Unchecked);
                } else {
                    it->setFlags(it->flags() & ~Qt::ItemIsUserCheckable);
                    if (l.locked)
                        it->setToolTip(0, tr("Kilitli katman"));
                }
                m_tree->addTopLevelItem(it);
            }
        } catch (const std::exception &) {
        }
    }
    m_empty->setVisible(m_tree->topLevelItemCount() == 0);
    m_building = false;
}

} // namespace pa::ui

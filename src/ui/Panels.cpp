#include "ui/Panels.h"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QPainter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/Annotations.h"
#include "core/PageOps.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"

namespace pa::ui {

// ---------------------------------------------------------------- küçük resimler

ThumbnailPanel::ThumbnailPanel(QWidget *parent) : QListWidget(parent)
{
    setViewMode(QListView::IconMode);
    setFlow(QListView::TopToBottom);
    setWrapping(false);
    setResizeMode(QListView::Adjust);
    setIconSize(QSize(126, 156));
    setSpacing(6);
    setMovement(QListView::Snap);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragDropMode(QAbstractItemView::InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setStyleSheet(QStringLiteral("QListWidget{background:palette(window)}"));
    connect(this, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (m_tab)
            m_tab->goTo(row(it));
    });
    connect(&m_timer, &QTimer::timeout, this, &ThumbnailPanel::renderNext);
}

void ThumbnailPanel::setTab(DocumentTab *tab)
{
    m_tab = tab;
    m_revision = 0;
    refresh();
}

void ThumbnailPanel::refresh()
{
    if (!m_tab || !m_tab->doc().isOpen()) {
        clear();
        m_timer.stop();
        return;
    }
    Document &d = m_tab->doc();
    if (m_revision == d.revision())
        return;
    m_revision = d.revision();
    const int n = d.pageCount();
    blockSignals(true);
    while (count() > n)
        delete takeItem(count() - 1);
    while (count() < n) {
        auto *it = new QListWidgetItem(QString::number(count() + 1));
        it->setSizeHint(QSize(140, 182));
        it->setTextAlignment(Qt::AlignHCenter | Qt::AlignBottom);
        addItem(it);
    }
    for (int i = 0; i < n; ++i) {
        item(i)->setText(QString::number(i + 1));
        item(i)->setData(Qt::UserRole, i);
    }
    blockSignals(false);
    // önce görünen sayfa ve çevresi
    int merkez = m_tab->currentPage();
    m_queue.clear();
    for (int i = 0; i < n; ++i)
        m_queue.append(i);
    std::sort(m_queue.begin(), m_queue.end(), [merkez](int a, int b) { return qAbs(a - merkez) < qAbs(b - merkez); });
    m_timer.start(0);
}

void ThumbnailPanel::renderNext()
{
    if (!m_tab || m_queue.isEmpty()) {
        m_timer.stop();
        return;
    }
    Document &d = m_tab->doc();
    for (int k = 0; k < 4 && !m_queue.isEmpty(); ++k) {
        int i = m_queue.takeFirst();
        if (i >= count() || i >= d.pageCount())
            continue;
        try {
            QSizeF s = d.pageSize(i);
            double olcek = qMin(120.0 / s.width(), 150.0 / s.height());
            QImage img = d.render(i, olcek);
            QPixmap pm(img.width() + 6, img.height() + 6);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.fillRect(4, 4, img.width(), img.height(), QColor(0, 0, 0, 60));
            p.drawImage(1, 1, img);
            p.setPen(QColor(150, 155, 160));
            p.drawRect(1, 1, img.width() - 1, img.height() - 1);
            p.end();
            item(i)->setIcon(QIcon(pm));
        } catch (const std::exception &) {
        }
    }
}

void ThumbnailPanel::markPage(int page)
{
    if (page < 0 || page >= count())
        return;
    // kullanıcı birden çok sayfayı bilerek seçtiyse dokunma
    if (selectedItems().size() > 1 && hasFocus())
        return;
    blockSignals(true);
    setCurrentRow(page, QItemSelectionModel::ClearAndSelect);
    blockSignals(false);
    scrollToItem(item(page));
}

QList<int> ThumbnailPanel::selectedPages() const
{
    QList<int> s;
    for (QListWidgetItem *it : selectedItems())
        s.append(row(it));
    std::sort(s.begin(), s.end());
    return s;
}

void ThumbnailPanel::dropEvent(QDropEvent *e)
{
    QListWidget::dropEvent(e);
    QList<int> sira;
    for (int i = 0; i < count(); ++i)
        sira.append(item(i)->data(Qt::UserRole).toInt());
    bool degisti = false;
    for (int i = 0; i < sira.size(); ++i)
        degisti |= sira[i] != i;
    if (m_tab && degisti) {
        QPointer<DocumentTab> t = m_tab;
        QTimer::singleShot(0, this, [t, sira] {
            if (t)
                t->run([&] { pages::rearrange(t->doc(), sira); });
        });
    }
}

void ThumbnailPanel::contextMenuEvent(QContextMenuEvent *e)
{
    if (!m_tab || !fillContextMenu)
        return;
    QMenu m(this);
    fillContextMenu(m);
    m.exec(e->globalPos());
}

// ---------------------------------------------------------------- yer imleri

namespace {
QToolButton *dugme(const QString &ikon, const QString &ipucu, QWidget *ebeveyn)
{
    auto *d = new QToolButton(ebeveyn);
    d->setIcon(icon(ikon));
    d->setToolTip(ipucu);
    d->setAutoRaise(true);
    return d;
}
} // namespace

BookmarkPanel::BookmarkPanel(QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(2, 2, 2, 2);
    auto *h = new QHBoxLayout;
    auto ekle = [&](const QString &ik, const QString &ip, auto fn) {
        auto *d = dugme(ik, ip, this);
        connect(d, &QToolButton::clicked, this, fn);
        h->addWidget(d);
    };
    ekle(QStringLiteral("plus"), tr("Bu sayfaya yer imi ekle"), [this] { add(false); });
    ekle(QStringLiteral("level-down-alt"), tr("Alt yer imi ekle"), [this] { add(true); });
    ekle(QStringLiteral("edit"), tr("Yeniden adlandır"), [this] { rename(); });
    ekle(QStringLiteral("arrow-up"), tr("Yukarı taşı"), [this] { moveItem(-1); });
    ekle(QStringLiteral("arrow-down"), tr("Aşağı taşı"), [this] { moveItem(1); });
    ekle(QStringLiteral("trash-alt"), tr("Sil"), [this] { remove(); });
    h->addStretch();
    v->addLayout(h);
    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        int sayfa = it->data(0, Qt::UserRole + 1).toInt();
        if (m_tab && sayfa >= 0)
            m_tab->goTo(sayfa);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this] { rename(); });
    v->addWidget(m_tree);
}

void BookmarkPanel::setTab(DocumentTab *tab)
{
    m_tab = tab;
    refresh();
}

void BookmarkPanel::refresh()
{
    m_tree->clear();
    if (!m_tab || !m_tab->doc().isOpen())
        return;
    std::vector<OutlineItem> ol;
    try {
        ol = m_tab->doc().outline();
    } catch (const std::exception &) {
        return;
    }
    QList<QPair<int, QTreeWidgetItem *>> yigin;
    for (size_t i = 0; i < ol.size(); ++i) {
        while (!yigin.isEmpty() && yigin.last().first >= ol[i].level)
            yigin.removeLast();
        auto *it = yigin.isEmpty() ? new QTreeWidgetItem(m_tree) : new QTreeWidgetItem(yigin.last().second);
        it->setText(0, ol[i].title);
        it->setData(0, Qt::UserRole, int(i));
        it->setData(0, Qt::UserRole + 1, ol[i].page);
        it->setToolTip(0, ol[i].page >= 0 ? tr("Sayfa %1").arg(ol[i].page + 1) : tr("Hedef yok"));
        yigin.append({ol[i].level, it});
    }
    m_tree->expandToDepth(0);
}

void BookmarkPanel::add(bool child)
{
    if (!m_tab)
        return;
    bool ok = false;
    QString baslik = QInputDialog::getText(this, tr("Yer imi"), tr("Başlık:"), QLineEdit::Normal, QString(), &ok);
    if (!ok || baslik.trimmed().isEmpty())
        return;
    auto ol = m_tab->doc().outline();
    OutlineItem yeni{1, baslik.trimmed(), m_tab->currentPage()};
    QTreeWidgetItem *it = m_tree->currentItem();
    if (it) {
        int i = it->data(0, Qt::UserRole).toInt();
        size_t j = size_t(i) + 1;
        if (child) {
            yeni.level = ol[size_t(i)].level + 1;
        } else {
            yeni.level = ol[size_t(i)].level;
            while (j < ol.size() && ol[j].level > ol[size_t(i)].level)
                ++j;
        }
        ol.insert(ol.begin() + long(j), yeni);
    } else {
        ol.push_back(yeni);
    }
    m_tab->run([&] { m_tab->doc().setOutline(ol); });
}

void BookmarkPanel::rename()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if (!m_tab || !it)
        return;
    auto ol = m_tab->doc().outline();
    size_t i = size_t(it->data(0, Qt::UserRole).toInt());
    bool ok = false;
    QString yeni = QInputDialog::getText(this, tr("Yer imi"), tr("Başlık:"), QLineEdit::Normal, ol[i].title, &ok);
    if (ok && !yeni.trimmed().isEmpty()) {
        ol[i].title = yeni.trimmed();
        m_tab->run([&] { m_tab->doc().setOutline(ol); });
    }
}

void BookmarkPanel::remove()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if (!m_tab || !it)
        return;
    auto ol = m_tab->doc().outline();
    size_t i = size_t(it->data(0, Qt::UserRole).toInt());
    size_t j = i + 1;
    while (j < ol.size() && ol[j].level > ol[i].level)
        ++j;
    ol.erase(ol.begin() + long(i), ol.begin() + long(j));
    m_tab->run([&] { m_tab->doc().setOutline(ol); });
}

void BookmarkPanel::moveItem(int delta)
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if (!m_tab || !it)
        return;
    auto ol = m_tab->doc().outline();
    // öğeyi alt öğeleriyle birlikte aynı düzeydeki komşusuyla yer değiştir
    auto blok = [&](size_t bas) {
        size_t son = bas + 1;
        while (son < ol.size() && ol[son].level > ol[bas].level)
            ++son;
        return son;
    };
    size_t i = size_t(it->data(0, Qt::UserRole).toInt());
    size_t iSon = blok(i);
    if (delta < 0) {
        // önceki kardeşi bul
        long k = long(i) - 1;
        while (k >= 0 && ol[size_t(k)].level > ol[i].level)
            --k;
        if (k < 0 || ol[size_t(k)].level != ol[i].level)
            return;
        std::rotate(ol.begin() + k, ol.begin() + long(i), ol.begin() + long(iSon));
    } else {
        if (iSon >= ol.size() || ol[iSon].level != ol[i].level)
            return;
        size_t sSon = blok(iSon);
        std::rotate(ol.begin() + long(i), ol.begin() + long(iSon), ol.begin() + long(sSon));
    }
    m_tab->run([&] { m_tab->doc().setOutline(ol); });
}

// ---------------------------------------------------------------- yorumlar

namespace {
QString turSimgesi(const QString &t)
{
    static const QHash<QString, QString> m = {
        {QStringLiteral("Text"), QStringLiteral("sticky-note")},     {QStringLiteral("FreeText"), QStringLiteral("font")},
        {QStringLiteral("Line"), QStringLiteral("minus")},           {QStringLiteral("Square"), QStringLiteral("square")},
        {QStringLiteral("Circle"), QStringLiteral("circle")},        {QStringLiteral("Polygon"), QStringLiteral("draw-polygon")},
        {QStringLiteral("PolyLine"), QStringLiteral("wave-square")}, {QStringLiteral("Highlight"), QStringLiteral("highlighter")},
        {QStringLiteral("Underline"), QStringLiteral("underline")},  {QStringLiteral("Squiggly"), QStringLiteral("water")},
        {QStringLiteral("StrikeOut"), QStringLiteral("strikethrough")}, {QStringLiteral("Stamp"), QStringLiteral("stamp")},
        {QStringLiteral("Caret"), QStringLiteral("caret-up")},       {QStringLiteral("Ink"), QStringLiteral("pen")},
        {QStringLiteral("FileAttachment"), QStringLiteral("paperclip")},
    };
    return m.value(t, QStringLiteral("comment"));
}
} // namespace

CommentsPanel::CommentsPanel(QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(2, 2, 2, 2);
    auto *h = new QHBoxLayout;
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(tr("Yorumlarda ara…"));
    m_filter->setClearButtonEnabled(true);
    connect(m_filter, &QLineEdit::textChanged, this, [this] { rebuild(); });
    h->addWidget(m_filter, 1);
    m_group = new QComboBox;
    m_group->addItems({tr("Sayfa"), tr("Yazar"), tr("Tür")});
    m_group->setToolTip(tr("Gruplama"));
    connect(m_group, &QComboBox::currentIndexChanged, this, [this] { rebuild(); });
    h->addWidget(m_group);
    auto *menuDugme = dugme(QStringLiteral("ellipsis-v"), tr("Yorum komutları"), this);
    connect(menuDugme, &QToolButton::clicked, this, [this, menuDugme] {
        QMenu m;
        if (fillToolMenu)
            fillToolMenu(m);
        m.addSeparator();
        m.addAction(tr("Tümünü Genişlet"), m_tree, &QTreeWidget::expandAll);
        m.addAction(tr("Tümünü Daralt"), m_tree, &QTreeWidget::collapseAll);
        m.exec(menuDugme->mapToGlobal(QPoint(0, menuDugme->height())));
    });
    h->addWidget(menuDugme);
    v->addLayout(h);

    m_tree = new QTreeWidget;
    m_tree->setColumnCount(1);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(false);
    m_tree->setWordWrap(true);
    m_tree->setIconSize(QSize(16, 16));
    m_tree->setTextElideMode(Qt::ElideRight);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &CommentsPanel::showMenu);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        const int id = it->data(0, Qt::UserRole + 1).toInt();
        if (m_tab && id)
            m_tab->selectAnnot(it->data(0, Qt::UserRole).toInt(), id);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        const int id = it->data(0, Qt::UserRole + 1).toInt();
        if (m_tab && id)
            m_tab->editAnnot(it->data(0, Qt::UserRole).toInt(), id);
    });
    v->addWidget(m_tree, 1);
    m_summary = new QLabel;
    m_summary->setStyleSheet(QStringLiteral("color:palette(mid); padding:2px"));
    v->addWidget(m_summary);

    m_timer.setSingleShot(true);
    m_timer.setInterval(150);
    connect(&m_timer, &QTimer::timeout, this, &CommentsPanel::rebuild);
}

void CommentsPanel::setTab(DocumentTab *tab)
{
    m_tab = tab;
    m_revision = 0;
    rebuild();
}

void CommentsPanel::refresh()
{
    if (!m_tab || m_tab->doc().revision() != m_revision)
        m_timer.start();
}

QTreeWidgetItem *CommentsPanel::current() const
{
    QTreeWidgetItem *it = m_tree->currentItem();
    return it && it->data(0, Qt::UserRole + 1).toInt() ? it : nullptr;
}

void CommentsPanel::rebuild()
{
    m_timer.stop();
    // açık grupları ve seçimi koru
    QSet<QString> acik;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (!m_tree->topLevelItem(i)->isExpanded())
            acik.insert(m_tree->topLevelItem(i)->text(0).section(QStringLiteral(" ("), 0, 0));
    int secPage = -1, secId = 0;
    if (QTreeWidgetItem *c = current()) {
        secPage = c->data(0, Qt::UserRole).toInt();
        secId = c->data(0, Qt::UserRole + 1).toInt();
    }
    m_tree->clear();
    m_count = 0;
    if (!m_tab || !m_tab->doc().isPdf()) {
        m_summary->setText(QString());
        return;
    }
    m_revision = m_tab->doc().revision();
    QList<AnnotInfo> hepsi;
    try {
        hepsi = annots::listAll(m_tab->doc());
    } catch (const std::exception &) {
    }
    m_count = int(hepsi.size());
    const QString filtre = m_filter->text().trimmed();
    QMap<QString, QTreeWidgetItem *> gruplar;
    QList<QTreeWidgetItem *> sira;
    const QLocale tr_(QLocale::Turkish);
    int gosterilen = 0;
    for (const AnnotInfo &a : hepsi) {
        const QString tur = annotTypeName(a.subtype, a.intent);
        if (!filtre.isEmpty() && !a.contents.contains(filtre, Qt::CaseInsensitive) &&
            !a.author.contains(filtre, Qt::CaseInsensitive) && !tur.contains(filtre, Qt::CaseInsensitive))
            continue;
        QString grup;
        switch (m_group->currentIndex()) {
        case 1: grup = a.author.isEmpty() ? tr("(Yazarsız)") : a.author; break;
        case 2: grup = tur; break;
        default: grup = tr("Sayfa %1").arg(a.page + 1); break;
        }
        QTreeWidgetItem *g = gruplar.value(grup);
        if (!g) {
            g = new QTreeWidgetItem({grup});
            QFont f = g->font(0);
            f.setBold(true);
            g->setFont(0, f);
            gruplar.insert(grup, g);
            sira.append(g);
        }
        QStringList ust = {tur};
        if (m_group->currentIndex() != 0)
            ust << tr("s. %1").arg(a.page + 1);
        if (!a.author.isEmpty() && m_group->currentIndex() != 1)
            ust << a.author;
        if (a.modified.isValid())
            ust << tr_.toString(a.modified.toLocalTime(), QStringLiteral("dd.MM.yyyy HH:mm"));
        QString metin = ust.join(QStringLiteral(" · "));
        if (!a.contents.isEmpty())
            metin += QLatin1Char('\n') + a.contents.simplified().left(140);
        auto *it = new QTreeWidgetItem(g, {metin});
        it->setIcon(0, icon(turSimgesi(a.subtype), a.color.isValid() ? a.color : QColor()));
        it->setToolTip(0, QStringLiteral("%1 — %2\n%3").arg(tur, tr("Sayfa %1").arg(a.page + 1), a.contents.left(600)));
        it->setData(0, Qt::UserRole, a.page);
        it->setData(0, Qt::UserRole + 1, a.id);
        ++gosterilen;
    }
    for (QTreeWidgetItem *g : sira) {
        g->setText(0, QStringLiteral("%1 (%2)").arg(g->text(0)).arg(g->childCount()));
        m_tree->addTopLevelItem(g);
        g->setExpanded(!acik.contains(g->text(0).section(QStringLiteral(" ("), 0, 0)));
    }
    m_summary->setText(m_count == 0 ? tr("Bu belgede yorum yok.")
                       : filtre.isEmpty() ? tr("%1 yorum").arg(m_count)
                                          : tr("%1 / %2 yorum gösteriliyor").arg(gosterilen).arg(m_count));
    if (secId)
        markAnnot(secPage, secId);
}

void CommentsPanel::markAnnot(int page, int id)
{
    if (m_tab && m_tab->doc().revision() != m_revision)
        rebuild();
    QSignalBlocker b(m_tree);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *g = m_tree->topLevelItem(i);
        for (int k = 0; k < g->childCount(); ++k) {
            QTreeWidgetItem *it = g->child(k);
            if (it->data(0, Qt::UserRole).toInt() == page && it->data(0, Qt::UserRole + 1).toInt() == id) {
                m_tree->setCurrentItem(it);
                m_tree->scrollToItem(it);
                return;
            }
        }
    }
    m_tree->clearSelection();
}

void CommentsPanel::showMenu(const QPoint &pos)
{
    QTreeWidgetItem *it = m_tree->itemAt(pos);
    if (!it || !m_tab)
        return;
    const int id = it->data(0, Qt::UserRole + 1).toInt();
    const int page = it->data(0, Qt::UserRole).toInt();
    QMenu m;
    if (id) {
        m.addAction(icon(QStringLiteral("crosshairs")), tr("Yorumu Göster"), this, [=, this] { m_tab->selectAnnot(page, id); });
        m.addAction(icon(QStringLiteral("sliders-h")), tr("Özellikler…"), this, [=, this] { m_tab->editAnnot(page, id); });
        AnnotInfo bilgi;
        try {
            annots::find(m_tab->doc(), page, id, bilgi);
        } catch (const std::exception &) {
        }
        if (bilgi.hasFile)
            m.addAction(icon(QStringLiteral("save")), tr("Eki Kaydet…"), this, [=, this] { m_tab->saveAttachment(page, id); });
        m.addAction(icon(QStringLiteral("trash-alt")), tr("Sil"), this,
                    [=, this] { m_tab->run([&] { annots::remove(m_tab->doc(), page, id); }, tr("Yorum silindi.")); });
    } else {
        // grup: tüm çocukları sil
        QList<QPair<int, int>> hedefler;
        for (int k = 0; k < it->childCount(); ++k)
            hedefler.append({it->child(k)->data(0, Qt::UserRole).toInt(), it->child(k)->data(0, Qt::UserRole + 1).toInt()});
        m.addAction(icon(QStringLiteral("trash-alt")), tr("Bu Gruptaki Yorumları Sil (%1)").arg(hedefler.size()), this, [=, this] {
            if (!confirm(this, tr("%1 yorum silinsin mi?").arg(hedefler.size())))
                return;
            m_tab->run([&] {
                m_tab->doc().edit("Yorumları sil", [&] {
                    QMap<int, QList<int>> sayfaya;
                    for (const auto &h : hedefler)
                        sayfaya[h.first].append(h.second);
                    for (auto i = sayfaya.begin(); i != sayfaya.end(); ++i)
                        annots::removeMany(m_tab->doc(), i.key(), i.value());
                });
            });
        });
    }
    m.exec(m_tree->viewport()->mapToGlobal(pos));
}

} // namespace pa::ui

#include "ui/Panels.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QPainter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/PageOps.h"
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

} // namespace pa::ui

#pragma once
// Yan paneller: sayfa küçük resimleri ve yer imleri.

#include <QListWidget>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace pa::ui {

class DocumentTab;

class ThumbnailPanel : public QListWidget {
    Q_OBJECT
public:
    explicit ThumbnailPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void refresh();
    void markPage(int page);
    QList<int> selectedPages() const;

    std::function<void(QMenu &)> fillContextMenu;

protected:
    void dropEvent(QDropEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void renderNext();

    QPointer<DocumentTab> m_tab;
    quint64 m_revision = 0;
    QList<int> m_queue;
    QTimer m_timer;
};

class BookmarkPanel : public QWidget {
    Q_OBJECT
public:
    explicit BookmarkPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void refresh();

private:
    void add(bool child);
    void rename();
    void remove();
    void moveItem(int delta);

    QPointer<DocumentTab> m_tab;
    QTreeWidget *m_tree;
};

// Yorumlar paneli: belgedeki tüm açıklamalar, sayfaya / yazara / türe göre gruplu.
class CommentsPanel : public QWidget {
    Q_OBJECT
public:
    explicit CommentsPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void refresh();                         // gecikmeli (art arda değişiklikleri birleştirir)
    void markAnnot(int page, int id);       // görüntüleyicideki seçimi listede göster
    int count() const { return m_count; }

    std::function<void(QMenu &)> fillToolMenu;

private:
    void rebuild();
    void showMenu(const QPoint &pos);
    QTreeWidgetItem *current() const;

    QPointer<DocumentTab> m_tab;
    QTreeWidget *m_tree;
    QLineEdit *m_filter;
    QComboBox *m_group;
    QLabel *m_summary;
    QTimer m_timer;
    quint64 m_revision = 0;
    int m_count = 0;
};

} // namespace pa::ui

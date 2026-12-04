#pragma once
// Office tarzı şerit menü.

#include <QFrame>
#include <QTabWidget>

class QAction;
class QHBoxLayout;
class QMenu;
class QToolButton;
class QVBoxLayout;

namespace pa::ui {

class RibbonGroup : public QFrame {
    Q_OBJECT
public:
    explicit RibbonGroup(const QString &title, QWidget *parent = nullptr);
    QToolButton *addLarge(QAction *a, QMenu *menu = nullptr, bool split = false);
    QToolButton *addSmall(QAction *a, QMenu *menu = nullptr);
    QWidget *addWidget(QWidget *w, const QString &label = {});
    // Küçük simge düğmelerinden oluşan yatay satır
    QWidget *addIconRow(const QList<QAction *> &actions);

private:
    QVBoxLayout *column();
    QHBoxLayout *m_row;
    QVBoxLayout *m_column = nullptr;
    int m_columnCount = 0;
};

class RibbonPage : public QWidget {
    Q_OBJECT
public:
    explicit RibbonPage(QWidget *parent = nullptr);
    RibbonGroup *addGroup(const QString &title);

private:
    QHBoxLayout *m_layout;
};

class Ribbon : public QTabWidget {
    Q_OBJECT
public:
    explicit Ribbon(QWidget *parent = nullptr);
    RibbonPage *addPage(const QString &title);
};

} // namespace pa::ui

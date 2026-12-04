#pragma once
// Üst satır: hızlı erişim düğmeleri, belge başlığı ve "Hızlı Başlatma" komut arama kutusu.

#include <QHash>
#include <QWidget>

class QAction;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QStringListModel;

namespace pa::ui {

class QuickBar : public QWidget {
    Q_OBJECT
public:
    explicit QuickBar(QWidget *parent = nullptr);
    void addButton(QAction *a);
    void addSeparator();
    void setTitle(const QString &t);
    void setCommands(const QHash<QString, QAction *> &commands);
    void focusSearch();

private:
    void runCommand(const QString &text);

    QHBoxLayout *m_layout;
    int m_insertAt = 2;
    QLabel *m_title;
    QLineEdit *m_search;
    QStringListModel *m_model;
    QHash<QString, QAction *> m_commands;
};

} // namespace pa::ui

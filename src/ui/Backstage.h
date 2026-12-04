#pragma once
// Tam sayfa "Dosya" ekranı: sol menü, sağda Aç / Son dosyalar / Dışa aktar / Paylaş.

#include <QHash>
#include <QWidget>
#include <functional>

class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;

namespace pa::ui {

class Backstage : public QWidget {
    Q_OBJECT
public:
    explicit Backstage(QWidget *parent = nullptr);
    void showPage(bool documentOpen);

    // ana pencereden sağlanır
    std::function<QStringList()> recentFiles;
    std::function<QStringList()> pinnedFiles;
    std::function<void(const QString &, bool)> setPinned;
    std::function<void(const QString &)> removeRecent;

signals:
    void back();
    void command(const QString &id);
    void openFile(const QString &path);

private:
    QWidget *openPage();
    QWidget *listPage(const QString &title, const QList<QStringList> &items);
    QPushButton *bigButton(const QString &text, const QString &iconName, const QString &cmd, const QString &sub = {});
    void fillRecent();

    QStackedWidget *m_stack;
    QLineEdit *m_filter = nullptr;
    QListWidget *m_list = nullptr;
    QHash<QString, QPushButton *> m_menu;
};

} // namespace pa::ui

#pragma once
// Başlangıç sekmesi: hızlı işlemler, son dosyalar, araçlar.

#include <QWidget>

class QListWidget;

namespace pa::ui {

class StartPage : public QWidget {
    Q_OBJECT
public:
    explicit StartPage(QWidget *parent = nullptr);
    void setRecent(const QStringList &files);

signals:
    void command(const QString &id);
    void openFile(const QString &path);

private:
    QListWidget *m_recent;
};

} // namespace pa::ui

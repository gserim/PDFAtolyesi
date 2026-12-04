#pragma once

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QSettings>

class QActionGroup;
class QComboBox;
class QDockWidget;
class QLabel;
class QLineEdit;
class QMenu;
class QSpinBox;
class QStackedWidget;
class QTabWidget;

namespace pa::ui {

class Backstage;
class BookmarkPanel;
class DocumentTab;
class QuickBar;
class Ribbon;
class RibbonPage;
class StartPage;
class ThumbnailPanel;
enum class Tool;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    void openFile(const QString &path);
    // Otomatik arayüz testi: dosyaları açar, işlemleri dener, ekran görüntüleri alır, sonucu döndürür.
    int runSelfTest(const QString &outDir, const QString &fixtureDir);

protected:
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    // ---- kurulum (MainWindowActions.cpp) ----
    void buildActions();
    void buildRibbon();
    QAction *act(const QString &id, const QString &text, const QString &iconName,
                 std::function<void()> fn, const QList<QKeySequence> &keys = {}, bool needsDoc = true,
                 const QColor &color = QColor());
    QAction *plan(const QString &id, const QString &text, const QString &iconName, int phase);
    QAction *toolAction(const QString &id, const QString &text, const QString &iconName, Tool tool,
                        const QString &hint, const QKeySequence &key = {});
    QAction *a(const QString &id) const;
    QMenu *menu(const QStringList &ids);
    void addToolsGroup(RibbonPage *p);

    // ---- sekmeler ve durum ----
    DocumentTab *tab() const;
    DocumentTab *addDocumentTab(DocumentTab *t);
    void onTabChanged();
    void onDocumentChanged(DocumentTab *t);
    void onPageChanged(DocumentTab *t, int page);
    void updateState();
    void showStatus(const QString &text, int ms = 0);
    void showBackstage();
    void showMain();
    void handleCommand(const QString &id);

    // ---- dosya ----
    void openDialog();
    void newDocument();
    void createFromFiles();
    bool save(DocumentTab *t);
    bool saveAs(DocumentTab *t);
    void saveOptimized();
    bool closeTab(int index);
    bool closeAll();
    void printDocument();
    void documentProperties();
    void renameFile();
    void moveFile();
    void moveToTrash();
    void restoreSession();
    void revealInFolder(const QString &path);
    void sendByEmail();
    QStringList recentFiles() const;
    void addRecent(const QString &path, bool remove = false);
    QStringList pinnedFiles() const;
    void setPinned(const QString &path, bool pinned);

    // ---- sayfa ve yer imi komutları ----
    QList<int> selectedPages() const;
    void insertPagesFromFile();
    void deletePages();
    void extractPages();
    void movePages();
    void bookmarksEveryN();
    void bookmarksFromTextFile();
    void bookmarksExport(bool html);
    void bookmarksReplace();
    void bookmarksSort();
    void bookmarksValidate();

    // ---- güvenlik, görünüm, yardım ----
    void setPassword();
    void removePassword();
    void securityInfo();
    void wordCount();
    void preferences();
    void toggleDarkTheme();
    void toggleFullScreen();
    void showShortcuts();
    void showAbout();
    void registerFileAssociation();

    QSettings m_settings;
    QuickBar *m_quick = nullptr;
    Ribbon *m_ribbon = nullptr;
    QWidget *m_findBar = nullptr;
    QLineEdit *m_findEdit = nullptr;
    QTabWidget *m_tabs = nullptr;
    QStackedWidget *m_stack = nullptr;
    Backstage *m_backstage = nullptr;
    StartPage *m_start = nullptr;
    ThumbnailPanel *m_thumbs = nullptr;
    BookmarkPanel *m_bookmarks = nullptr;
    QDockWidget *m_dockThumbs = nullptr;
    QDockWidget *m_dockBookmarks = nullptr;
    QSpinBox *m_pageSpin = nullptr;
    QSpinBox *m_goSpin = nullptr;
    QLabel *m_pageTotal = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QLabel *m_hint = nullptr;
    QComboBox *m_zoomBox = nullptr;
    QHash<QString, QAction *> m_actions;
    QList<QAction *> m_docActions;
    QActionGroup *m_toolGroup = nullptr;
    QActionGroup *m_layoutGroup = nullptr;
    QList<bool> m_dockState;
    bool m_docksHidden = false;
    // bekleyen "geçici dosya" sekmeleri için önerilen ad
};

} // namespace pa::ui

#pragma once
// Metin okuma: Windows'ta SAPI (yüklü Türkçe ses varsa onu seçer), diğer sistemlerde espeak-ng.

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

namespace pa::ui {

class Speech : public QObject {
    Q_OBJECT
public:
    explicit Speech(QObject *parent = nullptr);
    ~Speech() override;
    bool available() const;
    QStringList voices() const;
    void setVoice(const QString &name);
    void setRate(int rate);            // -10 .. 10
    void speak(const QString &text);
    void pause();
    void resume();
    void stop();
    bool speaking() const;
    bool paused() const { return m_paused; }

signals:
    void finished();

private:
    void *m_voice = nullptr;           // Windows: ISpVoice*
    QProcess *m_proc = nullptr;
    bool m_paused = false;
    int m_rate = 0;
    QString m_voiceName;
};

} // namespace pa::ui

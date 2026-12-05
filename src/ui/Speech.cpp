#include "ui/Speech.h"

#include <QStandardPaths>
#include <QTimer>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sapi.h>
#else
#include <signal.h>
#include <sys/types.h>
#endif

namespace pa::ui {

#ifdef _WIN32

namespace {
ISpVoice *ses(void *p) { return static_cast<ISpVoice *>(p); }

// Ses belirteçlerini (yüklü sesler) listeler; ATL gerektiren sphelper.h kullanılmaz
IEnumSpObjectTokens *sesler(const wchar_t *kosul)
{
    ISpObjectTokenCategory *kat = nullptr;
    IEnumSpObjectTokens *e = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_ISpObjectTokenCategory,
                                   reinterpret_cast<void **>(&kat))) && kat) {
        if (SUCCEEDED(kat->SetId(SPCAT_VOICES, FALSE)))
            kat->EnumTokens(kosul, nullptr, &e);
        kat->Release();
    }
    return e;
}

QString aciklama(ISpObjectToken *t)
{
    WCHAR *ad = nullptr;
    QString s;
    if (SUCCEEDED(t->GetStringValue(nullptr, &ad)) && ad) {
        s = QString::fromWCharArray(ad);
        CoTaskMemFree(ad);
    }
    return s;
}
} // namespace

Speech::Speech(QObject *parent) : QObject(parent)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ISpVoice *v = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void **>(&v)))) {
        m_voice = v;
        // Türkçe ses varsa onu seç (dil kodu 041F)
        if (IEnumSpObjectTokens *e = sesler(L"Language=41F")) {
            ISpObjectToken *tr = nullptr;
            if (e->Next(1, &tr, nullptr) == S_OK && tr) {
                v->SetVoice(tr);
                tr->Release();
            }
            e->Release();
        }
    }
    // okuma bitişini denetle
    auto *t = new QTimer(this);
    t->setInterval(300);
    connect(t, &QTimer::timeout, this, [this] {
        static bool onceki = false;
        const bool simdi = speaking();
        if (onceki && !simdi && !m_paused)
            emit finished();
        onceki = simdi;
    });
    t->start();
}

Speech::~Speech()
{
    if (m_voice) {
        ses(m_voice)->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
        ses(m_voice)->Release();
    }
}

bool Speech::available() const { return m_voice != nullptr; }

QStringList Speech::voices() const
{
    QStringList l;
    IEnumSpObjectTokens *e = sesler(nullptr);
    if (!e)
        return l;
    ISpObjectToken *t = nullptr;
    while (e->Next(1, &t, nullptr) == S_OK) {
        l.append(aciklama(t));
        t->Release();
    }
    e->Release();
    return l;
}

void Speech::setVoice(const QString &name)
{
    m_voiceName = name;
    if (!m_voice)
        return;
    IEnumSpObjectTokens *e = sesler(nullptr);
    if (!e)
        return;
    ISpObjectToken *t = nullptr;
    while (e->Next(1, &t, nullptr) == S_OK) {
        const bool esit = aciklama(t) == name;
        if (esit)
            ses(m_voice)->SetVoice(t);
        t->Release();
        if (esit)
            break;
    }
    e->Release();
}

void Speech::setRate(int rate)
{
    m_rate = qBound(-10, rate, 10);
    if (m_voice)
        ses(m_voice)->SetRate(m_rate);
}

void Speech::speak(const QString &text)
{
    if (!m_voice)
        return;
    m_paused = false;
    ses(m_voice)->Resume();
    const std::wstring w = text.toStdWString();
    ses(m_voice)->Speak(w.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
}

void Speech::pause()
{
    if (m_voice && !m_paused) {
        ses(m_voice)->Pause();
        m_paused = true;
    }
}

void Speech::resume()
{
    if (m_voice && m_paused) {
        ses(m_voice)->Resume();
        m_paused = false;
    }
}

void Speech::stop()
{
    if (!m_voice)
        return;
    if (m_paused)
        ses(m_voice)->Resume();
    m_paused = false;
    ses(m_voice)->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
}

bool Speech::speaking() const
{
    if (!m_voice)
        return false;
    SPVOICESTATUS st{};
    ses(m_voice)->GetStatus(&st, nullptr);
    return st.dwRunningState == SPRS_IS_SPEAKING;
}

#else   // espeak-ng / espeak

namespace {
QString espeak()
{
    QString y = QStandardPaths::findExecutable(QStringLiteral("espeak-ng"));
    if (y.isEmpty())
        y = QStandardPaths::findExecutable(QStringLiteral("espeak"));
    return y;
}
} // namespace

Speech::Speech(QObject *parent) : QObject(parent) {}

Speech::~Speech() { stop(); }

bool Speech::available() const { return !espeak().isEmpty(); }

QStringList Speech::voices() const { return {QStringLiteral("tr"), QStringLiteral("en")}; }

void Speech::setVoice(const QString &name) { m_voiceName = name; }

void Speech::setRate(int rate) { m_rate = qBound(-10, rate, 10); }

void Speech::speak(const QString &text)
{
    stop();
    const QString prog = espeak();
    if (prog.isEmpty())
        return;
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::finished, this, [this] {
        if (m_proc) {
            m_proc->deleteLater();
            m_proc = nullptr;
        }
        if (!m_paused)
            emit finished();
    });
    m_proc->start(prog, {QStringLiteral("-v"), m_voiceName.isEmpty() ? QStringLiteral("tr") : m_voiceName,
                         QStringLiteral("-s"), QString::number(175 + m_rate * 12), QStringLiteral("--stdin")});
    m_proc->write(text.toUtf8());
    m_proc->closeWriteChannel();
    m_paused = false;
}

void Speech::pause()
{
#ifdef Q_OS_UNIX
    if (m_proc && !m_paused) {
        ::kill(pid_t(m_proc->processId()), SIGSTOP);
        m_paused = true;
    }
#endif
}

void Speech::resume()
{
#ifdef Q_OS_UNIX
    if (m_proc && m_paused) {
        ::kill(pid_t(m_proc->processId()), SIGCONT);
        m_paused = false;
    }
#endif
}

void Speech::stop()
{
    if (m_proc) {
        resume();
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(500);
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    m_paused = false;
}

bool Speech::speaking() const { return m_proc && m_proc->state() == QProcess::Running; }

#endif

} // namespace pa::ui

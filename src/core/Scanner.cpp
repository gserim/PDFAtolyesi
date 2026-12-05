#include "core/Scanner.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <vector>
#endif

namespace pa::scanner {

#ifdef _WIN32

namespace {

struct Com {
    Com() { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); }
};

// IDispatch yöntem çağrısı (geç bağlama). Argümanlar normal sırayla verilir.
HRESULT cagir(IDispatch *d, const wchar_t *ad, std::vector<VARIANT> args, VARIANT *sonuc)
{
    DISPID id = 0;
    LPOLESTR n = const_cast<LPOLESTR>(ad);
    HRESULT hr = d->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(hr))
        return hr;
    std::vector<VARIANT> ters(args.rbegin(), args.rend());   // IDispatch argümanları ters sırada ister
    DISPPARAMS dp{};
    dp.cArgs = UINT(ters.size());
    dp.rgvarg = ters.empty() ? nullptr : ters.data();
    EXCEPINFO ex{};
    UINT hataIdx = 0;
    return d->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, sonuc, &ex, &hataIdx);
}

VARIANT vInt(long v)
{
    VARIANT x;
    VariantInit(&x);
    x.vt = VT_I4;
    x.lVal = v;
    return x;
}

VARIANT vBool(bool v)
{
    VARIANT x;
    VariantInit(&x);
    x.vt = VT_BOOL;
    x.boolVal = v ? VARIANT_TRUE : VARIANT_FALSE;
    return x;
}

VARIANT vStr(const wchar_t *s)
{
    VARIANT x;
    VariantInit(&x);
    x.vt = VT_BSTR;
    x.bstrVal = SysAllocString(s);
    return x;
}

QString hrMetni(HRESULT hr)
{
    switch (static_cast<unsigned long>(hr)) {
    case 0x80210015: return QStringLiteral("Bilgisayara bağlı tarayıcı bulunamadı.");
    case 0x80210005: return QStringLiteral("Tarayıcı çevrimdışı ya da kapalı.");
    case 0x80210006: return QStringLiteral("Tarayıcı meşgul.");
    case 0x80210007: return QStringLiteral("Tarayıcının kapağı açık.");
    case 0x80210003: return QStringLiteral("Besleyicide kâğıt yok.");
    case 0x80210002: return QStringLiteral("Besleyicide kâğıt sıkışması var.");
    default: return QStringLiteral("Tarama başarısız (0x%1).").arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
    }
}

} // namespace

bool available()
{
    static Com once;
    CLSID clsid;
    return SUCCEEDED(CLSIDFromProgID(L"WIA.CommonDialog", &clsid));
}

QImage acquirePage(QString *error, void *)
{
    static Com once;
    if (error)
        error->clear();
    CLSID clsid;
    if (FAILED(CLSIDFromProgID(L"WIA.CommonDialog", &clsid))) {
        if (error)
            *error = QStringLiteral("Windows tarama bileşeni (WIA) bu bilgisayarda yok.");
        return {};
    }
    IDispatch *dlg = nullptr;
    HRESULT hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void **>(&dlg));
    if (FAILED(hr) || !dlg) {
        if (error)
            *error = QStringLiteral("Tarama bileşeni başlatılamadı.");
        return {};
    }
    // ShowAcquireImage(DeviceType=1 tarayıcı, Intent=0, Bias=0, FormatID=BMP, AlwaysSelectDevice=false, UseCommonUI=true, CancelError=false)
    VARIANT sonuc;
    VariantInit(&sonuc);
    hr = cagir(dlg, L"ShowAcquireImage",
               {vInt(1), vInt(0), vInt(0), vStr(L"{B96B3CAB-0728-11D3-9D7B-0000F81EF32E}"), vBool(false), vBool(true), vBool(false)}, &sonuc);
    QImage resim;
    if (FAILED(hr)) {
        if (error)
            *error = hrMetni(hr);
    } else if (sonuc.vt == VT_DISPATCH && sonuc.pdispVal) {
        QTemporaryDir dir;
        const QString yol = QDir(dir.path()).filePath(QStringLiteral("tarama.bmp"));
        VARIANT r2;
        VariantInit(&r2);
        const std::wstring wy = QDir::toNativeSeparators(yol).toStdWString();
        const HRESULT h2 = cagir(sonuc.pdispVal, L"SaveFile", {vStr(wy.c_str())}, &r2);
        VariantClear(&r2);
        if (SUCCEEDED(h2))
            resim = QImage(yol);
        if (resim.isNull() && error)
            *error = QStringLiteral("Taranan görüntü okunamadı.");
    }
    VariantClear(&sonuc);
    dlg->Release();
    return resim;
}

#else

bool available() { return false; }

QImage acquirePage(QString *error, void *)
{
    if (error)
        *error = QStringLiteral("Tarama yalnızca Windows'ta desteklenir.");
    return {};
}

#endif

} // namespace pa::scanner

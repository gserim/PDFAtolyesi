#pragma once
// Tarayıcıdan tarama. Windows'ta WIA (Windows Image Acquisition) otomasyon katmanı kullanılır:
// Windows'un kendi tarama penceresi açılır (cihaz seçimi, önizleme, çözünürlük, belge besleyici).
// Başka sistemlerde desteklenmez.

#include <QImage>
#include <QString>

namespace pa::scanner {

// Bu sistemde tarayıcı arayüzü var mı
bool available();

// Tarama penceresini açar ve bir sayfa alır. Kullanıcı vazgeçerse boş resim döner (error boş).
// Tarayıcı yoksa ya da hata olursa boş resim döner ve error doldurulur.
QImage acquirePage(QString *error, void *parentWindow = nullptr);

} // namespace pa::scanner

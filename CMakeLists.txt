cmake_minimum_required(VERSION 3.21)
project(PDFAtolyesi VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(MSVC)
    add_compile_options(/utf-8 /W3 /permissive-)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Concurrent)

# ---------------- MuPDF ----------------
set(MUPDF_ROOT "" CACHE PATH "MuPDF kurulum klasörü (include/ ve lib/ içerir)")
include(cmake/MuPDF.cmake)

# ---------------- çekirdek (arayüzden bağımsız) ----------------
add_library(pdfcore STATIC
    src/core/MuContext.cpp
    src/core/Document.cpp
    src/core/PageOps.cpp
    src/core/Outline.cpp
    src/core/Annotations.cpp
    src/core/PageMarks.cpp
    src/core/Editing.cpp
    src/core/Forms.cpp
    src/core/Signatures.cpp
    src/core/SignLtv.cpp
    src/core/Tagging.cpp
    src/core/Convert.cpp
    src/core/Layout.cpp
    src/core/VisualCompare.cpp
    src/core/DocExtras.cpp
    src/core/Barcode.cpp
    src/core/Batch.cpp
    src/core/Spell.cpp
    src/core/ScanClean.cpp
    src/core/Scanner.cpp
    src/core/PageObjects.cpp
    src/core/Reflow.cpp
    src/core/OfficeExport.cpp
)
# MuPDF Tesseract ile derlendiyse OCR açılır (Windows çözümü varsayılan olarak içerir)
if(WIN32)
    option(PA_OCR "MuPDF Tesseract OCR ile derlendi" ON)
else()
    option(PA_OCR "MuPDF Tesseract OCR ile derlendi" OFF)
endif()
if(PA_OCR)
    target_compile_definitions(pdfcore PRIVATE PA_HAVE_OCR)
endif()
if(WIN32)
    target_sources(pdfcore PRIVATE src/core/SignWindows.cpp)
    target_link_libraries(pdfcore PUBLIC ncrypt crypt32 ole32 oleaut32 uuid)
else()
    find_package(OpenSSL REQUIRED)
    target_sources(pdfcore PRIVATE src/core/SignOpenSSL.cpp)
    target_link_libraries(pdfcore PUBLIC OpenSSL::Crypto)
endif()
target_include_directories(pdfcore PUBLIC src)
target_link_libraries(pdfcore PUBLIC Qt6::Core Qt6::Gui MuPDF::MuPDF)

# ---------------- uygulama ----------------
set(UI_SOURCES
    src/main.cpp
    src/ui/Icons.cpp
    src/ui/Theme.cpp
    src/ui/Ribbon.cpp
    src/ui/QuickBar.cpp
    src/ui/Backstage.cpp
    src/ui/PageView.cpp
    src/ui/DocumentTab.cpp
    src/ui/Panels.cpp
    src/ui/StartPage.cpp
    src/ui/Dialogs.cpp
    src/ui/AnnotDialogs.cpp
    src/ui/MainWindow.cpp
    src/ui/MainWindowActions.cpp
    src/ui/MainWindowComments.cpp
    src/ui/MainWindowTools.cpp
    src/ui/Speech.cpp
    src/ui/SidePanels.cpp
    src/ui/MainWindowExtras.cpp
    resources/resources.qrc
)
if(WIN32)
    list(APPEND UI_SOURCES resources/app.rc)
endif()

add_executable(PDFAtolyesi WIN32 ${UI_SOURCES})
target_link_libraries(PDFAtolyesi PRIVATE pdfcore Qt6::Widgets Qt6::PrintSupport Qt6::Concurrent)
target_compile_definitions(PDFAtolyesi PRIVATE PROJECT_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_link_libraries(PDFAtolyesi PRIVATE sapi ole32)
endif()

# ---------------- testler ----------------
option(PDFATOLYESI_TESTS "Çekirdek testlerini derle" ON)
if(PDFATOLYESI_TESTS)
    enable_testing()
    add_executable(core_tests tests/core_tests.cpp)
    target_link_libraries(core_tests PRIVATE pdfcore)
    target_compile_definitions(core_tests PRIVATE FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")
    add_test(NAME core_tests COMMAND core_tests)
    add_executable(conv_tool tests/conv_tool.cpp)
    target_link_libraries(conv_tool PRIVATE pdfcore)
    add_executable(rf_dump tests/rf_dump.cpp)
    target_link_libraries(rf_dump PRIVATE pdfcore)
    add_executable(extra_tests tests/extra_tests.cpp)
    target_link_libraries(extra_tests PRIVATE pdfcore)
    target_compile_definitions(extra_tests PRIVATE FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")
    add_test(NAME extra_tests COMMAND extra_tests)
endif()

install(TARGETS PDFAtolyesi RUNTIME DESTINATION .)

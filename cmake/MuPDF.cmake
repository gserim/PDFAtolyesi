# MuPDF'i bulur ve MuPDF::MuPDF hedefini oluşturur.
# Linux/macOS: 'make install-libs prefix=...' çıktısı (libmupdf.a + libmupdf-third.a)
# Windows: platform/win32 çözümünden derlenen tüm .lib dosyaları MUPDF_ROOT/lib altına kopyalanır.

if(NOT MUPDF_ROOT)
    message(FATAL_ERROR "MUPDF_ROOT belirtilmedi. Örnek: -DMUPDF_ROOT=C:/mupdf-kurulum")
endif()

find_path(MUPDF_INCLUDE_DIR mupdf/fitz.h PATHS "${MUPDF_ROOT}/include" NO_DEFAULT_PATH REQUIRED)

add_library(MuPDF::MuPDF INTERFACE IMPORTED)
target_include_directories(MuPDF::MuPDF INTERFACE "${MUPDF_INCLUDE_DIR}")

if(WIN32)
    file(GLOB MUPDF_LIBS "${MUPDF_ROOT}/lib/*.lib")
    if(NOT MUPDF_LIBS)
        message(FATAL_ERROR "${MUPDF_ROOT}/lib içinde .lib dosyası yok")
    endif()
    target_link_libraries(MuPDF::MuPDF INTERFACE ${MUPDF_LIBS} crypt32 advapi32 user32 gdi32 comdlg32 shell32)
else()
    find_library(MUPDF_LIB mupdf PATHS "${MUPDF_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(MUPDF_THIRD_LIB mupdf-third PATHS "${MUPDF_ROOT}/lib" NO_DEFAULT_PATH)
    set(_libs "${MUPDF_LIB}")
    if(MUPDF_THIRD_LIB)
        list(APPEND _libs "${MUPDF_THIRD_LIB}")
    endif()
    find_package(OpenSSL QUIET)
    if(OpenSSL_FOUND)
        list(APPEND _libs OpenSSL::Crypto)
    endif()
    find_package(Threads REQUIRED)
    target_link_libraries(MuPDF::MuPDF INTERFACE ${_libs} Threads::Threads m stdc++)
endif()
message(STATUS "MuPDF: ${MUPDF_INCLUDE_DIR}")

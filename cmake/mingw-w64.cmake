# SPDX-License-Identifier: GPL-2.0-or-later
# Cross build for Windows on Linux:
#   cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DWIN_SYSROOT=<path>
# WIN_SYSROOT contains mingw64/ with the libraries fetched by scripts/fetch-windows-sysroot.sh.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(WIN_SYSROOT "$ENV{WIN_SYSROOT}" CACHE PATH "Directory that contains mingw64/")
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES WIN_SYSROOT)
set(CMAKE_FIND_ROOT_PATH ${WIN_SYSROOT}/mingw64 /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(ENV{PKG_CONFIG_LIBDIR} ${WIN_SYSROOT}/mingw64/lib/pkgconfig)
# As in MSYS2, where mingw64/include is always searched (devourer includes <libusb-1.0/libusb.h>).
set(CMAKE_C_FLAGS_INIT "-idirafter ${WIN_SYSROOT}/mingw64/include")
set(CMAKE_CXX_FLAGS_INIT "-idirafter ${WIN_SYSROOT}/mingw64/include")

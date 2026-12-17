# Debian multiarch cross toolchain (x86_64 -> aarch64).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(PKG_CONFIG_EXECUTABLE /usr/bin/aarch64-linux-gnu-pkg-config CACHE FILEPATH "")
# Libraries Debian doesn't have (rnnoise, tg_owt) are built by build-deps.sh into CONTRAIL_DEPS
# (set by the container: /src/deps-aarch64 for the phone's FuriOS build, /src/deps-aarch64-trixie for the release).
if(DEFINED ENV{CONTRAIL_DEPS})
  set(CONTRAIL_DEPS $ENV{CONTRAIL_DEPS})
else()
  set(CONTRAIL_DEPS /src/deps-aarch64)
endif()
set(CMAKE_PREFIX_PATH ${CONTRAIL_DEPS}/prefix /usr/lib/aarch64-linux-gnu/cmake)
# Target binaries run through qemu-user when packaging (gio-querymodules).
set(CMAKE_CROSSCOMPILING_EMULATOR /usr/bin/qemu-aarch64 CACHE FILEPATH "")
# Host tools (cmake, pkg-config, etc.) come from the host, libraries/headers for the target.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)

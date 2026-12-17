# Native x86_64 build in the desktop container (Containerfile.desktop).
# Libraries Debian doesn't have (rnnoise, tg_owt) are built by build-deps.sh into /src/deps-x86_64.
set(CMAKE_PREFIX_PATH /src/deps-x86_64/prefix)

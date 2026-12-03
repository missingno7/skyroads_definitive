# Source from Git Bash: puts CMake, Ninja and the MinGW-w64 compiler on PATH.
#
#   source tools/env.sh
#
# CMake and Ninja are the ones Visual Studio 2022 installs (any edition);
# the compiler is MSYS2's MinGW-w64 in C:\msys64, or the folder named by
# SKYROADS_MINGW. A shell that already has cmake, ninja and g++ on PATH
# (an MSYS2 MINGW64 shell, for one) does not need this file.
mingw="${SKYROADS_MINGW:-/c/msys64/mingw64}"
if [ -d "$mingw/bin" ]; then
    PATH="$mingw/bin:$PATH"
else
    echo "tools/env.sh: no MinGW-w64 in $mingw (set SKYROADS_MINGW)" >&2
fi
for edition in Community Professional Enterprise BuildTools; do
    vs_cmake="/c/Program Files/Microsoft Visual Studio/2022/$edition/Common7/IDE/CommonExtensions/Microsoft/CMake"
    if [ -d "$vs_cmake" ]; then
        PATH="$vs_cmake/CMake/bin:$vs_cmake/Ninja:$PATH"
        break
    fi
done
export PATH
unset mingw edition vs_cmake

# Source from Git Bash: puts the Windows build toolchain on PATH.
VSCM="/c/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake"
export PATH="$VSCM/CMake/bin:$VSCM/Ninja:/c/msys64/mingw64/bin:$PATH"

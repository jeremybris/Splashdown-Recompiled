#pragma once
// Linux: the Windows types the shared renderer code names, from the adapter header DXC ships for Linux
#include <dxc/WinAdapter.h>

#include <cstdint>
#include <cstdlib>
#include <cwchar>

#ifndef MAX_PATH
#define MAX_PATH 4096
#endif
using HWND = void*;
using HMONITOR = void*;
using UINT64 = uint64_t;
using INT = int;
using FLOAT = float;
struct RECT {
    LONG left, top, right, bottom;
};

#include <cstdio>
#include <string>
// a file by its path, the mode in wide characters as Windows' has it
inline FILE* _wfopen(const char* path, const wchar_t* mode) {
    std::string narrow;
    for (; *mode; mode++) narrow += char(*mode);
    return std::fopen(path, narrow.c_str());
}

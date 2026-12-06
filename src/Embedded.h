#pragma once
// Files from assets/ compiled into the executable by tools/embed.cmake.

#include <cstddef>
#include <cstring>

struct EmbeddedFile
{
    const char*          path;   // relative to assets/, e.g. "fonts/Nunito-Regular.ttf"
    const unsigned char* data;   // always followed by a 0 byte
    int                  size;   // size in bytes, without the trailing 0
};

extern const EmbeddedFile g_embeddedFiles[];
extern const int          g_embeddedFileCount;

inline const EmbeddedFile* FindEmbeddedFile(const char* path)
{
    for (int i = 0; i < g_embeddedFileCount; i++)
        if (std::strcmp(g_embeddedFiles[i].path, path) == 0)
            return &g_embeddedFiles[i];
    return nullptr;
}

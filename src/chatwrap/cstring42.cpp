/* The MFC 4.2 CString subset the chatwrap skeleton needs.
 *
 * Layout-compatible with MFC42.DLL: a CString is one char* pointing just
 * past a CStringData header { long nRefs; int nDataLength; int
 * nAllocLength; char chars[]; }. Client code reads the length at data-8,
 * which is how the layout was confirmed (vchat20.exe 0x004186d0).
 *
 * WARNING (allocator pairing): buffers here come from this module's CRT
 * malloc. A real MFC42 caller frees with MFC42/MSVCRT.dll - a different
 * heap under a modern toolchain. Until the drop-in allocates through
 * MFC42's own routines, only the immortal empty string below (nRefs -1,
 * never freed, the afxEmptyString convention) is safe to hand across.
 * The skeleton returns only empty strings; keep it that way until the
 * allocator question in docs/chatwrap-dropin-plan.md is settled.
 */
#include <stdlib.h>
#include <string.h>
#include "chatwrap.h"

namespace {
struct CStringData {
    long nRefs;
    int nDataLength;
    int nAllocLength;
};

struct EmptyString {
    CStringData header;
    char ch;
};

EmptyString g_empty = {{-1, 0, 0}, '\0'};

CStringData *data_of(const CString *s)
{
    return reinterpret_cast<CStringData *>(
        const_cast<char *>(static_cast<const char *>(*s))) - 1;
}

void release(CString *s)
{
    CStringData *data = data_of(s);
    if (data != &g_empty.header && --data->nRefs == 0)
        free(data);
}

char *alloc_chars(const char *text)
{
    size_t length = strlen(text);
    CStringData *data = static_cast<CStringData *>(
        malloc(sizeof(CStringData) + length + 1));
    if (!data)
        return &g_empty.ch;
    data->nRefs = 1;
    data->nDataLength = static_cast<int>(length);
    data->nAllocLength = static_cast<int>(length);
    char *chars = reinterpret_cast<char *>(data + 1);
    memcpy(chars, text, length + 1);
    return chars;
}
} // namespace

CString::CString() : m_pchData(&g_empty.ch) {}
CString::CString(const char *text) : m_pchData(alloc_chars(text ? text : "")) {}

CString::CString(const CString &other) : m_pchData(other.m_pchData)
{
    CStringData *data = data_of(this);
    if (data != &g_empty.header)
        data->nRefs++;
}

CString::~CString() { release(this); }

CString &CString::operator=(const CString &other)
{
    if (m_pchData != other.m_pchData) {
        release(this);
        m_pchData = other.m_pchData;
        CStringData *data = data_of(this);
        if (data != &g_empty.header)
            data->nRefs++;
    }
    return *this;
}

CString &CString::operator=(const char *text)
{
    release(this);
    m_pchData = alloc_chars(text ? text : "");
    return *this;
}

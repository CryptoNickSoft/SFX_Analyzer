#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <richedit.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <climits>

#include "appversion.h"

#ifndef EM_HIDESELECTION
#define EM_HIDESELECTION (WM_USER + 63)
#endif

enum {
    ID_TAB = 1000, ID_CFG, ID_PARAMS, ID_INFO, ID_VERPAGE, ID_MANIFEST, ID_STRUCTBAR,
    ID_OPEN, ID_REFRESH, ID_PATH, ID_STATUS,
    ID_FIND_LABEL, ID_FIND_EDIT, ID_FIND_NEXT, ID_FIND_CLOSE,
    ID_FILE_OPEN = 2001, ID_FILE_REFRESH, ID_FILE_SAVEAS, ID_FILE_COPY, ID_FILE_COPYALL,
    ID_FILE_EXPLORE, ID_FILE_EXIT,
    ID_VIEW_WRAP = 2101, ID_VIEW_IN, ID_VIEW_OUT, ID_VIEW_RESET, ID_VIEW_FIND,
    ID_HELP_CHM = 2201, ID_HELP_ABOUT
};

enum { PAGE_CFG = 0, PAGE_PARAMS, PAGE_VER, PAGE_INFO, PAGE_MANIFEST };

static const size_t NPOS = (size_t)-1;

struct SfxInfo {
    bool ok = false;
    bool isPlain7z = false;
    std::wstring path;
    std::wstring err;
    unsigned long long fileSize = 0;
    unsigned long long cfgOffset = 0;
    unsigned long long cfgLength = 0;
    unsigned long long archiveOffset = 0;
    unsigned long long archiveSize = 0;
    std::wstring encoding;
    std::wstring how;
    std::wstring text;
};

struct SfxParam {
    std::wstring key;
    std::wstring value;
    const wchar_t* desc = nullptr;
    int section = 0;
};

struct CmdBlock {
    std::wstring key;
    std::wstring text;
};

struct SfxDoc {
    SfxInfo info;
    std::vector<SfxParam> params;
    std::vector<CmdBlock> cmds;
    std::vector<std::wstring> warnings;
    int unknown = 0;
    unsigned long long iconBytes = 0;
    unsigned long long versionBytes = 0;
    int iconCount = 0;
    int versionCount = 0;
    std::vector<std::pair<unsigned long long, unsigned long long>> iconSegs;
    std::vector<std::pair<unsigned long long, unsigned long long>> versionSegs;
};

struct App {
    HINSTANCE inst = nullptr;
    HWND wnd = nullptr;
    HWND tab = nullptr;
    HWND cfg = nullptr;
    HWND par = nullptr;
    HWND info = nullptr;
    HWND ver = nullptr;
    HWND man = nullptr;
    HWND bar = nullptr;
    HWND status = nullptr;
    HWND path = nullptr;
    HWND openBtn = nullptr;
    HWND refreshBtn = nullptr;
    HWND findLabel = nullptr;
    HWND findEdit = nullptr;
    HWND findNext = nullptr;
    HWND findClose = nullptr;
    HFONT font = nullptr;
    HFONT bold = nullptr;
    HFONT mono = nullptr;
    HFONT cfgFont = nullptr;
    HMODULE rich = nullptr;
    int page = 0;
    int cfgPt = 11;
    bool wrap = true;
    bool findOn = false;
    int dpi = 96;
    SfxDoc doc;
    std::wstring normCfg;
    std::wstring normMan;
    std::wstring lastNeedle;
    RECT savedRect = {};
    bool hasSavedRect = false;
};

static App g;

static int D(int v) { return MulDiv(v, g.dpi, 96); }

static std::wstring Trim(const std::wstring& s)
{
    size_t b = 0, e = s.size();
    while (b < e && iswspace(s[b])) b++;
    while (e > b && iswspace(s[e - 1])) e--;
    return s.substr(b, e - b);
}

static std::wstring FormatSize(unsigned long long v)
{
    bool kb = (v < (1024ULL * 1024ULL));
    double val = kb ? (double)v / 1024.0 : (double)v / (1024.0 * 1024.0);
    const wchar_t* unit = kb ? L"КБ" : L"МБ";
    wchar_t raw[64];
    swprintf_s(raw, L"%.2f %s", val, unit);
    std::wstring out(raw);
    for (size_t i = 0; i < out.size(); i++)
        if (out[i] == L'.') out[i] = L',';
    return out;
}

static std::string ToUtf8(const std::wstring& w)
{
    std::string r;
    if (w.empty()) return r;
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return r;
    r.resize(n);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &r[0], n, nullptr, nullptr);
    return r;
}

static std::wstring ExeDir()
{
    wchar_t p[MAX_PATH * 4] = { 0 };
    GetModuleFileNameW(nullptr, p, MAX_PATH * 4);
    std::wstring s(p);
    size_t slash = s.find_last_of(L"\\/");
    if (slash != std::wstring::npos) s.resize(slash + 1);
    return s;
}

static std::wstring FileNameOf(const std::wstring& path)
{
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

static std::wstring NormalizeNewlines(const std::wstring& in)
{
    std::wstring out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        wchar_t c = in[i];
        if (c == L'\r') {
            out.push_back(L'\r');
            if (i + 1 < in.size() && in[i + 1] == L'\n') i++;
        } else if (c == L'\n') {
            out.push_back(L'\r');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

static std::wstring CrlfText(const std::wstring& in)
{
    std::wstring cr = NormalizeNewlines(in), out;
    out.reserve(cr.size() + 64);
    for (size_t i = 0; i < cr.size(); i++) {
        if (cr[i] == L'\r') out += L"\r\n";
        else out.push_back(cr[i]);
    }
    return out;
}

static std::wstring GetText(HWND h)
{
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return std::wstring();
    std::wstring s((size_t)n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize((size_t)n);
    return s;
}

static void SetStatusText(const std::wstring& s)
{
    if (g.status) SendMessageW(g.status, SB_SETTEXTW, 0, (LPARAM)s.c_str());
}

static bool FileExists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ReadHead(const std::wstring& path, size_t maxBytes, std::vector<unsigned char>& buf,
                     unsigned long long& size, std::wstring& err)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        err = L"Не удалось открыть файл: " + path;
        return false;
    }
    LARGE_INTEGER li;
    ZeroMemory(&li, sizeof(li));
    if (!GetFileSizeEx(f, &li)) {
        CloseHandle(f);
        err = L"Не удалось определить размер файла.";
        return false;
    }
    size = (unsigned long long)li.QuadPart;
    if (size == 0) {
        CloseHandle(f);
        err = L"Файл пуст.";
        return false;
    }
    unsigned long long want = (std::min)((unsigned long long)maxBytes, size);
    buf.resize((size_t)want);
    DWORD got = 0;
    BOOL ok = ReadFile(f, buf.data(), (DWORD)want, &got, nullptr);
    CloseHandle(f);
    if (!ok || got == 0) {
        err = L"Не удалось прочитать файл.";
        return false;
    }
    buf.resize(got);
    return true;
}

static size_t FindLastN(const std::vector<unsigned char>& b, const void* needle, size_t len, size_t before)
{
    if (len == 0 || b.size() < len) return NPOS;
    size_t maxStart = b.size() - len;
    if (before > maxStart + 1) before = maxStart + 1;
    size_t found = NPOS;
    const unsigned char* p = (const unsigned char*)needle;
    for (size_t i = 0; i < before; i++)
        if (memcmp(&b[i], p, len) == 0) found = i;
    return found;
}

static size_t FindNFrom(const std::vector<unsigned char>& b, const void* needle, size_t len, size_t from)
{
    if (len == 0 || b.size() < len) return NPOS;
    const unsigned char* p = (const unsigned char*)needle;
    for (size_t i = from; i + len <= b.size(); i++)
        if (memcmp(&b[i], p, len) == 0) return i;
    return NPOS;
}

static bool LooksPrintable(const std::wstring& s)
{
    if (s.empty()) return false;
    size_t bad = 0;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'\r' || c == L'\n' || c == L'\t') continue;
        if (c < 32) bad++;
    }
    return bad * 100 <= s.size() * 2;
}

static bool DecodeTextBlock(const unsigned char* p, size_t n, bool preferUtf8,
                            std::wstring& out, std::wstring& enc)
{
    if (n == 0) return false;
    int need = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char*)p, (int)n, nullptr, 0);
    if (need > 0) {
        out.resize((size_t)need);
        MultiByteToWideChar(CP_UTF8, 0, (const char*)p, (int)n, &out[0], need);
        enc = L"UTF-8";
    } else {
        if (preferUtf8) return false;
        need = MultiByteToWideChar(CP_ACP, 0, (const char*)p, (int)n, nullptr, 0);
        if (need <= 0) return false;
        out.resize((size_t)need);
        MultiByteToWideChar(CP_ACP, 0, (const char*)p, (int)n, &out[0], need);
        enc = L"ANSI (CP1251)";
    }
    if (!out.empty() && out[0] == 0xFEFF) out.erase(0, 1);
    return true;
}

static bool LooksLikeConfig(const std::wstring& t)
{
    if (t.size() < 4 || !LooksPrintable(t)) return false;
    size_t p = 0;
    int good = 0;
    while (p < t.size()) {
        size_t e = t.find_first_of(L"\r\n", p);
        std::wstring line = Trim(t.substr(p, e == NPOS ? NPOS : e - p));
        if (line.size() > 2 && line[0] != L';' && line[0] != L'[') {
            size_t eq = line.find(L'=');
            if (eq != NPOS && eq > 0 && eq + 1 < line.size()) good++;
        }
        if (good >= 1) return true;
        if (e == NPOS) break;
        p = e + 1;
    }
    return false;
}

static bool InspectSfx(const std::wstring& path, SfxInfo& info)
{
    info = SfxInfo();
    info.path = path;
    std::vector<unsigned char> buf;
    unsigned long long size = 0;
    std::wstring err;
    if (!ReadHead(path, 32u << 20, buf, size, err)) {
        info.err = err;
        return false;
    }
    info.fileSize = size;

    static const unsigned char sig[6] = { 0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C };
    if (buf.size() >= 6 && memcmp(buf.data(), sig, 6) == 0) {
        info.isPlain7z = true;
        info.err = L"Файл начинается с сигнатуры 7z — это обычный архив, а не SFX-инсталлятор.";
        return false;
    }

    size_t cfgBegin = NPOS;
    bool cfgUtf8 = true;
    {
        const char* utf8mark = ";!@Install@!UTF-8!";
        const char* ansimark = ";!@Install@!ANSI!";
        size_t u = FindNFrom(buf, utf8mark, strlen(utf8mark), 0);
        size_t a = FindNFrom(buf, ansimark, strlen(ansimark), 0);
        if (u != NPOS && (a == NPOS || u < a)) { cfgBegin = u; cfgUtf8 = true; }
        else if (a != NPOS) { cfgBegin = a; cfgUtf8 = false; }
    }
    if (cfgBegin != NPOS) {
        const char* endPrefix = ";!@InstallEnd@";
        size_t epl = strlen(endPrefix);
        size_t end = NPOS;
        for (size_t p = cfgBegin; ; ) {
            size_t q = FindNFrom(buf, endPrefix, epl, p);
            if (q == NPOS) break;
            size_t r = q + epl;
            size_t stop = q + epl + 32;
            if (stop > buf.size()) stop = buf.size();
            while (r < stop && buf[r] != '!') r++;
            size_t after = (r < buf.size() && buf[r] == '!') ? r + 1 : q + epl;
            end = after;
            p = after;
        }
        if (end != NPOS && end > cfgBegin) {
            size_t len = end - cfgBegin;
            std::wstring text, enc;
            if ((DecodeTextBlock(&buf[cfgBegin], len, cfgUtf8, text, enc) ||
                 DecodeTextBlock(&buf[cfgBegin], len, !cfgUtf8, text, enc)) &&
                !text.empty()) {
                if (cfgUtf8 && cfgBegin >= 3 &&
                    buf[cfgBegin - 3] == 0xEF && buf[cfgBegin - 2] == 0xBB &&
                    buf[cfgBegin - 1] == 0xBF)
                    enc = L"UTF-8-BOM";
                info.text = text;
                info.encoding = enc;
                info.how = std::wstring(L"маркер ") + (cfgUtf8 ? L";!@Install@!UTF-8!" : L";!@Install@!ANSI!");
                info.cfgOffset = cfgBegin;
                info.cfgLength = len;
                info.ok = true;
            }
        }
    }

    if (!info.ok) {
        size_t s = FindLastN(buf, sig, 6, buf.size());
        if (s == NPOS) {
            info.err = L"Маркеры ;!@Install@!UTF-8! / ;!@Install@!ANSI! не найдены, "
                       L"сигнатуры 7z в первых " + FormatSize(buf.size()) + L" нет.";
            return false;
        }
        size_t b = s;
        size_t limit = (s > (2u << 20)) ? (s - (2u << 20)) : 0;
        while (b > limit) {
            unsigned char c = buf[b - 1];
            if (c == 0) break;
            if (c != '\r' && c != '\n' && c != '\t' && c < 0x20) break;
            b--;
        }
        size_t len = s - b;
        if (len < 8) {
            info.err = L"Перед архивом нет текстового блока конфигурации.";
            return false;
        }
        std::wstring text, enc;
        if (!DecodeTextBlock(&buf[b], len, true, text, enc) &&
            !DecodeTextBlock(&buf[b], len, false, text, enc)) {
            info.err = L"Блок перед архивом не похож на текст конфигурации.";
            return false;
        }
        text = Trim(text);
        if (!LooksLikeConfig(text)) {
            info.err = L"Блок перед архивом не содержит параметров конфигурации.";
            return false;
        }
        info.text = text;
        if (enc == L"UTF-8" && b + 3 <= buf.size() &&
            buf[b] == 0xEF && buf[b + 1] == 0xBB && buf[b + 2] == 0xBF)
            enc = L"UTF-8-BOM";
        info.encoding = enc;
        info.how = L"текст перед сигнатурой 7z (маркеров нет)";
        info.cfgOffset = b;
        info.cfgLength = len;
        info.ok = true;
    }

    if (info.ok) {
        size_t after = (size_t)(info.cfgOffset + info.cfgLength);
        size_t a = (after < buf.size()) ? FindNFrom(buf, sig, 6, after) : NPOS;
        if (a != NPOS) {
            info.archiveOffset = a;
            info.archiveSize = info.fileSize > a ? info.fileSize - a : 0;
        }
    }
    return info.ok;
}

struct PeInfo {
    bool ok = false;
    std::wstring err;
    std::wstring kind;
    std::wstring machine;
    std::wstring subsystem;
    int sections = 0;
    unsigned long long imageSize = 0;
    unsigned long long checksum = 0;
    unsigned long long timeStamp = 0;
    int linkerMajor = 0;
    int linkerMinor = 0;
    bool hasSignature = false;
    unsigned long long signatureSize = 0;
    bool upx = false;
    std::wstring upxHow;
    std::wstring sectionNames;
    std::vector<std::pair<unsigned long long, unsigned long long>> iconSegs;
    std::vector<std::pair<unsigned long long, unsigned long long>> versionSegs;
};

static WORD Rd16(const unsigned char* p)
{
    WORD v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static DWORD Rd32(const unsigned char* p)
{
    DWORD v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static std::wstring FormatFileTime(const FILETIME& ft)
{
    FILETIME local;
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) return std::wstring();
    wchar_t b[64];
    swprintf_s(b, L"%02d.%02d.%04d %02d:%02d:%02d",
               st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond);
    return b;
}

static std::wstring FormatUnixTime(unsigned long long seconds)
{
    unsigned long long t = (seconds + 11644473600ull) * 10000000ull;
    ULARGE_INTEGER u;
    u.QuadPart = t;
    FILETIME ft;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    return FormatFileTime(ft);
}

static std::wstring AttributesText(DWORD attr)
{
    struct Item { DWORD bit; const wchar_t* name; };
    static const Item items[] = {
        { FILE_ATTRIBUTE_READONLY, L"только чтение" },
        { FILE_ATTRIBUTE_HIDDEN, L"скрытый" },
        { FILE_ATTRIBUTE_SYSTEM, L"системный" },
        { FILE_ATTRIBUTE_ARCHIVE, L"архивный" },
        { FILE_ATTRIBUTE_COMPRESSED, L"сжатый" },
        { FILE_ATTRIBUTE_ENCRYPTED, L"зашифрованный" },
        { FILE_ATTRIBUTE_SPARSE_FILE, L"разреженный" },
        { FILE_ATTRIBUTE_REPARSE_POINT, L"точка повторной обработки" }
    };
    std::wstring out;
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        if (attr & items[i].bit) {
            if (!out.empty()) out += L", ";
            out += items[i].name;
        }
    }
    return out;
}

static bool ReadPeInfo(const std::wstring& path, PeInfo& pi)
{
    pi = PeInfo();
    std::vector<unsigned char> buf;
    unsigned long long size = 0;
    std::wstring err;
    if (!ReadHead(path, 1u << 20, buf, size, err)) {
        pi.err = err;
        return false;
    }
    if (buf.size() < sizeof(IMAGE_DOS_HEADER) || buf[0] != 'M' || buf[1] != 'Z') {
        pi.err = L"нет DOS-заголовка (не exe)";
        return false;
    }
    IMAGE_DOS_HEADER dos;
    memcpy(&dos, buf.data(), sizeof(dos));
    size_t peOff = (size_t)dos.e_lfanew;
    if (peOff == 0 || peOff + 4 + sizeof(IMAGE_FILE_HEADER) > buf.size()) {
        pi.err = L"заголовок PE за пределами первых 1 МБ";
        return false;
    }
    const unsigned char* p = buf.data() + peOff;
    if (p[0] != 'P' || p[1] != 'E' || p[2] != 0 || p[3] != 0) {
        pi.err = L"нет подписи PE";
        return false;
    }
    IMAGE_FILE_HEADER fh;
    memcpy(&fh, p + 4, sizeof(fh));
    size_t optOff = peOff + 4 + sizeof(IMAGE_FILE_HEADER);
    if (fh.SizeOfOptionalHeader < 68 || optOff + fh.SizeOfOptionalHeader > buf.size()) {
        pi.err = L"некорректный заголовок PE";
        return false;
    }
    const unsigned char* o = buf.data() + optOff;
    WORD magic = Rd16(o);
    pi.kind = (magic == 0x10B) ? L"PE32" : (magic == 0x20B) ? L"PE32+" : L"неизвестный";
    pi.linkerMajor = o[2];
    pi.linkerMinor = o[3];
    pi.imageSize = Rd32(o + 56);
    pi.checksum = Rd32(o + 64);
    WORD sub = Rd16(o + 68);
    switch (sub) {
    case 1: pi.subsystem = L"Native (драйвер)"; break;
    case 2: pi.subsystem = L"Windows GUI"; break;
    case 3: pi.subsystem = L"Windows CUI (консоль)"; break;
    case 9: pi.subsystem = L"Windows CE"; break;
    case 10: pi.subsystem = L"EFI"; break;
    default: pi.subsystem = L"код " + std::to_wstring(sub); break;
    }
    switch (fh.Machine) {
    case IMAGE_FILE_MACHINE_I386: pi.machine = L"x86 (i386)"; break;
    case IMAGE_FILE_MACHINE_AMD64: pi.machine = L"x64 (AMD64)"; break;
    case IMAGE_FILE_MACHINE_ARM64: pi.machine = L"ARM64"; break;
    case IMAGE_FILE_MACHINE_ARM: pi.machine = L"ARM"; break;
    case IMAGE_FILE_MACHINE_IA64: pi.machine = L"IA64"; break;
    default: {
        wchar_t b[32];
        swprintf_s(b, L"0x%04X", fh.Machine);
        pi.machine = b;
        break;
    }
    }
    pi.sections = fh.NumberOfSections;
    pi.timeStamp = fh.TimeDateStamp;

    struct SecInfo {
        DWORD va;
        DWORD vsize;
        DWORD rawPtr;
        DWORD rawSize;
    };
    std::vector<SecInfo> secs;

    size_t secOff = optOff + fh.SizeOfOptionalHeader;
    bool upxNamed = false;
    bool upxZeroData = false;
    if (secOff <= buf.size()) {
        for (int i = 0; i < fh.NumberOfSections; i++) {
            size_t shOff = secOff + (size_t)i * 40;
            if (shOff + 40 > buf.size()) break;
            const unsigned char* sh = buf.data() + shOff;
            SecInfo si;
            si.va = Rd32(sh + 12);
            si.vsize = Rd32(sh + 8);
            si.rawPtr = Rd32(sh + 20);
            si.rawSize = Rd32(sh + 16);
            secs.push_back(si);
            char rawName[9] = { 0 };
            memcpy(rawName, sh, 8);
            std::wstring wname;
            for (int k = 0; k < 8 && rawName[k]; k++)
                wname.push_back((wchar_t)(unsigned char)rawName[k]);
            if (!pi.sectionNames.empty()) pi.sectionNames += L", ";
            pi.sectionNames += wname;
            std::wstring upper = wname;
            for (size_t k = 0; k < upper.size(); k++)
                upper[k] = (wchar_t)towupper(upper[k]);
            if (upper.size() >= 3 && upper.compare(0, 3, L"UPX") == 0) upxNamed = true;
            if (upper == L"UPX0") {
                DWORD vsize = Rd32(sh + 8);
                DWORD rawsize = Rd32(sh + 16);
                if (vsize > 0 && rawsize == 0) upxZeroData = true;
            }
        }
    }
    bool upxSig = false;
    for (size_t i = 0; i + 4 <= buf.size(); i++) {
        if (buf[i] == 'U' && buf[i + 1] == 'P' && buf[i + 2] == 'X' && buf[i + 3] == '!') {
            upxSig = true;
            break;
        }
    }
    if (upxNamed || upxZeroData || upxSig) {
        pi.upx = true;
        if (upxNamed) pi.upxHow = L"секции UPX";
        if (upxZeroData) {
            if (!pi.upxHow.empty()) pi.upxHow += L", ";
            pi.upxHow += L"UPX0 без данных";
        }
        if (upxSig) {
            if (!pi.upxHow.empty()) pi.upxHow += L", ";
            pi.upxHow += L"сигнатура UPX!";
        }
    }
    size_t dirBase = (magic == 0x20B) ? 112 : 96;
    size_t nrvaOff = (magic == 0x20B) ? 108 : 92;
    if (fh.SizeOfOptionalHeader >= nrvaOff + 4) {
        DWORD nrva = Rd32(o + nrvaOff);
        if (nrva > 4 && fh.SizeOfOptionalHeader >= dirBase + 5 * 8) {
            DWORD secSize = Rd32(o + dirBase + 4 * 8 + 4);
            DWORD secOff = Rd32(o + dirBase + 4 * 8);
            if (secSize > 0) {
                pi.hasSignature = true;
                pi.signatureSize = secSize;
            }
            (void)secOff;
        }
    }

    DWORD resRva = 0;
    if (fh.SizeOfOptionalHeader >= dirBase + 3 * 8)
        resRva = Rd32(o + dirBase + 2 * 8);
    if (resRva != 0) {
        auto rvaToFile = [&](DWORD rva, size_t& off) -> bool {
            for (size_t i = 0; i < secs.size(); i++) {
                const SecInfo& sc = secs[i];
                DWORD span = sc.vsize > sc.rawSize ? sc.vsize : sc.rawSize;
                if (rva >= sc.va && rva < sc.va + span) {
                    size_t pos = (size_t)sc.rawPtr + (rva - sc.va);
                    if (pos < buf.size()) {
                        off = pos;
                        return true;
                    }
                    return false;
                }
            }
            return false;
        };
        size_t rsrcOff = 0;
        if (rvaToFile(resRva, rsrcOff)) {
            struct Frame {
                size_t off;
                int level;
                DWORD type;
            };
            std::vector<Frame> stack;
            stack.push_back({ rsrcOff, 0, 0 });
            while (!stack.empty()) {
                Frame f = stack.back();
                stack.pop_back();
                if (f.off + 16 > buf.size()) continue;
                const unsigned char* d = buf.data() + f.off;
                int count = (int)Rd16(d + 12) + (int)Rd16(d + 14);
                if (count <= 0 || count > 4096) continue;
                size_t entBase = f.off + 16;
                if (entBase + (size_t)count * 8 > buf.size()) continue;
                for (int i = 0; i < count; i++) {
                    const unsigned char* e = buf.data() + entBase + (size_t)i * 8;
                    DWORD id = Rd32(e) & 0x7FFFFFFF;
                    DWORD offField = Rd32(e + 4);
                    bool isDir = (offField & 0x80000000) != 0;
                    size_t child = rsrcOff + (size_t)(offField & 0x7FFFFFFF);
                    if (f.level == 0) {
                        if ((id == 3 || id == 16) && isDir)
                            stack.push_back({ child, 1, id });
                    } else if (f.level == 1) {
                        if (isDir) stack.push_back({ child, 2, f.type });
                    } else {
                        if (isDir) continue;
                        if (child + 16 > buf.size()) continue;
                        DWORD dataRva = Rd32(buf.data() + child);
                        DWORD dataSize = Rd32(buf.data() + child + 4);
                        size_t filePos = 0;
                        if (!rvaToFile(dataRva, filePos) || dataSize == 0) continue;
                        if (f.type == 3)
                            pi.iconSegs.push_back(std::make_pair(
                                (unsigned long long)filePos, (unsigned long long)dataSize));
                        else if (f.type == 16)
                            pi.versionSegs.push_back(std::make_pair(
                                (unsigned long long)filePos, (unsigned long long)dataSize));
                    }
                }
            }
        }
    }

    pi.ok = true;
    return true;
}

struct SigInfo {
    LONG status = 0;
    std::wstring subject;
};

static void VerifySignature(const std::wstring& path, SigInfo& sig)
{
    sig = SigInfo();
    WINTRUST_FILE_INFO fileInfo;
    ZeroMemory(&fileInfo, sizeof(fileInfo));
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = path.c_str();

    WINTRUST_DATA data;
    ZeroMemory(&data, sizeof(data));
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    sig.status = WinVerifyTrust(nullptr, &action, &data);

    if (sig.status == ERROR_SUCCESS) {
        HCERTSTORE store = nullptr;
        HCRYPTMSG msg = nullptr;
        DWORD enc = 0, content = 0, format = 0;
        if (CryptQueryObject(CERT_QUERY_OBJECT_FILE, path.c_str(),
                             CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                             CERT_QUERY_FORMAT_FLAG_BINARY, 0,
                             &enc, &content, &format, &store, &msg, nullptr)) {
            PCCERT_CONTEXT cert = CertEnumCertificatesInStore(store, nullptr);
            if (cert) {
                wchar_t name[512] = { 0 };
                if (CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                                       name, 512) > 1)
                    sig.subject = name;
                CertFreeCertificateContext(cert);
            }
            if (store) CertCloseStore(store, 0);
            if (msg) CryptMsgClose(msg);
        }
    }

    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
}

static std::wstring FixedVersion(DWORD ms, DWORD ls)
{
    wchar_t b[64];
    swprintf_s(b, L"%u.%u.%u.%u", HIWORD(ms), LOWORD(ms), HIWORD(ls), LOWORD(ls));
    return b;
}

static std::wstring FileTypeText(DWORD type)
{
    switch (type) {
    case VFT_APP: return L"приложение";
    case VFT_DLL: return L"библиотека DLL";
    case VFT_DRV: return L"драйвер";
    case VFT_FONT: return L"шрифт";
    case VFT_VXD: return L"VxD";
    case VFT_STATIC_LIB: return L"статическая библиотека";
    default: return L"код " + std::to_wstring(type);
    }
}

static std::wstring FileOsText(DWORD os)
{
    switch (os) {
    case VOS_NT_WINDOWS32: return L"Windows NT / 32-bit";
    case VOS__WINDOWS32: return L"Windows 32-bit";
    case VOS_DOS_WINDOWS16: return L"DOS / Windows 16-bit";
    case VOS_DOS_WINDOWS32: return L"DOS / Windows 32-bit";
    case VOS_NT: return L"Windows NT";
    default: return L"0x" + std::to_wstring(os);
    }
}

static void CollectVersionRows(const std::wstring& path,
                               std::vector<std::pair<std::wstring, std::wstring>>& rows)
{
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (sz == 0) {
        rows.push_back(std::make_pair(L"Ресурс версии", L"VERSIONINFO отсутствует"));
        return;
    }
    std::vector<unsigned char> data(sz);
    if (!GetFileVersionInfoW(path.c_str(), 0, sz, data.data())) {
        rows.push_back(std::make_pair(L"Ресурс версии", L"не удалось прочитать VERSIONINFO"));
        return;
    }

    void* pv = nullptr;
    UINT len = 0;
    std::vector<WORD> trans;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &pv, &len) && pv && len >= 4) {
        WORD* w = (WORD*)pv;
        for (UINT i = 0; i + 1 < len / 2; i += 2) {
            trans.push_back(w[i]);
            trans.push_back(w[i + 1]);
        }
    }
    if (trans.empty()) {
        trans.push_back(0x0409);
        trans.push_back(0x04B0);
    }

    struct KeyLabel { const wchar_t* key; const wchar_t* label; };
    static const KeyLabel keys[] = {
        { L"FileDescription", L"Описание" },
        { L"CompanyName", L"Компания" },
        { L"ProductName", L"Продукт" },
        { L"FileVersion", L"Версия файла" },
        { L"ProductVersion", L"Версия продукта" },
        { L"InternalName", L"Внутреннее имя" },
        { L"OriginalFilename", L"Исходное имя" },
        { L"LegalCopyright", L"Копирайт" },
        { L"LegalTrademarks", L"Товарный знак" },
        { L"Comments", L"Комментарий" },
        { L"PrivateBuild", L"Private build" },
        { L"SpecialBuild", L"Special build" }
    };

    std::wstring langText;
    if (trans[0] == 0) {
        langText = L"нейтральный";
    } else {
        LCID lcid = MAKELCID(MAKELANGID(trans[0], SUBLANG_NEUTRAL), SORT_DEFAULT);
        wchar_t name[128] = { 0 };
        if (GetLocaleInfoW(lcid, LOCALE_SLANGUAGE, name, 128) > 0 && name[0]) langText = name;
        else {
            wchar_t b[32];
            swprintf_s(b, L"0x%04X", trans[0]);
            langText = b;
        }
    }
    wchar_t cpBuf[32];
    if (trans[1] == 1200) wcscpy_s(cpBuf, L"Unicode");
    else if (trans[1] == 1251) wcscpy_s(cpBuf, L"кириллица Windows");
    else swprintf_s(cpBuf, L"0x%04X", trans[1]);
    rows.push_back(std::make_pair(L"Язык ресурса", langText + L", кодировка " + cpBuf));

    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        bool added = false;
        for (size_t t = 0; t + 1 < trans.size() && !added; t += 2) {
            wchar_t sub[128];
            swprintf_s(sub, L"\\StringFileInfo\\%04X%04X\\%s", trans[t], trans[t + 1], keys[k].key);
            wchar_t* val = nullptr;
            UINT vlen = 0;
            if (VerQueryValueW(data.data(), sub, (LPVOID*)&val, &vlen) && val && vlen > 0 && val[0]) {
                rows.push_back(std::make_pair(std::wstring(keys[k].label) + L" (" + keys[k].key + L")", std::wstring(val)));
                added = true;
            }
        }
    }

    VS_FIXEDFILEINFO* ffi = nullptr;
    len = 0;
    if (VerQueryValueW(data.data(), L"\\", (LPVOID*)&ffi, &len) && ffi && len >= sizeof(VS_FIXEDFILEINFO)) {
        rows.push_back(std::make_pair(L"Версия (fixed)",
            FixedVersion(ffi->dwFileVersionMS, ffi->dwFileVersionLS)));
        rows.push_back(std::make_pair(L"Версия продукта (fixed)",
            FixedVersion(ffi->dwProductVersionMS, ffi->dwProductVersionLS)));
        rows.push_back(std::make_pair(L"Тип файла", FileTypeText(ffi->dwFileType)));
        rows.push_back(std::make_pair(L"Целевая ОС", FileOsText(ffi->dwFileOS)));
        std::wstring flags;
        if (ffi->dwFileFlags & VS_FF_DEBUG) flags += L"debug ";
        if (ffi->dwFileFlags & VS_FF_PRERELEASE) flags += L"prerelease ";
        if (ffi->dwFileFlags & VS_FF_PATCHED) flags += L"patched ";
        if (ffi->dwFileFlags & VS_FF_PRIVATEBUILD) flags += L"private ";
        if (ffi->dwFileFlags & VS_FF_SPECIALBUILD) flags += L"special ";
        if (!flags.empty()) rows.push_back(std::make_pair(L"Флаги версии", Trim(flags)));
    }
}

struct KeyInfo {
    const wchar_t* key;
    const wchar_t* desc;
};

static const KeyInfo kKeyTable[] = {
    { L"AutoInstall", L"Команда автоматической установки (множественная), по -ai или Shift+«Да»" },
    { L"AutoInstallX", L"Вариант AutoInstall для ключа -aiX; X: 0-9, A-Z, a-z" },
    { L"Delete", L"Удалить файл или папку после установки (множественная)" },
    { L"DeleteX", L"Удаление для варианта AutoInstallX" },
    { L"Directory", L"Рабочая папка для первого RunProgram" },
    { L"ExecuteFile", L"Файл, открываемый после распаковки (параметр 7-Zip SFX)" },
    { L"ExecuteOnLoad", L"Команда сразу после запуска SFX (множественная)" },
    { L"ExecuteParameters", L"Ключи командной строки для ExecuteFile" },
    { L"ExtractMaskExclude", L"Маска файлов, исключаемых из распаковки (множественная)" },
    { L"ExtractMaskInclude", L"Маска распаковываемых файлов; по умолчанию «*»" },
    { L"InstallPath", L"Фиксированный путь распаковки; без него — временная папка" },
    { L"Archive", L"Внешний архив для режима лоадера" },
    { L"OverwriteMode", L"Перезапись: 0 всё, 1 не перезаписывать, 2 только старые, +8 пропуск занятых" },
    { L"PreExtract", L"Команда до распаковки, после BeginPrompt (множественная)" },
    { L"PreExtractX", L"Команда перед распаковкой для варианта AutoInstallX" },
    { L"Password", L"Пароль архива; хранится открытым текстом" },
    { L"RunProgram", L"Команда после распаковки (множественная), с префиксами и ключами" },
    { L"SelfDelete", L"Удалить SFX после работы; только «1» и только с жёсткого диска" },
    { L"SetEnvironment", L"Создать переменную для команд модуля (множественная)" },
    { L"SfxAuthor", L"Автор; код-пароль, если Password не задан" },
    { L"Shortcut", L"Ярлык: type,{файл},{ключи},{папка},{описание},{имя},{каталог},{иконка},{индекс}" },
    { L"ShortcutX", L"Ярлыки для варианта AutoInstallX" },
    { L"VolumeNameStyle", L"Схема имён томов: 0 — name.7z.001.exe, 1 — плюс name.exe/name.001" },
    { L"LogFile", L"Журнал работы модуля (UTF-8, дозапись)" },
    { L"RetryAttempts", L"Повторы извлечения при сбое; затем код 8" },
    { L"Language", L"Язык интерфейса: LCID, например 1049 или 0x419" },
    { L"PayloadCRC", L"CRC32 блока 7z; при несовпадении код 8" },
    { L"PayloadSHA256", L"SHA-256 блока 7z (64 hex-цифры)" },
    { L"CleanMode", L"Маска мало-следового режима: 1, 2, 4, 8 …" },
    { L"TempPrefix", L"Префикс имени временной папки" },
    { L"CheckExitCode", L"Ненулевой код RunProgram или AutoInstall — ошибка (код 9)" },
    { L"RunAfter", L"Команда после RunProgram, ярлыков и Delete" },
    { L"SingleInstance", L"Запрет параллельного запуска; нужен InstallPath" },
    { L"WaitWindow", L"Окно ожидания с текстом, пока работают программы" },
    { L"Move", L"Перенос или переименование файла/каталога" },
    { L"Copy", L"Копирование файла или каталога" },
    { L"KillProcess", L"Закрыть процессы по маске до распаковки" },
    { L"Registry", L"Запись и удаление значений реестра без regedit" },
    { L"RegistryCleanup", L"Ключи и значения, удаляемые после выхода" },
    { L"RegistryRestore", L"Снимок ключа и восстановление после выхода" },
    { L"RegistrySave", L"Сохранить ключ в Data\\settings\\portable.reg" },
    { L"RegistryImport", L"Импорт файла .reg" },
    { L"RegistryExport", L"Экспорт ключей RegistrySave в .reg" },
    { L"RegistryApply", L"Когда применять RegistrySave: missing или always" },
    { L"RegistryRestoreScope", L"Область отката RegistryRestore: values или корень" },
    { L"RegistryDelta", L"Автоопределение изменений ключа в portable.reg" },
    { L"Portable", L"Портативный профиль: временная папка, очистка, удаление" },
    { L"KeepOnError", L"Не удалять временную папку при ошибке" },
    { L"DataDir", L"Папка переносимых настроек рядом с пакетом" },
    { L"PortableFallback", L"Куда переносить настройки, если DataDir недоступна" },
    { L"PortableApp", L"Одна строка вместо Portable, DataDir, RegistrySave и RegistryRestore" },
    { L"PortableProfile", L"Подмена APPDATA и LOCALAPPDATA на Data\\Profile" },
    { L"PortableExclude", L"Что не возвращать в DataDir (маски через ;)" },
    { L"RegistryRestorePersist", L"Снимок RegistryRestore в restore.reg на случай падения" },
    { L"PathRestore", L"Снимок файлов и каталогов и откат после выхода" },
    { L"LinkDir", L"Каталог link как junction на target" },
    { L"Env", L"Переменная окружения для запускаемой программы" },
    { L"EnvUnset", L"Удалить переменные из окружения программы" },
    { L"TempDir", L"Подменить TMP и TEMP; «1» = DataDir\\Temp" },
    { L"LockTimeout", L"Ожидание освобождения DataDir, миллисекунды" },
    { L"RequireAdmin", L"Требует повышенных прав (UAC)" },
    { L"RequireOS", L"Минимальная версия Windows major.minor; иначе код 14" },
    { L"RequireOnline", L"Требует подключение к сети; иначе код 14" },
    { L"RequireDotNet", L"Требует .NET Framework 4" },
    { L"RequireJava", L"Требует установленную Java" },
    { L"WaitProcess", L"Ждать завершения процессов по маскам до 60 секунд" },
    { L"SystemRefresh", L"Уведомить оболочку об изменении значков и ассоциаций" },
    { L"IniWrite", L"Запись значения в INI после распаковки" },
    { L"LicenseTitle", L"Заголовок окна лицензии" },
    { L"LicenseText", L"Текст лицензии (поддерживает RTF)" },
    { L"LicenseAcceptText", L"Подпись флажка принятия лицензии" },
    { L"LicenseRequired", L"Принятие обязательно: «1» да, «0» нет" },
    { L"ShowContents", L"Страница со списком файлов архива" },
    { L"ContentsTitle", L"Заголовок страницы содержимого" },
    { L"ContentsText", L"Текст над списком файлов (RTF)" },
    { L"RunOnFinish", L"Команда по флажку в финальном сообщении" },
    { L"RunOnFinishText", L"Подпись флажка RunOnFinish" },
    { L"HomePageText", L"Текст ссылки в футере диалогов" },
    { L"HomePageUrl", L"Адрес ссылки из HomePageText" },
    { L"ExtractDialogWidth", L"Минимальная ширина окна распаковки, пиксели" },
    { L"ExtractPathWidth", L"Минимальная ширина окон ввода пути" },
    { L"GUIFlags", L"Флаги внешнего вида диалогов (сумма значений)" },
    { L"GUIMode", L"Режим интерфейса: 0 стандарт, 1 без отмены, 2 без окон" },
    { L"MiscFlags", L"Флаги проверок и предупреждений" },
    { L"Progress", L"Индикатор распаковки: yes или no (no = GUIMode 2)" },
    { L"Title", L"Заголовок диалогов BeginPrompt, CancelPrompt, FinishMessage, HelpText" },
    { L"BeginPrompt", L"Вопрос при запуске (RTF)" },
    { L"BeginPromptTimeout", L"Таймер диалога BeginPrompt и кнопка по умолчанию" },
    { L"ExtractPathText", L"Текст над полем пути распаковки" },
    { L"ExtractPathTitle", L"Заголовок диалога выбора пути" },
    { L"ExtractTitle", L"Заголовок окна распаковки" },
    { L"ExtractDialogText", L"Текст над индикатором распаковки" },
    { L"ExtractCancelText", L"Текст кнопки отмены в окне распаковки" },
    { L"PasswordTitle", L"Заголовок окна ввода пароля" },
    { L"PasswordText", L"Текст над полем ввода пароля" },
    { L"CancelPrompt", L"Подтверждение отмены установки" },
    { L"WarningTitle", L"Заголовок окна предупреждения" },
    { L"ErrorTitle", L"Заголовок окна ошибки" },
    { L"FinishMessage", L"Финальное сообщение после установки" },
    { L"HelpText", L"Справка по ключу -h или -?" }
};


struct VariantFamily {
    const wchar_t* base;
    const wchar_t* desc;
};

static const VariantFamily kVariants[] = {
    { L"AutoInstall", L"Вариант AutoInstall для ключа -aiX; X: 0-9, A-Z, a-z" },
    { L"Delete", L"Удаление для варианта AutoInstallX" },
    { L"PreExtract", L"Команда перед распаковкой для варианта AutoInstallX" },
    { L"Shortcut", L"Ярлыки для варианта AutoInstallX" }
};

static bool MatchVariant(const std::wstring& key, std::wstring* canonical, const wchar_t** desc)
{
    for (size_t i = 0; i < sizeof(kVariants) / sizeof(kVariants[0]); i++) {
        size_t bl = wcslen(kVariants[i].base);
        if (key.size() == bl + 1 && _wcsnicmp(key.c_str(), kVariants[i].base, bl) == 0) {
            wchar_t last = key[bl];
            if (iswalnum(last)) {
                if (canonical) *canonical = std::wstring(kVariants[i].base) + last;
                if (desc) *desc = kVariants[i].desc;
                return true;
            }
        }
    }
    return false;
}

static const wchar_t* LookupKey(const std::wstring& key)
{
    for (size_t i = 0; i < sizeof(kKeyTable) / sizeof(kKeyTable[0]); i++)
        if (_wcsicmp(kKeyTable[i].key, key.c_str()) == 0) return kKeyTable[i].desc;
    const wchar_t* d = nullptr;
    if (MatchVariant(key, nullptr, &d)) return d;
    return nullptr;
}

static std::wstring CanonicalName(const std::wstring& key)
{
    for (size_t i = 0; i < sizeof(kKeyTable) / sizeof(kKeyTable[0]); i++)
        if (_wcsicmp(kKeyTable[i].key, key.c_str()) == 0) return kKeyTable[i].key;
    std::wstring c;
    if (MatchVariant(key, &c, nullptr)) return c;
    return std::wstring();
}

static bool IsCmdKey(const std::wstring& key)
{
    return _wcsicmp(key.c_str(), L"RunProgram") == 0 ||
           _wcsicmp(key.c_str(), L"ExecuteOnLoad") == 0 ||
           _wcsicmp(key.c_str(), L"PreExtract") == 0;
}

static std::wstring Unquote(const std::wstring& v)
{
    if (v.size() >= 2 && v[0] == L'"' && v[v.size() - 1] == L'"')
        return v.substr(1, v.size() - 2);
    return v;
}

static std::wstring UnescapeSfx(const std::wstring& v)
{
    std::wstring out;
    out.reserve(v.size());
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == L'\\' && i + 1 < v.size()) {
            wchar_t n = v[i + 1];
            if (n == L'\\') { out.push_back(L'\\'); i++; continue; }
            if (n == L'"') { out.push_back(L'"'); i++; continue; }
            if (n == L'n') { out.push_back(L'\n'); i++; continue; }
            if (n == L'r') { out.push_back(L'\r'); i++; continue; }
            if (n == L't') { out.push_back(L'\t'); i++; continue; }
        }
        out.push_back(v[i]);
    }
    return out;
}

static int CountUnescapedQuotes(const std::wstring& v)
{
    int n = 0;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == L'\\' && i + 1 < v.size()) { i++; continue; }
        if (v[i] == L'"') n++;
    }
    return n;
}

static void AddWarning(SfxDoc& d, const std::wstring& w)
{
    for (size_t i = 0; i < d.warnings.size(); i++)
        if (d.warnings[i] == w) return;
    d.warnings.push_back(w);
}

static std::wstring ParamValue(const SfxDoc& d, const wchar_t* key)
{
    for (size_t i = 0; i < d.params.size(); i++)
        if (_wcsicmp(d.params[i].key.c_str(), key) == 0) return d.params[i].value;
    return std::wstring();
}

static void ParseConfig(SfxDoc& d)
{
    const std::wstring& t = d.info.text;
    std::vector<std::wstring> lines;
    size_t i = 0;
    while (i <= t.size()) {
        size_t e = i;
        while (e < t.size() && t[e] != L'\r' && t[e] != L'\n') e++;
        lines.push_back(t.substr(i, e - i));
        if (e >= t.size()) break;
        i = e + 1;
        if (t[e] == L'\r' && i < t.size() && t[i] == L'\n') i++;
    }

    int section = 0;
    for (size_t li = 0; li < lines.size(); li++) {
        std::wstring line = Trim(lines[li]);
        if (line.size() < 3) continue;
        if (line.rfind(L";!@Install@!", 0) == 0) {
            section++;
            continue;
        }
        if (line[0] == L';' || line[0] == L'#' || line[0] == L'[') continue;
        size_t eq = line.find(L'=');
        if (eq == NPOS || eq == 0) continue;
        std::wstring key = Trim(line.substr(0, eq));
        std::wstring raw = Trim(line.substr(eq + 1));
        if (key.empty()) continue;

        bool quoted = !raw.empty() && raw[0] == L'"';
        while (quoted && CountUnescapedQuotes(raw) % 2 != 0 && li + 1 < lines.size()) {
            li++;
            raw += L"\n" + lines[li];
        }

        for (size_t k = 0; k < d.params.size(); k++) {
            if (d.params[k].section == section &&
                _wcsicmp(d.params[k].key.c_str(), key.c_str()) == 0)
                AddWarning(d, L"Параметр «" + key + L"» указан несколько раз.");
        }

        if (quoted && CountUnescapedQuotes(raw) % 2 != 0)
            AddWarning(d, L"У параметра «" + key + L"» незакрытая кавычка.");

        SfxParam p;
        p.key = key;
        p.value = Unquote(raw);
        p.desc = LookupKey(key);
        p.section = section;
        if (!p.desc) d.unknown++;
        d.params.push_back(p);

        if (IsCmdKey(key)) {
            CmdBlock c;
            c.key = key;
            c.text = UnescapeSfx(p.value);
            d.cmds.push_back(c);
        }
    }
}

static void AnalyzeWarnings(SfxDoc& d)
{
    for (size_t i = 0; i < d.params.size(); i++) {
        if (!d.params[i].desc)
            AddWarning(d, L"Неизвестный параметр «" + d.params[i].key + L"» — проверьте написание.");
        std::wstring canon = CanonicalName(d.params[i].key);
        if (!canon.empty() && canon != d.params[i].key)
            AddWarning(d, L"Параметр «" + d.params[i].key +
                           L"» записан с другим регистром — модуль различает регистр, ожидается «" +
                           canon + L"».");
    }
    std::wstring si = ParamValue(d, L"SingleInstance");
    if (!si.empty() && si != L"0" && ParamValue(d, L"InstallPath").empty())
        AddWarning(d, L"SingleInstance требует InstallPath, иначе второй запуск не блокируется.");
    if (!ParamValue(d, L"Password").empty())
        AddWarning(d, L"Пароль записан в конфигурации открытым текстом.");
    std::wstring gm = ParamValue(d, L"GUIMode");
    if (!gm.empty() && gm != L"0" && gm != L"1" && gm != L"2")
        AddWarning(d, L"GUIMode обычно принимает 0, 1 или 2 — проверьте значение «" + gm + L"».");
    if (d.info.cfgLength > (1u << 20))
        AddWarning(d, L"Конфигурация больше 1 МБ: старые модули читают не больше 2 МБ вместе с модулем.");
    if (d.params.empty())
        AddWarning(d, L"В блоке конфигурации не найдено ни одного параметра.");
}

struct ResSizeCtx {
    unsigned long long total = 0;
    int count = 0;
};

static BOOL CALLBACK ResSizeProc(HMODULE mod, LPCWSTR type, LPWSTR name, LONG_PTR lp)
{
    ResSizeCtx* c = (ResSizeCtx*)lp;
    HRSRC res = FindResourceW(mod, name, type);
    if (res) {
        c->total += SizeofResource(mod, res);
        c->count++;
    }
    return TRUE;
}

static void ReadResourceSizes(const std::wstring& path, SfxDoc& d)
{
    HMODULE mod = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (!mod) return;
    ResSizeCtx icons;
    EnumResourceNamesW(mod, MAKEINTRESOURCEW(3), ResSizeProc, (LONG_PTR)&icons);
    ResSizeCtx versions;
    EnumResourceNamesW(mod, MAKEINTRESOURCEW(16), ResSizeProc, (LONG_PTR)&versions);
    FreeLibrary(mod);
    d.iconBytes = icons.total;
    d.iconCount = icons.count;
    d.versionBytes = versions.total;
    d.versionCount = versions.count;
}

static void AnalyzeFile(const std::wstring& path, SfxDoc& d)
{
    d = SfxDoc();
    InspectSfx(path, d.info);
    ReadResourceSizes(path, d);
    PeInfo pe;
    if (ReadPeInfo(path, pe)) {
        d.iconSegs = pe.iconSegs;
        d.versionSegs = pe.versionSegs;
    }
    if (d.info.ok) {
        ParseConfig(d);
        AnalyzeWarnings(d);
    }
}

static const COLORREF kClrText    = RGB(31, 35, 40);
static const COLORREF kClrComment = RGB(110, 119, 129);
static const COLORREF kClrSection = RGB(102, 57, 186);
static const COLORREF kClrKey     = RGB(5, 80, 174);
static const COLORREF kClrUnknown = RGB(184, 32, 32);
static const COLORREF kClrString  = RGB(10, 48, 105);
static const COLORREF kClrVar     = RGB(149, 56, 0);
static const COLORREF kClrSwitch  = RGB(130, 80, 223);
static const COLORREF kClrOp      = RGB(87, 96, 106);
static const COLORREF kClrKeyword = RGB(207, 34, 46);
static const COLORREF kClrNumber  = RGB(9, 120, 90);
static const COLORREF kClrEscape  = RGB(190, 60, 20);
static const COLORREF kClrLabel   = RGB(0, 120, 120);
static const COLORREF kClrRtfWord = RGB(102, 57, 186);
static const COLORREF kClrRtfGroup = RGB(140, 140, 140);
static const COLORREF kClrRtfHex  = RGB(190, 60, 20);

static bool IsRich(HWND h)
{
    if (!g.rich || !h) return false;
    wchar_t cls[32];
    if (!GetClassNameW(h, cls, 32)) return false;
    return _wcsicmp(cls, L"EDIT") != 0;
}

static void ColorRange(HWND h, int start, int end, COLORREF color, bool bold, bool italic = false)
{
    if (end <= start) return;
    CHARRANGE cr;
    cr.cpMin = start;
    cr.cpMax = end;
    SendMessageW(h, EM_EXSETSEL, 0, (LPARAM)&cr);
    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_BOLD | CFM_ITALIC;
    cf.crTextColor = color;
    cf.dwEffects = (bold ? CFE_BOLD : 0) | (italic ? CFE_ITALIC : 0);
    SendMessageW(h, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

static void BeginStyle(HWND h, const std::wstring& s, POINTL& scroll, bool& wasVisible)
{
    scroll.x = 0;
    scroll.y = 0;
    if (!IsRich(h)) return;
    wasVisible = (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
    SendMessageW(h, EM_GETSCROLLPOS, 0, (LPARAM)&scroll);
    SendMessageW(h, WM_SETREDRAW, FALSE, 0);
    SendMessageW(h, EM_HIDESELECTION, TRUE, 0);
    CHARRANGE all;
    all.cpMin = 0;
    all.cpMax = (LONG)s.size();
    SendMessageW(h, EM_EXSETSEL, 0, (LPARAM)&all);
    CHARFORMAT2W def;
    ZeroMemory(&def, sizeof(def));
    def.cbSize = sizeof(def);
    def.dwMask = CFM_COLOR | CFM_BOLD | CFM_ITALIC | CFM_SIZE | CFM_FACE | CFM_CHARSET;
    def.crTextColor = kClrText;
    def.dwEffects = 0;
    def.yHeight = g.cfgPt * 20;
    def.bCharSet = DEFAULT_CHARSET;
    def.bPitchAndFamily = FIXED_PITCH | FF_MODERN;
    wcscpy_s(def.szFaceName, L"Consolas");
    SendMessageW(h, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&def);
}

static void EndStyle(HWND h, const POINTL& scroll, bool wasVisible)
{
    if (!IsRich(h)) return;
    CHARRANGE c;
    c.cpMin = 0;
    c.cpMax = 0;
    SendMessageW(h, EM_EXSETSEL, 0, (LPARAM)&c);
    SendMessageW(h, EM_HIDESELECTION, FALSE, 0);
    SendMessageW(h, EM_SETSCROLLPOS, 0, (LPARAM)&scroll);
    SendMessageW(h, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(h, nullptr, TRUE);
    if (!wasVisible) ShowWindow(h, SW_HIDE);
}

static void StyleAll(HWND h, const std::wstring& s, COLORREF color, bool italic)
{
    if (!IsRich(h)) return;
    POINTL scroll;
    bool wasVisible = false;
    BeginStyle(h, s, scroll, wasVisible);
    ColorRange(h, 0, (int)s.size(), color, false, italic);
    EndStyle(h, scroll, wasVisible);
}

static bool IsCmdKeyword(const std::wstring& w)
{
    static const wchar_t* k[] = {
        L"echo", L"if", L"exist", L"not", L"errorlevel", L"else", L"goto", L"call",
        L"start", L"set", L"setlocal", L"endlocal", L"for", L"in", L"do", L"del",
        L"erase", L"copy", L"xcopy", L"move", L"ren", L"rename", L"md", L"mkdir",
        L"rd", L"rmdir", L"cd", L"chdir", L"pushd", L"popd", L"exit", L"type",
        L"attrib", L"reg", L"taskkill", L"msiexec", L"cmd", L"pause", L"choice",
        L"ver", L"vol", L"title", L"color", L"cls", L"path", L"prompt", L"shift",
        L"timeout", L"waitfor", L"where", L"whoami", L"net", L"sc", L"schtasks",
        L"powershell", L"pwsh", L"wscript", L"cscript", L"regedit", L"find",
        L"findstr", L"sort", L"more", L"chcp", L"verify", L"break", L"assoc",
        L"ftype", L"cacls", L"icacls", L"takeown", L"robocopy", L"expand",
        L"makecab", L"compact", L"label", L"mode", L"print", L"subst", L"diskpart",
        L"format", L"chkdsk", L"dism", L"bcdedit", L"shutdown", L"logoff", L"runas",
        L"7z", L"7za", L"7zr", L"rem", L"mountvol", L"openfiles", L"query", L"gpupdate"
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (_wcsicmp(w.c_str(), k[i]) == 0) return true;
    return false;
}

static void HighlightCmdRange(HWND h, const std::wstring& s, int from, int to)
{
    if (to > (int)s.size()) to = (int)s.size();
    int i = from;
    bool tokenStart = true;
    bool lineStart = true;
    while (i < to) {
        wchar_t c = s[i];
        if (c == L'\r' || c == L'\n') {
            i++;
            tokenStart = true;
            lineStart = true;
            continue;
        }
        if (iswspace(c)) { i++; tokenStart = true; continue; }

        if (lineStart && c == L':') {
            int j = i;
            while (j < to && s[j] != L'\r' && s[j] != L'\n') j++;
            bool comment = (i + 1 < to && s[i + 1] == L':');
            ColorRange(h, i, j, comment ? kClrComment : kClrLabel, !comment, comment);
            i = j;
            tokenStart = true;
            lineStart = false;
            continue;
        }
        lineStart = false;

        if (tokenStart && (c == L'@' || c == L'(' || c == L')')) {
            ColorRange(h, i, i + 1, kClrOp, true);
            i++;
            continue;
        }
        if (c == L'"') {
            int j = i + 1;
            while (j < to) {
                if (s[j] == L'"') {
                    if (j + 1 < to && s[j + 1] == L'"') { j += 2; continue; }
                    break;
                }
                if (s[j] == L'\\' && j + 1 < to) j += 2;
                else j++;
            }
            ColorRange(h, i, j < to ? j + 1 : to, kClrString, false);
            i = (j < to) ? j + 1 : to;
            tokenStart = false;
            continue;
        }
        if (c == L'%') {
            int j = i + 1;
            if (j < to && s[j] == L'%') {
                j++;
                if (j < to) j++;
            } else {
                while (j < to && (iswalnum(s[j]) || s[j] == L'_')) j++;
                if (j < to && s[j] == L'%') j++;
            }
            ColorRange(h, i, j, kClrVar, false, true);
            i = j;
            tokenStart = false;
            continue;
        }
        if (tokenStart && (c == L'/' || c == L'-') && i + 1 < to &&
            (iswalnum(s[i + 1]) || s[i + 1] == L'?' || s[i + 1] == L'-')) {
            int j = i + 1;
            while (j < to && !iswspace(s[j]) && s[j] != L'"' && s[j] != L'|' &&
                   s[j] != L'&' && s[j] != L'>' && s[j] != L'<') j++;
            ColorRange(h, i, j, kClrSwitch, false);
            i = j;
            tokenStart = false;
            continue;
        }
        if (c == L'&' || c == L'|' || c == L'>' || c == L'<') {
            int j = i + 1;
            while (j < to && (s[j] == L'&' || s[j] == L'|' || s[j] == L'>' || s[j] == L'<')) j++;
            ColorRange(h, i, j, kClrOp, true);
            i = j;
            tokenStart = true;
            continue;
        }
        if (iswalpha(c) || c == L'_' || c == L'.') {
            int j = i;
            while (j < to && (iswalnum(s[j]) || s[j] == L'_' || s[j] == L'.' ||
                              s[j] == L'-' || s[j] == L'\\' || s[j] == L'/' || s[j] == L':')) j++;
            std::wstring w(s, i, j - i);
            if (_wcsicmp(w.c_str(), L"rem") == 0 && tokenStart) {
                int k = j;
                while (k < to && s[k] != L'\r' && s[k] != L'\n') k++;
                ColorRange(h, i, k, kClrComment, false, true);
                i = k;
                tokenStart = true;
                continue;
            }
            if (IsCmdKeyword(w)) ColorRange(h, i, j, kClrKeyword, true);
            i = j;
            tokenStart = false;
            continue;
        }
        if (iswdigit(c)) {
            int j = i;
            while (j < to && (iswalnum(s[j]) || s[j] == L'x' || s[j] == L'X')) j++;
            ColorRange(h, i, j, kClrNumber, false);
            i = j;
            tokenStart = false;
            continue;
        }
        i++;
        tokenStart = false;
    }
}

static void HighlightPercent(HWND h, const std::wstring& s, int from, int to)
{
    int i = from;
    while (i < to) {
        if (s[i] == L'%') {
            int j = i + 1;
            while (j < to && s[j] != L'%' && s[j] != L' ' && s[j] != L'"' && s[j] != L'\r') j++;
            if (j < to && s[j] == L'%') {
                ColorRange(h, i, j + 1, kClrVar, false, true);
                i = j + 1;
                continue;
            }
        }
        i++;
    }
}

static void HighlightNumbers(HWND h, const std::wstring& s, int from, int to)
{
    int i = from;
    while (i < to) {
        if (iswdigit(s[i])) {
            int j = i;
            while (j < to && (iswalnum(s[j]) || s[j] == L'x' || s[j] == L'X')) j++;
            ColorRange(h, i, j, kClrNumber, false);
            i = j;
            continue;
        }
        i++;
    }
}

static void HighlightEscapes(HWND h, const std::wstring& s, int from, int to)
{
    for (int i = from; i + 1 < to; i++) {
        if (s[i] == L'\\') {
            wchar_t n = s[i + 1];
            if (n == L'\\' || n == L'"' || n == L'n' || n == L'r' || n == L't') {
                ColorRange(h, i, i + 2, kClrEscape, true);
                i++;
            }
        }
    }
}

static bool IsRtfValue(const std::wstring& s, int from, int to)
{
    int i = from;
    if (i < to && s[i] == L'"') i++;
    while (i < to && iswspace(s[i])) i++;
    if (i >= to || s[i] != L'{') return false;
    int limit = (std::min)(to, i + 12);
    for (int j = i; j + 3 < limit; j++) {
        if (s[j] == L'\\' &&
            (s[j + 1] == L'r' || s[j + 1] == L'R') &&
            (s[j + 2] == L't' || s[j + 2] == L'T') &&
            (s[j + 3] == L'f' || s[j + 3] == L'F'))
            return true;
    }
    return false;
}

static void HighlightRtfRange(HWND h, const std::wstring& s, int from, int to)
{
    if (to > (int)s.size()) to = (int)s.size();
    ColorRange(h, from, to, kClrText, false);
    int i = from;
    while (i < to) {
        wchar_t c = s[i];
        if (c == L'{' || c == L'}') {
            ColorRange(h, i, i + 1, kClrRtfGroup, true);
            i++;
            continue;
        }
        if (c == L';') {
            ColorRange(h, i, i + 1, kClrRtfGroup, false);
            i++;
            continue;
        }
        if (c == L'\\') {
            if (i + 1 < to && s[i + 1] == L'\'') {
                int j = i + 2;
                int n = 0;
                while (j < to && n < 2 && iswxdigit(s[j])) { j++; n++; }
                ColorRange(h, i, j, kClrRtfHex, true);
                i = j;
                continue;
            }
            if (i + 1 < to && iswalpha(s[i + 1])) {
                int j = i + 1;
                while (j < to && iswalpha(s[j])) j++;
                ColorRange(h, i, j, kClrRtfWord, true);
                int k = j;
                if (k < to && s[k] == L'-') k++;
                int d = k;
                while (k < to && iswdigit(s[k])) k++;
                if (k > d) ColorRange(h, d, k, kClrNumber, false);
                i = k;
                continue;
            }
            ColorRange(h, i, (i + 1 < to) ? i + 2 : to, kClrEscape, true);
            i += 2;
            continue;
        }
        i++;
    }
}

static void HighlightConfig(HWND h, const std::wstring& s)
{
    if (!IsRich(h)) return;
    POINTL scroll;
    bool wasVisible = false;
    BeginStyle(h, s, scroll, wasVisible);
    int n = (int)s.size();
    int ls = 0;
    bool inQuote = false;
    bool inRtf = false;
    std::wstring quoteKey;
    while (ls <= n) {
        int le = ls;
        while (le < n && s[le] != L'\r') le++;

        if (inQuote) {
            int q = ls;
            bool closed = false;
            while (q < le) {
                if (s[q] == L'\\' && q + 1 < le) { q += 2; continue; }
                if (s[q] == L'"') { closed = true; break; }
                q++;
            }
            int segEnd = closed ? q + 1 : le;
            if (inRtf) {
                HighlightRtfRange(h, s, ls, closed ? q : le);
                if (closed) ColorRange(h, q, q + 1, kClrString, false);
            } else {
                ColorRange(h, ls, segEnd, kClrString, false);
                HighlightEscapes(h, s, ls, closed ? q : le);
                if (IsCmdKey(quoteKey)) HighlightCmdRange(h, s, ls, closed ? q : le);
            }
            if (closed) {
                inQuote = false;
                inRtf = false;
            }
            if (le >= n) break;
            ls = le + 1;
            continue;
        }

        int b = ls, e = le;
        while (b < e && iswspace(s[b])) b++;
        while (e > b && iswspace(s[e - 1])) e--;
        if (b < e) {
            if (s[b] == L';' || s[b] == L'#') {
                ColorRange(h, b, e, kClrComment, false, true);
            } else if (s[b] == L'[' && s[e - 1] == L']') {
                ColorRange(h, b, e, kClrSection, true);
            } else {
                int eq = -1;
                for (int i = b; i < e; i++) {
                    if (s[i] == L'=') { eq = i; break; }
                }
                if (eq > b) {
                    std::wstring key = Trim(std::wstring(s, b, (size_t)(eq - b)));
                    ColorRange(h, b, eq, LookupKey(key) ? kClrKey : kClrUnknown, true);
                    int vb = eq + 1;
                    while (vb < e && iswspace(s[vb])) vb++;
                    bool quoted = (vb < e && s[vb] == L'"');
                    if (quoted) {
                        int q = vb + 1;
                        bool closed = false;
                        while (q < e) {
                            if (s[q] == L'\\' && q + 1 < e) { q += 2; continue; }
                            if (s[q] == L'"') { closed = true; break; }
                            q++;
                        }
                        int strEnd = closed ? q + 1 : e;
                        bool rtf = IsRtfValue(s, vb, e);
                        ColorRange(h, vb, strEnd, kClrString, false);
                        if (rtf) {
                            HighlightRtfRange(h, s, vb + 1, closed ? q : e);
                        } else {
                            HighlightEscapes(h, s, vb + 1, closed ? q : e);
                            if (IsCmdKey(key)) HighlightCmdRange(h, s, vb + 1, closed ? q : e);
                        }
                        if (!closed) {
                            inQuote = true;
                            inRtf = rtf;
                            quoteKey = key;
                        }
                    } else {
                        HighlightPercent(h, s, vb, e);
                        HighlightNumbers(h, s, vb, e);
                    }
                }
            }
        }
        if (le >= n) break;
        ls = le + 1;
    }
    EndStyle(h, scroll, wasVisible);
}

struct ManCtx {
    std::wstring text;
    bool found = false;
};

static BOOL CALLBACK ManEnumProc(HMODULE mod, LPCWSTR type, LPWSTR name, LONG_PTR lp)
{
    ManCtx* c = (ManCtx*)lp;
    HRSRC res = FindResourceW(mod, name, type);
    if (!res) return TRUE;
    DWORD size = SizeofResource(mod, res);
    HGLOBAL h = LoadResource(mod, res);
    if (!h || size == 0) return TRUE;
    const unsigned char* p = (const unsigned char*)LockResource(h);
    if (!p) return TRUE;

    std::wstring text;
    bool ok = false;
    if (size >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
        text.assign((const wchar_t*)(p + 2), (size - 2) / 2);
        ok = true;
    } else {
        if (size >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
            p += 3;
            size -= 3;
        }
        std::wstring enc;
        ok = DecodeTextBlock(p, size, false, text, enc);
    }
    if (ok) {
        text = Trim(text);
        if (!text.empty()) {
            c->text = text;
            c->found = true;
            return FALSE;
        }
    }
    return TRUE;
}

static bool ReadManifest(const std::wstring& path, std::wstring& text, std::wstring& note)
{
    HMODULE mod = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (!mod) {
        note = L"не удалось открыть файл как модуль ресурсов";
        return false;
    }
    ManCtx ctx;
    EnumResourceNamesW(mod, MAKEINTRESOURCEW(24), ManEnumProc, (LONG_PTR)&ctx);
    FreeLibrary(mod);
    if (!ctx.found) {
        note = L"ресурс RT_MANIFEST не найден";
        return false;
    }
    text = ctx.text;
    return true;
}

static bool LooksLikeXml(const std::wstring& s)
{
    for (size_t i = 0; i < s.size(); i++) {
        if (iswspace(s[i])) continue;
        return s[i] == L'<';
    }
    return false;
}

static void HighlightXml(HWND h, const std::wstring& s)
{
    if (!IsRich(h)) return;
    POINTL scroll;
    bool wasVisible = false;
    BeginStyle(h, s, scroll, wasVisible);
    int n = (int)s.size();
    ColorRange(h, 0, n, kClrText, false);
    int i = 0;
    while (i < n) {
        if (s[i] == L'<' && i + 3 < n && s.compare(i, 4, L"<!--") == 0) {
            size_t e = s.find(L"-->", (size_t)i + 4);
            int end = (e == NPOS) ? n : (int)e + 3;
            ColorRange(h, i, end, kClrComment, false, true);
            i = end;
            continue;
        }
        if (s[i] == L'<') {
            int e = i + 1;
            bool inQ = false;
            wchar_t q = 0;
            while (e < n) {
                wchar_t c = s[e];
                if (inQ) {
                    if (c == q) inQ = false;
                } else if (c == L'"' || c == L'\'') {
                    inQ = true;
                    q = c;
                } else if (c == L'>') {
                    break;
                }
                e++;
            }
            int tagEnd = (e < n) ? e + 1 : n;
            ColorRange(h, i, i + 1, kClrOp, true);
            if (tagEnd - 1 > i && s[tagEnd - 1] == L'>')
                ColorRange(h, tagEnd - 1, tagEnd, kClrOp, true);
            int p = i + 1;
            if (p < tagEnd && s[p] == L'/') p++;
            int nameStart = p;
            while (p < tagEnd && !iswspace(s[p]) && s[p] != L'>' && s[p] != L'/') p++;
            ColorRange(h, nameStart, p, kClrKeyword, true);
            while (p < tagEnd) {
                while (p < tagEnd && iswspace(s[p])) p++;
                if (p >= tagEnd || s[p] == L'>' || s[p] == L'/') break;
                int a = p;
                while (p < tagEnd && !iswspace(s[p]) && s[p] != L'=' && s[p] != L'>') p++;
                ColorRange(h, a, p, kClrSection, false);
                while (p < tagEnd && iswspace(s[p])) p++;
                if (p < tagEnd && s[p] == L'=') {
                    p++;
                    while (p < tagEnd && iswspace(s[p])) p++;
                    if (p < tagEnd && (s[p] == L'"' || s[p] == L'\'')) {
                        wchar_t qq = s[p];
                        int v = p;
                        p++;
                        while (p < tagEnd && s[p] != qq) p++;
                        if (p < tagEnd) p++;
                        ColorRange(h, v, p, kClrString, false);
                    }
                }
            }
            i = tagEnd;
            continue;
        }
        if (s[i] == L'&') {
            int e = i + 1;
            while (e < n && s[e] != L';' && e - i < 12) e++;
            if (e < n && s[e] == L';') {
                ColorRange(h, i, e + 1, kClrEscape, false);
                i = e + 1;
                continue;
            }
        }
        i++;
    }
    EndStyle(h, scroll, wasVisible);
}

static const wchar_t* EditorClass()
{
    static const wchar_t* cls = nullptr;
    if (!cls) {
        g.rich = LoadLibraryW(L"Msftedit.dll");
        if (g.rich) {
            cls = L"RICHEDIT50W";
        } else {
            g.rich = LoadLibraryW(L"Riched20.dll");
            cls = g.rich ? L"RICHEDIT20W" : L"EDIT";
        }
    }
    return cls;
}

static HFONT MakeFont(const wchar_t* face, int pt, bool bold)
{
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight = -MulDiv(pt, g.dpi, 72);
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, face);
    return CreateFontIndirectW(&lf);
}

static void CreateFonts()
{
    g.font = MakeFont(L"Segoe UI", 9, false);
    g.bold = MakeFont(L"Segoe UI", 9, true);
    g.mono = MakeFont(L"Consolas", 10, false);
    g.cfgFont = MakeFont(L"Consolas", g.cfgPt, false);
}

static HWND MakeEditor(HWND parent, int id)
{
    HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, EditorClass(), L"",
                             WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                             ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_TABSTOP,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g.inst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g.cfgFont, TRUE);
    SendMessageW(h, EM_SETBKGNDCOLOR, 0, RGB(255, 255, 255));
    SendMessageW(h, EM_SETLIMITTEXT, 0x7FFFFFF0, 0);
    return h;
}

static HWND MakeList(HWND parent, int id)
{
    HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                             WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g.inst, nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    SendMessageW(h, WM_SETFONT, (WPARAM)g.font, TRUE);
    return h;
}

static void AddColumn(HWND lv, int idx, const wchar_t* text, int width)
{
    LVCOLUMNW col;
    ZeroMemory(&col, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.pszText = (LPWSTR)text;
    col.cx = width;
    col.iSubItem = idx;
    ListView_InsertColumn(lv, idx, &col);
}

static HWND MakeButton(HWND parent, int id, const wchar_t* text)
{
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g.inst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g.font, TRUE);
    return h;
}

static void DrawStructBar(const DRAWITEMSTRUCT* di)
{
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));
    SetBkMode(dc, TRANSPARENT);
    HFONT old = (HFONT)SelectObject(dc, g.font);
    SetTextColor(dc, kClrText);

    const SfxInfo& in = g.doc.info;
    if (in.path.empty() || !in.ok) {
        RECT t = rc;
        t.left += D(8);
        DrawTextW(dc, L"Нет данных о структуре файла", -1, &t,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
        SelectObject(dc, old);
        return;
    }

    unsigned long long parts[3];
    parts[0] = in.cfgOffset;
    parts[1] = in.cfgLength;
    parts[2] = in.archiveSize;
    if (parts[2] == 0 && in.fileSize > in.cfgOffset + in.cfgLength)
        parts[2] = in.fileSize - in.cfgOffset - in.cfgLength;
    unsigned long long total = parts[0] + parts[1] + parts[2];
    if (total == 0) total = 1;

    COLORREF colors[3] = { RGB(120, 144, 175), RGB(222, 143, 72), RGB(88, 160, 120) };
    const wchar_t* names[3] = { L"модуль", L"конфигурация", L"архив" };

    int left = rc.left + D(8);
    int avail = (rc.right - rc.left) - D(16);
    if (avail < D(40)) avail = D(40);
    int barY = rc.top + D(6);
    int barH = D(18);

    int labelW[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++) {
        if (parts[i] == 0) continue;
        SIZE sz;
        GetTextExtentPoint32W(dc, names[i], (int)wcslen(names[i]), &sz);
        labelW[i] = sz.cx;
    }

    int widths[3] = { 0, 0, 0 };
    int sumW = 0;
    for (int i = 0; i < 3; i++) {
        if (parts[i] == 0) continue;
        int w = (int)((unsigned long long)avail * parts[i] / total);
        if (w < D(2)) w = D(2);
        widths[i] = w;
        sumW += w;
    }
    if (sumW > avail && sumW > 0) {
        for (int i = 0; i < 3; i++)
            if (widths[i]) widths[i] = widths[i] * avail / sumW;
    }
    if (parts[0] > 0 && widths[0] > 0 && labelW[0] > 0) {
        int need = labelW[0] + D(10) - widths[0];
        if (need > 0) {
            int donor = widths[2] >= widths[1] ? 2 : 1;
            int take = widths[donor] - D(2);
            if (take > need) take = need;
            if (take > 0) {
                widths[donor] -= take;
                widths[0] += take;
            }
        }
    }

    int x = left;
    for (int i = 0; i < 3; i++) {
        if (widths[i] == 0) continue;
        RECT seg = { x, barY, x + widths[i], barY + barH };
        HBRUSH br = CreateSolidBrush(colors[i]);
        FillRect(dc, &seg, br);
        DeleteObject(br);
        x += widths[i];
    }

    int modW = widths[0];
    unsigned long long modLen = parts[0];
    auto drawTicks = [&](const std::vector<std::pair<unsigned long long, unsigned long long>>& segs,
                         COLORREF color) {
        if (modW <= 0 || modLen == 0) return;
        for (size_t k = 0; k < segs.size(); k++) {
            unsigned long long off = segs[k].first;
            unsigned long long sz = segs[k].second;
            if (off >= modLen || sz == 0) continue;
            int x0 = left + (int)((unsigned long long)modW * off / modLen);
            int w = (int)((unsigned long long)modW * sz / modLen);
            if (w < D(2)) w = D(2);
            if (x0 + w > left + modW) w = left + modW - x0;
            if (w <= 0) continue;
            RECT seg = { x0, barY, x0 + w, barY + barH };
            HBRUSH br = CreateSolidBrush(color);
            FillRect(dc, &seg, br);
            DeleteObject(br);
        }
    };
    drawTicks(g.doc.iconSegs, RGB(135, 206, 250));
    drawTicks(g.doc.versionSegs, RGB(0, 100, 50));

    x = left;
    for (int i = 0; i < 3; i++) {
        if (widths[i] == 0) continue;
        if (widths[i] >= labelW[i] + D(6)) {
            RECT seg = { x, barY, x + widths[i], barY + barH };
            SetTextColor(dc, RGB(255, 255, 255));
            DrawTextW(dc, names[i], -1, &seg, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }
        x += widths[i];
    }

    std::wstring pMod = L"Модуль " + FormatSize(parts[0]);
    std::wstring pIcon = L"   ·   Иконка ";
    if (g.doc.iconCount > 0)
        pIcon += FormatSize(g.doc.iconBytes) + L" (" + std::to_wstring(g.doc.iconCount) + L" шт.)";
    else
        pIcon += L"нет";
    std::wstring pVer = L"   ·   Версия ";
    if (g.doc.versionCount > 0)
        pVer += FormatSize(g.doc.versionBytes);
    else
        pVer += L"нет";
    std::wstring pCfg = L"   ·   Конфигурация " + FormatSize(parts[1]);
    std::wstring pArc = L"   ·   Архив " + FormatSize(parts[2]);

    struct LegendPart {
        const std::wstring* text;
        COLORREF color;
    };
    LegendPart legendParts[5] = {
        { &pMod, RGB(70, 100, 140) },
        { &pIcon, g.doc.iconCount > 0 ? RGB(0, 110, 190) : kClrText },
        { &pVer, g.doc.versionCount > 0 ? RGB(0, 80, 40) : kClrText },
        { &pCfg, RGB(190, 110, 20) },
        { &pArc, RGB(30, 115, 75) }
    };

    RECT lt = { left, barY + barH + D(1), rc.right - D(8), barY + barH + D(1) + D(20) };
    for (int i = 0; i < 5; i++) {
        SetTextColor(dc, legendParts[i].color);
        SIZE sz;
        GetTextExtentPoint32W(dc, legendParts[i].text->c_str(),
                              (int)legendParts[i].text->size(), &sz);
        DrawTextW(dc, legendParts[i].text->c_str(), -1, &lt,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
        lt.left += sz.cx;
        if (lt.left >= rc.right - D(8)) break;
    }
    SetTextColor(dc, kClrText);

    SelectObject(dc, old);
}

static LRESULT CALLBACK DropChildProc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR, DWORD_PTR)
{
    if (msg == WM_DROPFILES) {
        if (g.wnd) SendMessageW(g.wnd, WM_DROPFILES, wp, lp);
        return 0;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static void CreateUi(HWND hWnd)
{
    g.wnd = hWnd;

    g.tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                            0, 0, 10, 10, hWnd, (HMENU)(INT_PTR)ID_TAB, g.inst, nullptr);
    SendMessageW(g.tab, WM_SETFONT, (WPARAM)g.font, TRUE);
    const wchar_t* titles[] = { L"Конфигурация", L"Параметры", L"Версия", L"Информация", L"Манифест" };
    for (int i = 0; i < 5; i++) {
        TCITEMW ti;
        ZeroMemory(&ti, sizeof(ti));
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)titles[i];
        TabCtrl_InsertItem(g.tab, i, &ti);
    }

    g.openBtn = MakeButton(hWnd, ID_OPEN, L"Открыть…");
    g.refreshBtn = MakeButton(hWnd, ID_REFRESH, L"Обновить");

    g.path = CreateWindowExW(0, L"STATIC", L"Файл не выбран",
                             WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS | SS_NOPREFIX,
                             0, 0, 10, 10, hWnd, (HMENU)(INT_PTR)ID_PATH, g.inst, nullptr);
    SendMessageW(g.path, WM_SETFONT, (WPARAM)g.font, TRUE);

    g.cfg = MakeEditor(hWnd, ID_CFG);

    g.par = MakeList(hWnd, ID_PARAMS);
    AddColumn(g.par, 0, L"Параметр", 200);
    AddColumn(g.par, 1, L"Значение", 320);
    AddColumn(g.par, 2, L"Описание", 260);

    g.info = MakeList(hWnd, ID_INFO);
    AddColumn(g.info, 0, L"Свойство", 190);
    AddColumn(g.info, 1, L"Значение", 560);

    g.bar = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
                            0, 0, 10, 10, hWnd, (HMENU)(INT_PTR)ID_STRUCTBAR, g.inst, nullptr);
    SendMessageW(g.bar, WM_SETFONT, (WPARAM)g.font, TRUE);
    SetWindowLongPtrW(g.bar, GWLP_USERDATA, PAGE_INFO);

    g.ver = MakeList(hWnd, ID_VERPAGE);
    AddColumn(g.ver, 0, L"Свойство", 190);
    AddColumn(g.ver, 1, L"Значение", 560);

    SetWindowLongPtrW(g.cfg, GWLP_USERDATA, PAGE_CFG);
    SetWindowLongPtrW(g.par, GWLP_USERDATA, PAGE_PARAMS);
    SetWindowLongPtrW(g.info, GWLP_USERDATA, PAGE_INFO);
    SetWindowLongPtrW(g.ver, GWLP_USERDATA, PAGE_VER);

    g.man = MakeEditor(hWnd, ID_MANIFEST);
    SetWindowLongPtrW(g.man, GWLP_USERDATA, PAGE_MANIFEST);

    g.findLabel = CreateWindowExW(0, L"STATIC", L"Найти:", WS_CHILD,
                                  0, 0, 10, 10, hWnd, (HMENU)(INT_PTR)ID_FIND_LABEL, g.inst, nullptr);
    SendMessageW(g.findLabel, WM_SETFONT, (WPARAM)g.font, TRUE);
    g.findEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | ES_AUTOHSCROLL,
                                 0, 0, 10, 10, hWnd, (HMENU)(INT_PTR)ID_FIND_EDIT, g.inst, nullptr);
    SendMessageW(g.findEdit, WM_SETFONT, (WPARAM)g.font, TRUE);
    g.findNext = MakeButton(hWnd, ID_FIND_NEXT, L"Далее");
    g.findClose = MakeButton(hWnd, ID_FIND_CLOSE, L"×");
    ShowWindow(g.findLabel, SW_HIDE);
    ShowWindow(g.findEdit, SW_HIDE);
    ShowWindow(g.findNext, SW_HIDE);
    ShowWindow(g.findClose, SW_HIDE);

    g.status = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
                               WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                               0, 0, 0, 0, hWnd, (HMENU)(INT_PTR)ID_STATUS, g.inst, nullptr);
    SendMessageW(g.status, WM_SETFONT, (WPARAM)g.font, TRUE);

    std::wstring hint = L"; Откройте 7zSFX-инсталлятор: Ctrl+O, кнопка «Открыть…»\r\n"
                        L"; или перетащите файл в окно программы.\r\n";
    g.normCfg = hint;
    SendMessageW(g.cfg, WM_SETTEXT, 0, (LPARAM)hint.c_str());
    StyleAll(g.cfg, g.normCfg, kClrComment, true);

    DragAcceptFiles(hWnd, TRUE);
    HWND drops[] = { g.cfg, g.par, g.info, g.ver, g.man, g.bar, g.tab, g.path, g.status };
    for (int i = 0; i < 9; i++) {
        if (!drops[i]) continue;
        DragAcceptFiles(drops[i], TRUE);
        SetWindowSubclass(drops[i], DropChildProc, 300 + i, 0);
    }
    SetStatusText(L"Готово");
}

static void ShowPage(int page)
{
    g.page = page;
    HWND pages[5] = { g.cfg, g.par, g.ver, g.info, g.man };
    UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS;
    for (int i = 0; i < 5; i++) {
        if (!pages[i]) continue;
        SetWindowPos(pages[i], nullptr, 0, 0, 0, 0,
                     flags | (i == page ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
    if (g.bar) SetWindowPos(g.bar, nullptr, 0, 0, 0, 0,
                            flags | (page == PAGE_INFO ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (page == PAGE_CFG && g.cfg) {
        if (g.normCfg.empty()) {
            StyleAll(g.cfg, g.normCfg, kClrComment, false);
        } else if (g.doc.info.ok) {
            HighlightConfig(g.cfg, g.normCfg);
        } else {
            StyleAll(g.cfg, g.normCfg, kClrComment, false);
        }
        InvalidateRect(g.cfg, nullptr, TRUE);
        RedrawWindow(g.cfg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    }
    RedrawWindow(g.wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
}

static void SetColumns(HWND lv, const int* pct, int count)
{
    RECT rc;
    GetClientRect(lv, &rc);
    int w = rc.right - rc.left - GetSystemMetrics(SM_CXVSCROLL) - D(4);
    if (w < D(100)) w = D(100);
    for (int i = 0; i < count; i++)
        ListView_SetColumnWidth(lv, i, w * pct[i] / 100);
}

static void LayoutUi(HWND hWnd)
{
    if (!hWnd) return;
    RECT rc;
    GetClientRect(hWnd, &rc);
    int w = rc.right, h = rc.bottom;
    if (w <= 0 || h <= 0) return;

    int statusH = D(24);
    if (g.status) {
        SendMessageW(g.status, WM_SIZE, 0, 0);
        RECT rs;
        GetWindowRect(g.status, &rs);
        statusH = rs.bottom - rs.top;
    }

    int pad = D(10);
    int top = D(48);
    int findH = g.findOn ? D(32) : 0;
    int tabH = h - statusH - top - D(8) - findH;
    if (tabH < D(180)) tabH = D(180);

    if (g.openBtn) SetWindowPos(g.openBtn, nullptr, pad, D(8), D(108), D(28), SWP_NOZORDER);
    if (g.refreshBtn) SetWindowPos(g.refreshBtn, nullptr, pad + D(114), D(8), D(108), D(28), SWP_NOZORDER);
    if (g.path) SetWindowPos(g.path, nullptr, pad + D(232), D(13), w - pad - D(232) - pad, D(20), SWP_NOZORDER);

    if (g.tab) SetWindowPos(g.tab, nullptr, pad, top, w - 2 * pad, tabH, SWP_NOZORDER);

    RECT tr;
    tr.left = 0;
    tr.top = 0;
    tr.right = w - 2 * pad;
    tr.bottom = tabH;
    TabCtrl_AdjustRect(g.tab, FALSE, &tr);
    POINT pt;
    pt.x = tr.left;
    pt.y = tr.top;
    MapWindowPoints(g.tab, hWnd, &pt, 1);
    int cx = pt.x, cy = pt.y;
    int cw = tr.right - tr.left, ch = tr.bottom - tr.top;
    if (cw < 10) cw = 10;
    if (ch < 10) ch = 10;

    HWND pages[5] = { g.cfg, g.par, g.ver, g.info, g.man };
    for (int i = 0; i < 5; i++)
        if (pages[i]) SetWindowPos(pages[i], nullptr, cx, cy, cw, ch, SWP_NOZORDER);

    if (g.bar) SetWindowPos(g.bar, nullptr, cx, cy, cw, D(46), SWP_NOZORDER);
    if (g.info) {
        int infoY = cy + D(46);
        int infoH = ch - D(46);
        if (infoH < D(40)) infoH = D(40);
        SetWindowPos(g.info, nullptr, cx, infoY, cw, infoH, SWP_NOZORDER);
    }

    int pctPar[3] = { 26, 44, 30 };
    int pctInfo[2] = { 26, 74 };
    if (g.par) SetColumns(g.par, pctPar, 3);
    if (g.info) SetColumns(g.info, pctInfo, 2);
    if (g.ver) SetColumns(g.ver, pctInfo, 2);

    if (g.findOn) {
        int fy = top + tabH + D(4);
        int closeW = D(28), nextW = D(84), gap = D(6);
        int closeX = w - pad - closeW;
        int nextX = closeX - gap - nextW;
        int labelW = D(52);
        int editX = pad + labelW;
        int editW = nextX - gap - editX;
        if (editW < D(80)) editW = D(80);
        if (g.findLabel) SetWindowPos(g.findLabel, nullptr, pad, fy + D(4), labelW, D(20), SWP_NOZORDER);
        if (g.findEdit) SetWindowPos(g.findEdit, nullptr, editX, fy, editW, D(26), SWP_NOZORDER);
        if (g.findNext) SetWindowPos(g.findNext, nullptr, nextX, fy, nextW, D(26), SWP_NOZORDER);
        if (g.findClose) SetWindowPos(g.findClose, nullptr, closeX, fy, closeW, D(26), SWP_NOZORDER);
    }

    if (g.status) {
        int parts[3] = { w - D(330), w - D(160), -1 };
        SendMessageW(g.status, SB_SETPARTS, 3, (LPARAM)parts);
    }

    RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void AddListRow(HWND lv, const std::wstring& a, const std::wstring& b, const std::wstring& c = L"")
{
    int idx = ListView_GetItemCount(lv);
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = idx;
    it.iSubItem = 0;
    it.pszText = (LPWSTR)a.c_str();
    ListView_InsertItem(lv, &it);
    if (!b.empty()) ListView_SetItemText(lv, idx, 1, (LPWSTR)b.c_str());
    if (!c.empty()) ListView_SetItemText(lv, idx, 2, (LPWSTR)c.c_str());
}

static std::wstring BuildErrorText()
{
    std::wstring s;
    s += L"; Конфигурация 7zSFX не найдена.\r\n";
    s += L";\r\n";
    if (!g.doc.info.err.empty()) s += L"; " + g.doc.info.err + L"\r\n";
    if (!g.doc.info.path.empty()) {
        s += L";\r\n";
        s += L"; Файл: " + g.doc.info.path + L"\r\n";
        s += L"; Размер: " + FormatSize(g.doc.info.fileSize) + L"\r\n";
    }
    s += L";\r\n";
    s += L"; Установщик 7zSFX устроен так: [модуль .sfx][текст конфигурации][архив 7z].\r\n";
    s += L"; Конфигурация лежит между модулем и архивом, поэтому её можно прочитать\r\n";
    s += L"; без распаковки. Если блок не найден — файл собран другим упаковщиком\r\n";
    s += L"; (например, штатным 7z SFX) или конфигурация в нём отсутствует.\r\n";
    return s;
}

static void FillParams()
{
    ListView_DeleteAllItems(g.par);
    for (size_t i = 0; i < g.doc.params.size(); i++) {
        const SfxParam& p = g.doc.params[i];
        std::wstring desc = p.desc ? p.desc : L"неизвестный параметр";
        std::wstring shown = p.value;
        for (size_t k = 0; k < shown.size(); k++)
            if (shown[k] == L'\r' || shown[k] == L'\n' || shown[k] == L'\t') shown[k] = L' ';
        AddListRow(g.par, p.key, shown, desc);
    }
}

static void FillInfo()
{
    ListView_DeleteAllItems(g.info);
    const SfxInfo& in = g.doc.info;
    if (in.path.empty()) {
        AddListRow(g.info, L"Файл", L"не выбран");
        return;
    }
    AddListRow(g.info, L"Файл", in.path);
    AddListRow(g.info, L"Размер файла", FormatSize(in.fileSize));
    if (in.ok) {
        AddListRow(g.info, L"Тип", L"7zSFX-инсталлятор");
        AddListRow(g.info, L"Кодировка конфигурации", in.encoding + L" (" + in.how + L")");
        AddListRow(g.info, L"Конфигурация",
                   L"смещение " + FormatSize(in.cfgOffset) + L", длина " +
                   FormatSize(in.cfgLength));
        AddListRow(g.info, L"Модуль", FormatSize(in.cfgOffset));
        if (in.archiveOffset) {
            AddListRow(g.info, L"Архив 7z",
                       L"смещение " + FormatSize(in.archiveOffset) + L", размер " +
                       FormatSize(in.archiveSize));
        } else {
            AddListRow(g.info, L"Архив 7z", L"сигнатура в первых 32 МБ не найдена");
        }
        PeInfo peInfo;
        if (ReadPeInfo(in.path, peInfo) && peInfo.upx)
            AddListRow(g.info, L"Упаковка", L"UPX (" + peInfo.upxHow + L")");
        AddListRow(g.info, L"Параметров",
                   std::to_wstring(g.doc.params.size()) + L" (неизвестных: " +
                   std::to_wstring(g.doc.unknown) + L")");
        AddListRow(g.info, L"CMD-команд", std::to_wstring(g.doc.cmds.size()));
        std::wstring title = ParamValue(g.doc, L"Title");
        if (!title.empty()) AddListRow(g.info, L"Title", title);
        std::wstring ip = ParamValue(g.doc, L"InstallPath");
        if (!ip.empty()) AddListRow(g.info, L"InstallPath", ip);
    } else {
        AddListRow(g.info, L"Тип", in.isPlain7z ? L"обычный архив 7z" : L"не определён");
        AddListRow(g.info, L"Ошибка", in.err);
    }
    for (size_t i = 0; i < g.doc.warnings.size(); i++)
        AddListRow(g.info, L"Замечание", g.doc.warnings[i]);
}

static void FillVersion()
{
    ListView_DeleteAllItems(g.ver);
    if (g.doc.info.path.empty()) {
        AddListRow(g.ver, L"Файл", L"не выбран");
        return;
    }
    const std::wstring& path = g.doc.info.path;
    AddListRow(g.ver, L"Путь", path);
    AddListRow(g.ver, L"Размер", FormatSize(g.doc.info.fileSize));

    std::vector<std::pair<std::wstring, std::wstring>> verRows;
    CollectVersionRows(path, verRows);
    for (size_t i = 0; i < verRows.size(); i++)
        AddListRow(g.ver, verRows[i].first, verRows[i].second);

    PeInfo pe;
    if (ReadPeInfo(path, pe)) {
        AddListRow(g.ver, L"Формат PE", pe.kind);
        AddListRow(g.ver, L"Архитектура", pe.machine);
        AddListRow(g.ver, L"Подсистема", pe.subsystem);
        if (pe.upx)
            AddListRow(g.ver, L"Упаковка", L"UPX (" + pe.upxHow + L")");
        else
            AddListRow(g.ver, L"Упаковка", L"не обнаружена");
        if (!pe.sectionNames.empty())
            AddListRow(g.ver, L"Секции PE", pe.sectionNames);
        wchar_t link[32];
        swprintf_s(link, L"%d.%d", pe.linkerMajor, pe.linkerMinor);
        AddListRow(g.ver, L"Версия компоновщика", link);
        AddListRow(g.ver, L"Метка времени PE", FormatUnixTime(pe.timeStamp));
        AddListRow(g.ver, L"Секций", std::to_wstring(pe.sections));
        AddListRow(g.ver, L"Размер образа", FormatSize(pe.imageSize));
        wchar_t cs[32];
        swprintf_s(cs, L"0x%08X", (unsigned)pe.checksum);
        AddListRow(g.ver, L"Контрольная сумма PE", cs);
        if (pe.hasSignature)
            AddListRow(g.ver, L"Блок подписи", L"есть, " + FormatSize(pe.signatureSize));
        else
            AddListRow(g.ver, L"Блок подписи", L"нет");

        SigInfo sig;
        VerifySignature(path, sig);
        std::wstring sigText;
        if (sig.status == ERROR_SUCCESS)
            sigText = L"действительна";
        else if (sig.status == TRUST_E_NOSIGNATURE)
            sigText = L"нет подписи";
        else {
            wchar_t sb[64];
            swprintf_s(sb, L"ошибка 0x%08X", (unsigned)sig.status);
            sigText = sb;
        }
        AddListRow(g.ver, L"Цифровая подпись", sigText);
        if (!sig.subject.empty())
            AddListRow(g.ver, L"Издатель", sig.subject);
    } else {
        AddListRow(g.ver, L"PE", pe.err);
    }

    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        AddListRow(g.ver, L"Создан", FormatFileTime(fad.ftCreationTime));
        AddListRow(g.ver, L"Изменён", FormatFileTime(fad.ftLastWriteTime));
        std::wstring attrs = AttributesText(fad.dwFileAttributes);
        if (!attrs.empty()) AddListRow(g.ver, L"Атрибуты", attrs);
    }
}

static void FillManifest()
{
    std::wstring text, note;
    bool ok = false;
    if (!g.doc.info.path.empty())
        ok = ReadManifest(g.doc.info.path, text, note);
    else
        note = L"файл не выбран";
    std::wstring shown = ok ? text : (L"; Манифест: " + note + L"\r\n");
    g.normMan = NormalizeNewlines(shown);
    SendMessageW(g.man, WM_SETTEXT, 0, (LPARAM)g.normMan.c_str());
    if (ok && LooksLikeXml(g.normMan)) HighlightXml(g.man, g.normMan);
    else StyleAll(g.man, g.normMan, ok ? kClrText : kClrComment, !ok);
}

static void UpdateTitle()
{
    std::wstring t = std::wstring(APP_NAME_W);
    if (!g.doc.info.path.empty()) t += L" — " + FileNameOf(g.doc.info.path);
    SetWindowTextW(g.wnd, t.c_str());
}

static void UpdateStatus()
{
    if (g.status) {
        SendMessageW(g.status, SB_SETTEXTW, 1, (LPARAM)L"");
        SendMessageW(g.status, SB_SETTEXTW, 2, (LPARAM)L"");
    }
    if (g.doc.info.path.empty()) {
        SetStatusText(L"Откройте 7zSFX-инсталлятор или перетащите файл в окно");
        return;
    }
    if (g.doc.info.ok) {
        std::wstring s = L"Конфигурация прочитана: " + FileNameOf(g.doc.info.path);
        if (g.doc.unknown) s += L" · неизвестных параметров: " + std::to_wstring(g.doc.unknown);
        SetStatusText(s);
        SendMessageW(g.status, SB_SETTEXTW, 1, (LPARAM)g.doc.info.encoding.c_str());
        std::wstring sz = FormatSize(g.doc.info.fileSize);
        SendMessageW(g.status, SB_SETTEXTW, 2, (LPARAM)sz.c_str());
    } else {
        SetStatusText(L"Конфигурация не найдена: " + FileNameOf(g.doc.info.path));
    }
}

static void UpdateUi()
{
    if (g.doc.info.path.empty()) {
        if (g.path) SetWindowTextW(g.path, L"Файл не выбран");
        FillParams();
        FillInfo();
        FillVersion();
        FillManifest();
        if (g.bar) InvalidateRect(g.bar, nullptr, TRUE);
        UpdateTitle();
        UpdateStatus();
        RedrawWindow(g.wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return;
    }
    std::wstring cfgText = g.doc.info.ok ? g.doc.info.text : BuildErrorText();
    g.normCfg = NormalizeNewlines(cfgText);
    SendMessageW(g.cfg, WM_SETTEXT, 0, (LPARAM)g.normCfg.c_str());
    if (g.page == PAGE_CFG) {
        if (g.doc.info.ok) HighlightConfig(g.cfg, g.normCfg);
        else StyleAll(g.cfg, g.normCfg, kClrComment, false);
        InvalidateRect(g.cfg, nullptr, TRUE);
        RedrawWindow(g.cfg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    }

    if (g.path) SetWindowTextW(g.path, g.doc.info.path.empty() ? L"Файл не выбран" : g.doc.info.path.c_str());
    FillParams();
    FillInfo();
    FillVersion();
    FillManifest();
    if (g.bar) InvalidateRect(g.bar, nullptr, TRUE);
    UpdateTitle();
    UpdateStatus();
    InvalidateRect(g.wnd, nullptr, TRUE);
}

static void FindNext();
static void ShowFind();
static void HideFind();
static void SaveConfigAs();
static void CopyConfig();
static void ReloadFile();
static void CommandOpen();
static void SetFontPt(int pt);
static void ToggleWrap();
static void ApplyWrap();

static void BrowseOpen(std::wstring& path)
{
    wchar_t buf[MAX_PATH * 4];
    ZeroMemory(buf, sizeof(buf));
    if (!path.empty()) wcsncpy_s(buf, path.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.wnd;
    ofn.lpstrFilter = L"7zSFX-инсталлятор (*.exe)\0*.exe\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    ofn.lpstrTitle = L"Открыть 7zSFX-инсталлятор";
    if (GetOpenFileNameW(&ofn)) path = buf;
}

static void BrowseSave(std::wstring& path, const wchar_t* defName)
{
    wchar_t buf[MAX_PATH * 4];
    ZeroMemory(buf, sizeof(buf));
    std::wstring initial = path;
    if (initial.empty()) initial = defName ? defName : L"sfx-config.txt";
    wcsncpy_s(buf, initial.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.wnd;
    ofn.lpstrFilter = L"Текстовый файл (*.txt)\0*.txt\0Конфигурация (*.cfg)\0*.cfg\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    ofn.lpstrTitle = L"Сохранить конфигурацию";
    if (GetSaveFileNameW(&ofn)) path = buf;
}

static bool WriteUtf8File(const std::wstring& path, const std::wstring& text)
{
    std::string u = ToUtf8(text);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(f, u.data(), (DWORD)u.size(), &written, nullptr) != FALSE &&
              written == u.size();
    CloseHandle(f);
    return ok;
}

static void CopyToClipboard(const std::wstring& text)
{
    if (!OpenClipboard(g.wnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

static void ReloadFile()
{
    std::wstring path = g.doc.info.path;
    if (path.empty()) {
        CommandOpen();
        return;
    }
    AnalyzeFile(path, g.doc);
    UpdateUi();
    SetStatusText(L"Файл перечитан: " + FileNameOf(path));
}

static void OpenPath(const std::wstring& path)
{
    AnalyzeFile(path, g.doc);
    UpdateUi();
}

static void CommandOpen()
{
    std::wstring path = g.doc.info.path;
    std::wstring p = path;
    BrowseOpen(p);
    if (p.empty() || p == path) {
        if (!p.empty()) OpenPath(p);
        return;
    }
    OpenPath(p);
}

static void SaveConfigAs()
{
    if (!g.doc.info.ok) {
        SetStatusText(L"Нечего сохранять: конфигурация не найдена");
        return;
    }
    std::wstring def = L"sfx-config.txt";
    if (!g.doc.info.path.empty()) {
        std::wstring n = FileNameOf(g.doc.info.path);
        size_t dot = n.find_last_of(L'.');
        if (dot != std::wstring::npos) n.resize(dot);
        def = n + L".cfg.txt";
    }
    std::wstring path;
    BrowseSave(path, def.c_str());
    if (path.empty()) return;
    if (!WriteUtf8File(path, CrlfText(g.doc.info.text))) {
        SetStatusText(L"Не удалось сохранить файл");
        return;
    }
    SetStatusText(L"Сохранено: " + path);
}

static void CopyConfig()
{
    if (!g.doc.info.ok) {
        SetStatusText(L"Нечего копировать: конфигурация не найдена");
        return;
    }
    CopyToClipboard(CrlfText(g.doc.info.text));
    SetStatusText(L"Конфигурация скопирована в буфер обмена");
}

static void ExploreFile()
{
    if (g.doc.info.path.empty()) return;
    std::wstring args = L"/select,\"" + g.doc.info.path + L"\"";
    ShellExecuteW(g.wnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

static void SetFontPt(int pt)
{
    if (pt < 8) pt = 8;
    if (pt > 32) pt = 32;
    if (pt == g.cfgPt) return;
    g.cfgPt = pt;
    HFONT fresh = MakeFont(L"Consolas", g.cfgPt, false);
    HFONT old = g.cfgFont;
    g.cfgFont = fresh;
    SendMessageW(g.cfg, WM_SETFONT, (WPARAM)g.cfgFont, TRUE);
    if (g.doc.info.ok) {
        HighlightConfig(g.cfg, g.normCfg);
    } else {
        StyleAll(g.cfg, g.normCfg, kClrComment, false);
    }
    if (old) DeleteObject(old);
    SetStatusText(L"Шрифт: " + std::to_wstring(g.cfgPt) + L" pt");
}

static void ApplyWrap()
{
    SendMessageW(g.cfg, EM_SETTARGETDEVICE, 0, g.wrap ? 0 : 1);
    HMENU m = GetMenu(g.wnd);
    if (m) CheckMenuItem(m, ID_VIEW_WRAP, MF_BYCOMMAND | (g.wrap ? MF_CHECKED : MF_UNCHECKED));
}

static void ToggleWrap()
{
    g.wrap = !g.wrap;
    ApplyWrap();
    SetStatusText(g.wrap ? L"Перенос строк включён" : L"Перенос строк выключен");
}

static void ShowFind()
{
    g.findOn = true;
    ShowWindow(g.findLabel, SW_SHOW);
    ShowWindow(g.findEdit, SW_SHOW);
    ShowWindow(g.findNext, SW_SHOW);
    ShowWindow(g.findClose, SW_SHOW);
    LayoutUi(g.wnd);
    SetFocus(g.findEdit);
    SendMessageW(g.findEdit, EM_SETSEL, 0, -1);
}

static void HideFind()
{
    g.findOn = false;
    ShowWindow(g.findLabel, SW_HIDE);
    ShowWindow(g.findEdit, SW_HIDE);
    ShowWindow(g.findNext, SW_HIDE);
    ShowWindow(g.findClose, SW_HIDE);
    LayoutUi(g.wnd);
    SetFocus(g.cfg);
}

static void FindNext()
{
    wchar_t needle[512];
    GetWindowTextW(g.findEdit, needle, 512);
    if (!needle[0]) return;
    HWND target = g.cfg;
    CHARRANGE sel;
    SendMessageW(target, EM_EXGETSEL, 0, (LPARAM)&sel);
    if (wcscmp(needle, g.lastNeedle.c_str()) != 0) {
        sel.cpMin = 0;
        sel.cpMax = 0;
        g.lastNeedle = needle;
    }
    FINDTEXTEXW ft;
    ZeroMemory(&ft, sizeof(ft));
    ft.chrg.cpMin = sel.cpMax;
    ft.chrg.cpMax = -1;
    ft.lpstrText = needle;
    LONG pos = (LONG)SendMessageW(target, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&ft);
    bool wrapped = false;
    if (pos == -1) {
        ft.chrg.cpMin = 0;
        ft.chrg.cpMax = -1;
        pos = (LONG)SendMessageW(target, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&ft);
        wrapped = true;
    }
    if (pos == -1) {
        SetStatusText(L"Не найдено: " + std::wstring(needle));
        return;
    }
    CHARRANGE hit = ft.chrgText;
    SendMessageW(target, EM_EXSETSEL, 0, (LPARAM)&hit);
    SendMessageW(target, EM_SCROLLCARET, 0, 0);
    SetFocus(target);
    SetStatusText(wrapped ? L"Поиск продолжен с начала: " + std::wstring(needle)
                          : L"Найдено: " + std::wstring(needle));
}

static void ShowEditorMenu(HWND h, LPARAM lp)
{
    HMENU m = CreatePopupMenu();
    if (!m) return;
    CHARRANGE cr;
    SendMessageW(h, EM_EXGETSEL, 0, (LPARAM)&cr);
    BOOL hasSel = cr.cpMax > cr.cpMin;
    AppendMenuW(m, MF_STRING | (hasSel ? MF_ENABLED : MF_GRAYED), 1, L"Копировать\tCtrl+C");
    AppendMenuW(m, MF_STRING, 2, L"Выделить всё\tCtrl+A");
    AppendMenuW(m, MF_STRING, 3, L"Копировать всю конфигурацию");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 4, L"Найти…\tCtrl+F");
    AppendMenuW(m, MF_STRING, 5, L"Сохранить конфигурацию как…\tCtrl+S");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 6, L"Шрифт крупнее\tCtrl++");
    AppendMenuW(m, MF_STRING, 7, L"Шрифт мельче\tCtrl+-");
    AppendMenuW(m, MF_STRING, 8, L"Шрифт 11 pt\tCtrl+0");
    POINT pt;
    pt.x = (short)LOWORD(lp);
    pt.y = (short)HIWORD(lp);
    if (pt.x == -1 && pt.y == -1) {
        RECT rc;
        GetWindowRect(h, &rc);
        pt.x = rc.left + D(20);
        pt.y = rc.top + D(20);
    }
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                  pt.x, pt.y, 0, g.wnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case 1: SendMessageW(h, WM_COPY, 0, 0); break;
    case 2: SendMessageW(h, EM_SETSEL, 0, -1); break;
    case 3: CopyConfig(); break;
    case 4: ShowFind(); break;
    case 5: SaveConfigAs(); break;
    case 6: SetFontPt(g.cfgPt + 1); break;
    case 7: SetFontPt(g.cfgPt - 1); break;
    case 8: SetFontPt(11); break;
    }
}

static HWND g_rtfBox = nullptr;
static HWND g_rtfEdit = nullptr;
static HWND g_rtfOwner = nullptr;

struct RtfSrc {
    std::string data;
    size_t off = 0;
};

static DWORD CALLBACK RtfStreamIn(DWORD_PTR cookie, LPBYTE buf, LONG cb, LONG* pcb)
{
    RtfSrc* s = (RtfSrc*)cookie;
    size_t n = 0;
    if (s->off < s->data.size()) {
        n = (size_t)cb;
        if (n > s->data.size() - s->off) n = s->data.size() - s->off;
        memcpy(buf, s->data.data() + s->off, n);
        s->off += n;
    }
    *pcb = (LONG)n;
    return 0;
}

static void LayoutRtfBox(HWND h)
{
    if (!h) return;
    RECT rc;
    GetClientRect(h, &rc);
    int pad = D(10);
    int btnH = D(28);
    if (g_rtfEdit)
        MoveWindow(g_rtfEdit, pad, pad, rc.right - 2 * pad,
                   rc.bottom - 2 * pad - btnH - D(8), TRUE);
    HWND b = GetDlgItem(h, 1);
    if (b)
        MoveWindow(b, rc.right - pad - D(100), rc.bottom - pad - btnH, D(100), btnH, TRUE);
}

static LRESULT CALLBACK RtfBoxProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        LayoutRtfBox(h);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == 1) DestroyWindow(h);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (g_rtfOwner) {
            EnableWindow(g_rtfOwner, TRUE);
            SetForegroundWindow(g_rtfOwner);
        }
        g_rtfBox = nullptr;
        g_rtfEdit = nullptr;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static bool IsRtfText(const std::wstring& v)
{
    std::wstring t = Trim(v);
    return t.size() >= 5 && t[0] == L'{' && _wcsnicmp(t.c_str() + 1, L"\\rtf", 4) == 0;
}

static void ShowRtfPreview(const std::wstring& title, const std::wstring& rtf)
{
    if (g_rtfBox) {
        SetForegroundWindow(g_rtfBox);
        return;
    }
    g_rtfOwner = g.wnd;
    EnableWindow(g_rtfOwner, FALSE);

    RECT orc;
    GetWindowRect(g_rtfOwner, &orc);
    int w = D(760), h = D(540);
    int x = orc.left + ((orc.right - orc.left) - w) / 2;
    int y = orc.top + ((orc.bottom - orc.top) - h) / 2;
    std::wstring caption = L"Предпросмотр RTF — " + title;
    g_rtfBox = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SFXAnalyzerRtfBox", caption.c_str(),
                               WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME,
                               x, y, w, h, g_rtfOwner, nullptr, g.inst, nullptr);
    if (!g_rtfBox) {
        EnableWindow(g_rtfOwner, TRUE);
        return;
    }
    g_rtfEdit = MakeEditor(g_rtfBox, 100);
    SendMessageW(g_rtfEdit, EM_SETBKGNDCOLOR, 0, RGB(255, 255, 255));

    RtfSrc src;
    int need = WideCharToMultiByte(1251, 0, rtf.c_str(), (int)rtf.size(),
                                   nullptr, 0, nullptr, nullptr);
    if (need > 0) {
        src.data.resize((size_t)need);
        WideCharToMultiByte(1251, 0, rtf.c_str(), (int)rtf.size(),
                            &src.data[0], need, nullptr, nullptr);
    }
    EDITSTREAM es;
    ZeroMemory(&es, sizeof(es));
    es.dwCookie = (DWORD_PTR)&src;
    es.pfnCallback = RtfStreamIn;
    LRESULT got = SendMessageW(g_rtfEdit, EM_STREAMIN, SF_RTF, (LPARAM)&es);
    if (got == 0)
        SendMessageW(g_rtfEdit, WM_SETTEXT, 0, (LPARAM)rtf.c_str());

    HWND btn = CreateWindowExW(0, L"BUTTON", L"Закрыть",
                               WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                               0, 0, 10, 10, g_rtfBox, (HMENU)1, g.inst, nullptr);
    SendMessageW(btn, WM_SETFONT, (WPARAM)g.font, TRUE);

    LayoutRtfBox(g_rtfBox);

    ShowWindow(g_rtfBox, SW_SHOW);
    UpdateWindow(g_rtfBox);

    MSG msg;
    while (IsWindow(g_rtfBox) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(g_rtfBox, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

static LRESULT CALLBACK EditorProc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR)
{
    switch (msg) {
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl) {
            switch (wp) {
            case VK_OEM_PLUS:
            case VK_ADD:
                SetFontPt(g.cfgPt + 1);
                return 0;
            case VK_OEM_MINUS:
            case VK_SUBTRACT:
                SetFontPt(g.cfgPt - 1);
                return 0;
            case '0':
            case VK_NUMPAD0:
                SetFontPt(11);
                return 0;
            case 'F':
                ShowFind();
                return 0;
            case 'O':
                CommandOpen();
                return 0;
            case 'S':
                SaveConfigAs();
                return 0;
            case 'A':
                SendMessageW(h, EM_SETSEL, 0, -1);
                return 0;
            }
        }
        if (wp == VK_F5) { ReloadFile(); return 0; }
        if (wp == VK_F3) { FindNext(); return 0; }
        if (wp == VK_RETURN && g.findOn) { FindNext(); return 0; }
        if (wp == VK_ESCAPE && g.findOn) { HideFind(); return 0; }
        break;
    }
    case WM_MOUSEWHEEL: {
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            SetFontPt(g.cfgPt + (delta > 0 ? 1 : -1));
            return 0;
        }
        break;
    }
    case WM_CONTEXTMENU:
        ShowEditorMenu(h, lp);
        return 0;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static std::wstring g_startupFile;

static std::wstring IniPath()
{
    return ExeDir() + L"SFX_Analyzer.ini";
}

typedef HWND(WINAPI* HtmlHelpFn)(HWND, LPCWSTR, UINT, DWORD_PTR);

static std::wstring HelpPath()
{
    return ExeDir() + L"SFX_Analyzer.chm";
}

static bool HelpAvailable()
{
    DWORD attr = GetFileAttributesW(HelpPath().c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void OpenHelp()
{
    std::wstring path = HelpPath();
    if (!HelpAvailable()) {
        SetStatusText(L"Файл справки SFX_Analyzer.chm не найден");
        return;
    }
    static HtmlHelpFn fn = nullptr;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        HMODULE lib = LoadLibraryW(L"hhctrl.ocx");
        if (lib) fn = (HtmlHelpFn)GetProcAddress(lib, "HtmlHelpW");
    }
    if (fn) {
        fn(g.wnd, path.c_str(), 0, 0);
        return;
    }
    ShellExecuteW(g.wnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void LoadSettings()
{
    std::wstring ini = IniPath();
    wchar_t buf[MAX_PATH * 4];
    ZeroMemory(buf, sizeof(buf));

    g.cfgPt = GetPrivateProfileIntW(L"view", L"font", 11, ini.c_str());
    if (g.cfgPt < 8) g.cfgPt = 8;
    if (g.cfgPt > 32) g.cfgPt = 32;
    g.wrap = GetPrivateProfileIntW(L"view", L"wrap", 1, ini.c_str()) != 0;

    GetPrivateProfileStringW(L"view", L"rect", L"", buf, MAX_PATH * 4, ini.c_str());
    if (buf[0]) {
        int x = 0, y = 0, w = 0, h = 0;
        if (swscanf_s(buf, L"%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 200 && h > 200) {
            RECT rc = { x, y, x + w, y + h };
            if (MonitorFromRect(&rc, MONITOR_DEFAULTTONULL)) {
                g.savedRect = rc;
                g.hasSavedRect = true;
            }
        }
    }
}

static void SaveSettings()
{
    std::wstring ini = IniPath();
    WritePrivateProfileStringW(L"view", L"file", nullptr, ini.c_str());
    wchar_t num[32];
    swprintf_s(num, L"%d", g.cfgPt);
    WritePrivateProfileStringW(L"view", L"font", num, ini.c_str());
    swprintf_s(num, L"%d", g.wrap ? 1 : 0);
    WritePrivateProfileStringW(L"view", L"wrap", num, ini.c_str());
    if (g.wnd && !IsIconic(g.wnd)) {
        RECT rc;
        GetWindowRect(g.wnd, &rc);
        swprintf_s(num, L"%d,%d,%d,%d", (int)rc.left, (int)rc.top,
                   (int)(rc.right - rc.left), (int)(rc.bottom - rc.top));
        WritePrivateProfileStringW(L"view", L"rect", num, ini.c_str());
    }
}

static HMENU BuildMenu()
{
    HMENU m = CreateMenu();

    HMENU f = CreatePopupMenu();
    AppendMenuW(f, MF_STRING, ID_FILE_OPEN, L"Открыть…\tCtrl+O");
    AppendMenuW(f, MF_STRING, ID_FILE_REFRESH, L"Обновить\tF5");
    AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(f, MF_STRING, ID_FILE_SAVEAS, L"Сохранить конфигурацию как…\tCtrl+S");
    AppendMenuW(f, MF_STRING, ID_FILE_COPY, L"Копировать конфигурацию");
    AppendMenuW(f, MF_STRING, ID_FILE_EXPLORE, L"Показать в проводнике");
    AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(f, MF_STRING, ID_FILE_EXIT, L"Выход");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)f, L"Файл");

    HMENU v = CreatePopupMenu();
    AppendMenuW(v, MF_STRING | MF_CHECKED, ID_VIEW_WRAP, L"Перенос строк");
    AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(v, MF_STRING, ID_VIEW_IN, L"Шрифт крупнее\tCtrl++");
    AppendMenuW(v, MF_STRING, ID_VIEW_OUT, L"Шрифт мельче\tCtrl+-");
    AppendMenuW(v, MF_STRING, ID_VIEW_RESET, L"Шрифт 11 pt\tCtrl+0");
    AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(v, MF_STRING, ID_VIEW_FIND, L"Найти…\tCtrl+F");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)v, L"Вид");

    HMENU h = CreatePopupMenu();
    if (HelpAvailable())
        AppendMenuW(h, MF_STRING, ID_HELP_CHM, L"Открыть справку\tF1");
    AppendMenuW(h, MF_STRING, ID_HELP_ABOUT, L"О программе");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)h, L"Справка");
    return m;
}

static void UpdateMenuStates(HMENU m)
{
    bool ok = g.doc.info.ok;
    EnableMenuItem(m, ID_FILE_SAVEAS, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, ID_FILE_COPY, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, ID_FILE_EXPLORE, MF_BYCOMMAND |
                  (g.doc.info.path.empty() ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(m, ID_FILE_REFRESH, MF_BYCOMMAND |
                  (g.doc.info.path.empty() ? MF_GRAYED : MF_ENABLED));
    CheckMenuItem(m, ID_VIEW_WRAP, MF_BYCOMMAND | (g.wrap ? MF_CHECKED : MF_UNCHECKED));
}

static LRESULT CALLBACK FindEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR, DWORD_PTR)
{
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN || wp == VK_F3) { FindNext(); return 0; }
        if (wp == VK_ESCAPE) { HideFind(); return 0; }
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static void ShowAbout()
{
    std::wstring about = std::wstring(APP_NAME_W) + L" " APP_VERSION_W L"\n\n"
        L"Разбор конфигурации собранных 7zSFX-инсталляторов.\n"
        L"Чистый C++ / Win32, без сторонних библиотек.\n\n"
        L"Что читает:\n"
        L"  • блок между SFX-модулем и архивом 7z;\n"
        L"  • маркеры ;!@Install@!UTF-8! и ;!@Install@!ANSI!;\n"
        L"  • UTF-8, UTF-8 с BOM и ANSI (CP1251);\n"
        L"  • параметры конфигурации и команды RunProgram /\n"
        L"    ExecuteOnLoad / PreExtract.\n\n"
        L"Подсветка: параметры, строки, переменные, escape-последовательности,\n"
        L"ключевые слова CMD, метки, операторы и комментарии.\n\n"
        L"Горячие клавиши: Ctrl+O, F5, Ctrl+F, F3, Ctrl+S,\n"
        L"Ctrl+колесо — масштаб шрифта.";
    MessageBoxW(g.wnd, about.c_str(), L"О программе", MB_ICONINFORMATION);
}

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        CreateUi(hWnd);
        TabCtrl_SetCurSel(g.tab, PAGE_CFG);
        ShowPage(PAGE_CFG);
        SetWindowSubclass(g.cfg, EditorProc, 1, 0);
        SetWindowSubclass(g.findEdit, FindEditProc, 3, 0);
        ApplyWrap();
        return 0;

    case WM_SIZE:
        LayoutUi(hWnd);
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        RECT rc = { 0, 0, D(820), D(560) };
        AdjustWindowRectEx(&rc, (DWORD)GetWindowLongW(hWnd, GWL_STYLE), TRUE,
                           (DWORD)GetWindowLongW(hWnd, GWL_EXSTYLE));
        mm->ptMinTrackSize.x = rc.right - rc.left;
        mm->ptMinTrackSize.y = rc.bottom - rc.top;
        return 0;
    }

    case WM_INITMENU:
        UpdateMenuStates((HMENU)wp);
        return 0;

    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh->idFrom == ID_TAB && nh->code == TCN_SELCHANGE) {
            ShowPage(TabCtrl_GetCurSel(g.tab));
            return 0;
        }
        if (nh->code == NM_CUSTOMDRAW && nh->idFrom == ID_PARAMS) {
            LPNMLVCUSTOMDRAW cd = (LPNMLVCUSTOMDRAW)lp;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                return CDRF_NOTIFYSUBITEMDRAW;
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                HFONT use = (cd->iSubItem == 0 && g.bold) ? g.bold : g.font;
                if (use) SelectObject(cd->nmcd.hdc, use);
                if (cd->iSubItem == 0) {
                    size_t idx = (size_t)cd->nmcd.dwItemSpec;
                    bool known = idx < g.doc.params.size() && LookupKey(g.doc.params[idx].key) != nullptr;
                    cd->clrText = known ? kClrKey : kClrUnknown;
                } else {
                    cd->clrText = kClrText;
                }
                return CDRF_NEWFONT;
            }
            return CDRF_DODEFAULT;
        }
        if (nh->code == NM_RCLICK && nh->idFrom == ID_PARAMS) {
            HWND lv = nh->hwndFrom;
            POINT pt;
            GetCursorPos(&pt);
            POINT cpt = pt;
            ScreenToClient(lv, &cpt);
            LVHITTESTINFO ht;
            ZeroMemory(&ht, sizeof(ht));
            ht.pt = cpt;
            int item = ListView_HitTest(lv, &ht);
            if (item >= 0 && (size_t)item < g.doc.params.size()) {
                ListView_SetItemState(lv, item, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
                bool rtf = IsRtfText(g.doc.params[(size_t)item].value);
                HMENU m = CreatePopupMenu();
                if (m) {
                    AppendMenuW(m, MF_STRING, 1, L"Копировать значение");
                    AppendMenuW(m, MF_STRING | (rtf ? MF_ENABLED : MF_GRAYED), 2,
                                L"Предпросмотр RTF");
                    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                                  pt.x, pt.y, 0, g.wnd, nullptr);
                    DestroyMenu(m);
                    if (cmd == 1) {
                        CopyToClipboard(g.doc.params[(size_t)item].value);
                        SetStatusText(L"Значение скопировано в буфер обмена");
                    } else if (cmd == 2 && rtf) {
                        ShowRtfPreview(g.doc.params[(size_t)item].key,
                                       g.doc.params[(size_t)item].value);
                    }
                }
            }
            return 0;
        }
        if (nh->code == NM_DBLCLK && (nh->idFrom == ID_PARAMS || nh->idFrom == ID_INFO || nh->idFrom == ID_VERPAGE)) {
            HWND lv = nh->hwndFrom;
            int item = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            if (item >= 0) {
                std::wstring value;
                if (nh->idFrom == ID_PARAMS && (size_t)item < g.doc.params.size()) {
                    value = g.doc.params[(size_t)item].value;
                } else {
                    wchar_t buf[8192];
                    buf[0] = 0;
                    ListView_GetItemText(lv, item, 1, buf, 8192);
                    value = buf;
                }
                if (!value.empty()) {
                    CopyToClipboard(value);
                    SetStatusText(L"Значение скопировано в буфер обмена");
                }
            }
            return 0;
        }
        return 0;
    }

    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        if (count > 0) {
            wchar_t path[MAX_PATH * 4];
            if (DragQueryFileW(drop, 0, path, MAX_PATH * 4)) {
                OpenPath(path);
                if (g.tab) ShowPage(TabCtrl_GetCurSel(g.tab));
                RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
            }
        }
        DragFinish(drop);
        SetForegroundWindow(hWnd);
        return 0;
    }

    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && wp == 'O') { CommandOpen(); return 0; }
        if (ctrl && wp == 'F') { ShowFind(); return 0; }
        if (ctrl && wp == 'S') { SaveConfigAs(); return 0; }
        if (wp == VK_F5) { ReloadFile(); return 0; }
        if (wp == VK_F3) { FindNext(); return 0; }
        if (wp == VK_F1) { OpenHelp(); return 0; }
        if (wp == VK_ESCAPE && g.findOn) { HideFind(); return 0; }
        break;
    }

    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT di = (LPDRAWITEMSTRUCT)lp;
        if (di->CtlID == ID_STRUCTBAR) {
            DrawStructBar(di);
            return TRUE;
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        switch (id) {
        case ID_OPEN:
        case ID_FILE_OPEN:
            CommandOpen();
            return 0;
        case ID_REFRESH:
        case ID_FILE_REFRESH:
            ReloadFile();
            return 0;
        case ID_FILE_SAVEAS:
            SaveConfigAs();
            return 0;
        case ID_FILE_COPY:
            CopyConfig();
            return 0;
        case ID_FILE_EXPLORE:
            ExploreFile();
            return 0;
        case ID_FILE_EXIT:
            DestroyWindow(hWnd);
            return 0;
        case ID_VIEW_WRAP:
            ToggleWrap();
            return 0;
        case ID_VIEW_IN:
            SetFontPt(g.cfgPt + 1);
            return 0;
        case ID_VIEW_OUT:
            SetFontPt(g.cfgPt - 1);
            return 0;
        case ID_VIEW_RESET:
            SetFontPt(11);
            return 0;
        case ID_VIEW_FIND:
            ShowFind();
            return 0;
        case ID_HELP_CHM:
            OpenHelp();
            return 0;
        case ID_HELP_ABOUT:
            ShowAbout();
            return 0;
        case ID_FIND_NEXT:
            FindNext();
            return 0;
        case ID_FIND_CLOSE:
            HideFind();
            return 0;
        case ID_FIND_EDIT:
            if (code == EN_CHANGE) g.lastNeedle.clear();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        SaveSettings();
        DestroyWindow(hWnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wp, lp);
}

static std::wstring ArgValue(const std::wstring& cmd, const wchar_t* name)
{
    std::wstring key = std::wstring(L" ") + name + L"=";
    size_t p = cmd.find(key);
    if (p == NPOS) return std::wstring();
    p += key.size();
    std::wstring val;
    if (p < cmd.size() && cmd[p] == L'"') {
        p++;
        while (p < cmd.size() && cmd[p] != L'"') val += cmd[p++];
    } else {
        while (p < cmd.size() && cmd[p] != L' ' && cmd[p] != L'\t') val += cmd[p++];
    }
    return val;
}

#define IDI_APP 101

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
{
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    g.inst = inst;

    HDC dc = GetDC(nullptr);
    g.dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(nullptr, dc);
    if (g.dpi <= 0) g.dpi = 96;

    std::wstring cmdLine = GetCommandLineW();
    std::wstring dump = ArgValue(cmdLine, L"--dump");
    if (!dump.empty()) {
        SfxInfo info;
        bool ok = InspectSfx(dump, info);
        std::wstring text = ok ? info.text : (L"ОШИБКА: " + info.err);
        std::wstring outPath = ArgValue(cmdLine, L"--out");
        if (!outPath.empty()) {
            WriteUtf8File(outPath, CrlfText(text));
        } else {
            AttachConsole(ATTACH_PARENT_PROCESS);
            HANDLE con = GetStdHandle(STD_OUTPUT_HANDLE);
            if (con && con != INVALID_HANDLE_VALUE) {
                std::string u = ToUtf8(CrlfText(text) + L"\r\n");
                DWORD written = 0;
                WriteFile(con, u.data(), (DWORD)u.size(), &written, nullptr);
            }
        }
        return ok ? 0 : 3;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc > 1 && argv[1][0] != L'-') g_startupFile = argv[1];
        LocalFree(argv);
    }

    LoadSettings();
    CreateFonts();

    WNDCLASSEXW rtc;
    ZeroMemory(&rtc, sizeof(rtc));
    rtc.cbSize = sizeof(rtc);
    rtc.lpfnWndProc = RtfBoxProc;
    rtc.hInstance = inst;
    rtc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    rtc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    rtc.lpszClassName = L"SFXAnalyzerRtfBox";
    RegisterClassExW(&rtc);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"SFXAnalyzerMain";
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 0, 0,
                                 LR_DEFAULTSIZE | LR_SHARED);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT want = { 0, 0, D(1000), D(700) };
    AdjustWindowRectEx(&want, style, TRUE, 0);
    int w = want.right - want.left;
    int h = want.bottom - want.top;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (g.hasSavedRect) {
        x = g.savedRect.left;
        y = g.savedRect.top;
        w = g.savedRect.right - g.savedRect.left;
        h = g.savedRect.bottom - g.savedRect.top;
    }

    HWND hWnd = CreateWindowExW(0, wc.lpszClassName,
                                L"SFX Analyzer",
                                style, x, y, w, h, nullptr, BuildMenu(), inst, nullptr);
    if (!hWnd) return 1;

    ShowWindow(hWnd, SW_SHOW);
    UpdateWindow(hWnd);
    ShowPage(g.page);

    if (!g_startupFile.empty() && FileExists(g_startupFile)) OpenPath(g_startupFile);
    else UpdateUi();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}







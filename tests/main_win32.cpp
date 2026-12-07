// main_win32.cpp: the spec runner's Win32 platform layer, without a CRT
//
// Includes the runner and supplies its platform API with hand-declared
// kernel32 functions: no windows.h, no C runtime, and kernel32.dll the
// only import. tests/CMakeLists.txt links it with -nostartfiles. Memory
// is one committed VirtualAlloc block of 512 MiB, half of it the
// per-file store region (spectest.cpp). Arguments are the command line
// split as CommandLineToArgvW would, as UTF-8. Paths are UTF-8 with
// either separator, made absolute and extended-length (\\?\) before
// use, so MAX_PATH never applies. --alloc's pages are VirtualAlloc
// reservations, committed as they grow.
// Owner: M1 runner, then M4.
//
// This is free and unencumbered software released into the public domain.
#define SPECTEST_PAGES
#include "spectest.cpp"

using c16 = decltype(u'0');

enum : i32 {
    FILE_ATTRIBUTE_NORMAL = 0x80,
    FILE_SHARE_ALL        = 7,
    FILE_TYPE_DISK        = 1,
    GENERIC_READ          = (i32)0x80000000,
    MEM_COMMIT            = 0x1000,
    MEM_RELEASE           = 0x8000,
    MEM_RESERVE           = 0x2000,
    OPEN_EXISTING         = 3,
    PAGE_NOACCESS         = 1,
    PAGE_READWRITE        = 4,
    STD_ERROR_HANDLE      = -12,
};

enum : uz {
    INVALID_HANDLE_VALUE = (uz)-1,
};

#define W32(r, p) extern "C" __declspec(dllimport) r __stdcall p noexcept
W32(b32,    CloseHandle(uz));
W32(uz,     CreateFileW(c16 *, i32, i32, uz, i32, i32, uz));
W32(void,   ExitProcess[[noreturn]](i32));
W32(c16 *,  GetCommandLineW());
W32(b32,    GetConsoleMode(uz, i32 *));
W32(b32,    GetFileSizeEx(uz, i64 *));
W32(i32,    GetFileType(uz));
W32(i32,    GetFullPathNameW(c16 *, i32, c16 *, c16 **));
W32(uz,     GetStdHandle(i32));
W32(b32,    ReadFile(uz, u8 *, i32, i32 *, uz));
W32(byte *, VirtualAlloc(uz, iz, i32, i32));
W32(b32,    VirtualFree(uz, iz, i32));
W32(b32,    WriteConsoleW(uz, c16 *, i32, i32 *, uz));
W32(b32,    WriteFile(uz, u8 *, i32, i32 *, uz));

// GCC emits calls to these even without a CRT, and the library needs
// them (swashm.h). Defining them keeps msvcrt.dll out of the imports.
// Elsewhere than x86 the loops go through volatile pointers, so that
// the compiler can't turn them back into calls to themselves.
#if defined(__x86_64__) || defined(__i386__)
extern "C" void *memcpy(void *dst, void const *src, uz len)
{
    void *r = dst;
    __asm volatile ("rep movsb" : "+D"(dst), "+S"(src), "+c"(len) : : "memory");
    return r;
}

extern "C" void *memmove(void *dst, void const *src, uz len)
{
    void *r = dst;
    if ((uz)dst-(uz)src >= len) {
        __asm volatile ("rep movsb"
                        : "+D"(dst), "+S"(src), "+c"(len) : : "memory");
    } else {                        // overlapping, dst above src
        dst = (u8 *)dst + len - 1;
        src = (u8 *)src + len - 1;
        __asm volatile ("std; rep movsb; cld"
                        : "+D"(dst), "+S"(src), "+c"(len) : : "memory");
    }
    return r;
}

extern "C" void *memset(void *dst, i32 c, uz len)
{
    void *r = dst;
    __asm volatile ("rep stosb" : "+D"(dst), "+c"(len) : "a"(c) : "memory");
    return r;
}
#else
extern "C" void *memcpy(void *dst, void const *src, uz len)
{
    u8 volatile *d = (u8 *)dst;
    u8 volatile *s = (u8 *)src;
    for (uz i = 0; i < len; i++) {
        d[i] = s[i];
    }
    return dst;
}

extern "C" void *memmove(void *dst, void const *src, uz len)
{
    u8 volatile *d = (u8 *)dst;
    u8 volatile *s = (u8 *)src;
    if ((uz)dst-(uz)src >= len) {
        for (uz i = 0; i < len; i++) {
            d[i] = s[i];
        }
    } else {
        for (uz i = len; i > 0; i--) {
            d[i-1] = s[i-1];
        }
    }
    return dst;
}

extern "C" void *memset(void *dst, i32 c, uz len)
{
    u8 volatile *d = (u8 *)dst;
    for (uz i = 0; i < len; i++) {
        d[i] = (u8)c;
    }
    return dst;
}
#endif

extern "C" i32 memcmp(void const *a, void const *b, uz len)
{
    u8 volatile *x = (u8 *)a;
    u8 volatile *y = (u8 *)b;
    for (uz i = 0; i < len; i++) {
        if (x[i] != y[i]) {
            return x[i] - y[i];
        }
    }
    return 0;
}


// UTF-8 and UTF-16, the command line, and extended-length paths

struct Str16 {
    c16 *data = {};
    iz   len  = {};
};

// Decode one code point, advancing *i. A byte that starts no valid
// sequence decodes as itself.
static i32 utf8decode(Str s, iz *i)
{
    u8  c = s[(*i)++];
    i32 n = c>=0xf0 ? 3 : c>=0xe0 ? 2 : c>=0xc0 ? 1 : 0;
    if (!n || *i+n > s.len) {
        return c;
    }
    i32 r = c & (0x3f >> n);
    for (i32 k = 0; k < n; k++) {
        u8 b = s[*i+k];
        if ((b & 0xc0) != 0x80) {
            return c;
        }
        r = r<<6 | (b & 0x3f);
    }
    *i += n;
    return r;
}

static iz utf8encode(u8 *s, i32 c)
{
    if (c < 0x80) {
        s[0] = (u8)c;
        return 1;
    } else if (c < 0x800) {
        s[0] = (u8)(0xc0 | c>>6);
        s[1] = (u8)(0x80 | (c    & 63));
        return 2;
    } else if (c < 0x10000) {
        s[0] = (u8)(0xe0 | c>>12);
        s[1] = (u8)(0x80 | (c>>6 & 63));
        s[2] = (u8)(0x80 | (c    & 63));
        return 3;
    }
    s[0] = (u8)(0xf0 | c>>18);
    s[1] = (u8)(0x80 | (c>>12 & 63));
    s[2] = (u8)(0x80 | (c>>6  & 63));
    s[3] = (u8)(0x80 | (c     & 63));
    return 4;
}

// Encode a code point as UTF-16, returning the length. Surrogate code
// points (from WTF-8) encode as themselves.
static iz utf16encode(c16 *s, i32 c)
{
    if (c > 0x10ffff) {
        c = 0xfffd;
    } else if (c >= 0x10000) {
        c -= 0x10000;
        s[0] = (c16)(0xd800 + (c >> 10));
        s[1] = (c16)(0xdc00 + (c & 0x3ff));
        return 2;
    }
    s[0] = (c16)c;
    return 1;
}

// UTF-8 (or WTF-8) to null-terminated UTF-16.
static Str16 towide(Arena *a, Str s)
{
    Str16 r = {};
    r.data = alloc<c16>(a, s.len+1);    // never more units than bytes
    for (iz i = 0; i < s.len;) {
        r.len += utf16encode(r.data+r.len, utf8decode(s, &i));
    }
    return r;
}

// UTF-16 to UTF-8, unpaired surrogates as WTF-8.
static Str fromwide(Arena *a, c16 *s, iz len)
{
    if (len > (a->end - a->beg)/3) {
        os_oom();
    }
    Str r  = {};
    r.data = allocbytes(a, 3*len);
    for (iz i = 0; i < len; i++) {
        i32 c = s[i];
        if (c>=0xd800 && c<=0xdbff && i+1<len &&
                s[i+1]>=0xdc00 && s[i+1]<=0xdfff) {
            c = 0x10000 + ((c - 0xd800)<<10) + (s[++i] - 0xdc00);
        }
        r.len += utf8encode(r.data+r.len, c);
    }
    a->beg = (byte *)(r.data + r.len);
    return r;
}

struct Args {
    Str *args;
    i32  nargs;
};

// Split a command line like CommandLineToArgvW, quirks included:
// backslashes are literal except before a quote, a doubled quote inside
// quotes is a literal quote that also ends the quoting, and the program
// name has no escapes. Unescapes in place.
static Args splitcmdline(Arena *a, Str cmd)
{
    Str *args = alloc<Str>(a, cmd.len/2 + 2);   // at most this many
    i32  n    = 0;
    iz   i    = 0;                  // read position
    iz   w    = 0;                  // write position, never past i

    if (i<cmd.len && cmd[i]=='"') {
        for (i++; i<cmd.len && cmd[i]!='"'; i++) {
            cmd[w++] = cmd[i];
        }
        i += i < cmd.len;
    } else {
        for (; i<cmd.len && cmd[i]!=' ' && cmd[i]!='\t'; i++) {
            cmd[w++] = cmd[i];
        }
    }
    args[n++] = takehead(cmd, w);

    for (;;) {
        for (; i<cmd.len && (cmd[i]==' ' || cmd[i]=='\t'); i++) {}
        if (i == cmd.len) {
            break;
        }
        iz  beg    = w;
        b32 quoted = 0;
        while (i<cmd.len && (quoted || (cmd[i]!=' ' && cmd[i]!='\t'))) {
            if (cmd[i] == '\\') {
                iz count = 0;
                for (; i<cmd.len && cmd[i]=='\\'; i++, count++) {}
                b32 quote = i<cmd.len && cmd[i]=='"';
                for (iz k = 0; k < (quote ? count/2 : count); k++) {
                    cmd[w++] = '\\';
                }
                if (quote && count%2) {
                    cmd[w++] = cmd[i++];    // escaped quote
                }
            } else if (cmd[i] == '"') {
                i++;
                if (quoted && i<cmd.len && cmd[i]=='"') {
                    cmd[w++] = cmd[i++];
                }
                quoted = !quoted;
            } else {
                cmd[w++] = cmd[i++];
            }
        }
        args[n++] = span(cmd.data+beg, cmd.data+w);
    }
    return {args, n};
}

// Given a full path, as written by GetFullPathNameW at buf+6, prepend
// the extended-length prefix in the space before it: C:\x becomes
// \\?\C:\x, and \\host\share becomes \\?\UNC\host\share. Paths already
// in that form are left alone.
static Str16 extendpath(c16 *buf, iz len)
{
    Str16 r = {buf+6, len};
    c16  *p = r.data;
    if (len>=4 && p[0]=='\\' && p[1]=='\\' &&
            (p[2]=='?' || p[2]=='.') && p[3]=='\\') {
        return r;
    }
    b32 unc = len>=2 && p[0]=='\\' && p[1]=='\\';
    c16 prefix[] = {'\\', '\\', '?', '\\', 'U', 'N', 'C'};
    r.data -= unc ? 6 : 4;
    r.len  += unc ? 6 : 4;
    for (iz i = 0; i < (unc ? 7 : 4); i++) {
        r.data[i] = prefix[i];      // for UNC, replaces the first backslash
    }
    return r;
}

// Absolute, extended-length, null-terminated form of a path. Falls back
// to the plain conversion if the system rejects the path, leaving the
// error for the caller's system call to report.
static Str16 widepath(Arena *a, Str path)
{
    Str16 rel = towide(a, path);
    c16  *buf = alloc<c16>(a, 0);
    iz    max = (a->end - (byte *)buf)/(iz)sizeof(c16) - 8;
    i32   cap = max<0x8000 ? (i32)max : 0x8000;  // the longest path
    i32   len = cap>0 ? GetFullPathNameW(rel.data, cap, buf+6, 0) : 0;
    if (!len || len>=cap) {
        return rel;
    }
    Str16 r = extendpath(buf, len);
    a->beg = (byte *)(r.data + r.len + 1);      // keep the terminator
    return r;
}


// Platform API

struct Os {};

static i32 chunk(iz len)            // bound a single ReadFile/WriteFile
{
    i32 max = 1<<21;
    return len<max ? (i32)len : max;
}

static b32 writeall(uz h, Str s)
{
    for (iz off = 0; off < s.len;) {
        i32 len = chunk(s.len - off);
        if (!WriteFile(h, s.data+off, len, &len, 0) || !len) {
            return 0;
        }
        off += len;
    }
    return 1;
}

static Str os_read(Os *, Arena *a, Str path)
{
    Arena tmp = *a;
    uz h = CreateFileW(
        widepath(&tmp, path).data, GENERIC_READ, FILE_SHARE_ALL, 0,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0
    );
    if (h == INVALID_HANDLE_VALUE) {
        return {};
    }
    i64 size = 0;
    if (GetFileType(h)!=FILE_TYPE_DISK || !GetFileSizeEx(h, &size)) {
        CloseHandle(h);
        return {};
    }
    if (size > a->end - a->beg) {
        os_oom();
    }
    Str r  = {};
    r.data = allocbytes(a, (iz)size);
    while (r.len < size) {
        i32 len = chunk((iz)size - r.len);
        if (!ReadFile(h, r.data+r.len, len, &len, 0) || !len) {
            CloseHandle(h);
            return {};
        }
        r.len += len;
    }
    CloseHandle(h);
    return r;
}

// Consoles get UTF-16, which they display right whatever the code page;
// pipes and files get the UTF-8 bytes.
static b32 os_write(Os *, i32 fd, Str s)
{
    uz  h    = GetStdHandle(-10 - fd);
    i32 mode = 0;
    if (!GetConsoleMode(h, &mode)) {
        return writeall(h, s);
    }
    c16 buf[512];
    i32 len = 0;
    for (iz i = 0; i < s.len;) {
        len += (i32)utf16encode(buf+len, utf8decode(s, &i));
        if (len>countof(buf)-2 || i==s.len) {
            i32 dummy;
            if (!WriteConsoleW(h, buf, len, &dummy, 0)) {
                return 0;
            }
            len = 0;
        }
    }
    return 1;
}

static byte *os_reserve(Os *, iz len)
{
    return VirtualAlloc(0, len, MEM_RESERVE, PAGE_NOACCESS);
}

static b32 os_commit(Os *, byte *beg, iz len)
{
    return VirtualAlloc((uz)beg, len, MEM_COMMIT, PAGE_READWRITE) != 0;
}

static void os_unreserve(Os *, byte *base, iz)
{
    VirtualFree((uz)base, 0, MEM_RELEASE);
}

[[noreturn]] static void os_oom()
{
    writeall(GetStdHandle(STD_ERROR_HANDLE),
             "swashm-spectest: out of memory\n");
    ExitProcess(2);
}

// x86 entry points may get a misaligned stack; realign it for SSE.
#if defined(__x86_64__) || defined(__i386__)
#  define ENTRY extern "C" __attribute((force_align_arg_pointer))
#else
#  define ENTRY extern "C"
#endif

ENTRY void mainCRTStartup()
{
    iz    cap = (iz)1<<29;
    byte *mem = VirtualAlloc(0, cap, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE);
    if (!mem) {
        writeall(GetStdHandle(STD_ERROR_HANDLE),
                 "swashm-spectest: cannot reserve memory\n");
        ExitProcess(2);
    }
    Arena a = {mem, mem+cap};

    c16 *cmd = GetCommandLineW();
    iz   len = 0;
    for (; cmd[len]; len++) {}
    Args args = splitcmdline(&a, fromwide(&a, cmd, len));

    Os os;
    ExitProcess(spectest(&os, a, args.args, args.nargs));
}

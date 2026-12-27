// swashm-wasi: the Windows platform layer, Windows 10 and later
//
// $ g++ -std=c++20 -O2 -fno-exceptions -fno-rtti -nostartfiles
//       -o swashm-wasi.exe wasi/main_win32.cpp libswashm.a
//       -lkernel32 -lntdll -lbcrypt
//
// No windows.h and no C runtime: the few kernel32, ntdll and bcrypt
// functions are declared by hand. Every name is opened with NtCreateFile
// relative to a directory handle, with FILE_OPEN_REPARSE_POINT, so the
// system follows no symlink or junction: the core walks paths and
// follows symlinks itself. Renames, links and deletes act on handles
// too (NtSetInformationFile), with POSIX semantics where the file system
// has them. Making a symlink is the exception: CreateSymbolicLinkW takes
// a path, built from the directory handle's final path, so another
// process renaming the directory in between could misplace the link.
//
// Names are UTF-8 to UTF-16 as WTF-8, so unpaired surrogates survive,
// and those Win32 can't use are EINVAL: reserved characters, a trailing
// dot or space, DOS device names. Consoles read and write UTF-16,
// converted at the boundary; files and pipes are bytes. Symlinks need
// Developer Mode or the privilege (else EPERM). O_NONBLOCK is accepted
// and ignored.
//
// This is free and unencumbered software released into the public domain.
#include "wasi.cpp"

using c16 = decltype(u'0');

enum : u32 {
    ACCESS_DELETE          = 0x10000,
    ACCESS_SYNCHRONIZE     = 0x100000,
    FILE_READ_DATA         = 0x1,       // and FILE_LIST_DIRECTORY
    FILE_WRITE_DATA        = 0x2,
    FILE_APPEND_DATA       = 0x4,
    FILE_READ_EA           = 0x8,
    FILE_WRITE_EA          = 0x10,
    FILE_TRAVERSE          = 0x20,
    FILE_READ_ATTRIBUTES   = 0x80,
    FILE_WRITE_ATTRIBUTES  = 0x100,

    FILE_SHARE_ALL         = 7,
    FILE_OPEN              = 1,
    FILE_CREATE            = 2,
    FILE_OPEN_IF           = 3,

    FILE_DIRECTORY_FILE    = 0x1,
    FILE_SYNC_NONALERT     = 0x20,
    FILE_NON_DIRECTORY     = 0x40,
    FILE_OPEN_REPARSE      = 0x200000,

    OBJ_CASE_INSENSITIVE   = 0x40,

    ATTR_READONLY          = 0x1,
    ATTR_DIRECTORY         = 0x10,
    ATTR_NORMAL            = 0x80,
    ATTR_REPARSE           = 0x400,
    ATTR_SETTABLE          = 0x31a7,        // SetFileAttributesW's
    TAG_SURROGATE          = 0x20000000,    // the tag names another file
    TAG_MOUNT_POINT        = 0xa0000003,    // a junction
    TAG_SYMLINK            = 0xa000000c,

    // NtQueryInformationFile and NtSetInformationFile classes
    CLASS_BASIC            = 4,
    CLASS_RENAME           = 10,
    CLASS_LINK             = 11,
    CLASS_NAMES            = 12,        // NtQueryDirectoryFile
    CLASS_DISPOSITION      = 13,
    CLASS_END_OF_FILE      = 20,
    CLASS_ATTRIBUTE_TAG    = 35,
    CLASS_ID_FULL_DIR      = 38,        // NtQueryDirectoryFile
    CLASS_ID               = 59,        // FILE_ID_INFORMATION
    CLASS_DISPOSITION_EX   = 64,
    CLASS_RENAME_EX        = 65,

    DISPOSE_DELETE         = 0x1,
    DISPOSE_POSIX          = 0x2,
    DISPOSE_IGNORE_RO      = 0x10,
    RENAME_REPLACE         = 0x1,
    RENAME_POSIX           = 0x2,
    RENAME_IGNORE_RO       = 0x40,

    FSCTL_GET_REPARSE      = 0x900a8,
    SYMLINK_RELATIVE       = 1,
    SYMLINK_DIRECTORY      = 1,
    SYMLINK_UNPRIVILEGED   = 2,

    FILE_TYPE_UNKNOWN      = 0,
    FILE_TYPE_DISK         = 1,
    FILE_TYPE_CHAR         = 2,
    FILE_TYPE_PIPE         = 3,

    GENERIC_READ           = 0x80000000,
    OPEN_EXISTING          = 3,
    FLAG_BACKUP_SEMANTICS  = 0x2000000,
    VOLUME_NAME_NONE       = 4,         // GetFinalPathNameByHandleW

    MEM_COMMIT             = 0x1000,
    MEM_RESERVE            = 0x2000,
    MEM_DECOMMIT           = 0x4000,
    MEM_RELEASE            = 0x8000,
    PAGE_NOACCESS          = 1,
    PAGE_READWRITE         = 4,

    CTRL_C_EVENT           = 0,
    CTRL_BREAK_EVENT       = 1,
    WAIT_TIMEOUT_          = 0x102,
    INFINITE_              = 0xffffffff,
    DUPLICATE_SAME_ACCESS  = 2,
    TIMER_HIGH_RESOLUTION  = 2,
    TIMER_ALL_ACCESS       = 0x1f0003,
    RNG_SYSTEM_PREFERRED   = 2,

    STATUS_CONTROL_C_EXIT  = 0xc000013a,
};

enum : i32 {                        // NTSTATUS
    NT_NO_MORE_FILES       = (i32)0x80000006,
    NT_INVALID_INFO_CLASS  = (i32)0xc0000003,
    NT_INVALID_PARAMETER   = (i32)0xc000000d,
    NT_NO_SUCH_FILE        = (i32)0xc000000f,
    NT_ACCESS_DENIED       = (i32)0xc0000022,
    NT_NAME_COLLISION      = (i32)0xc0000035,
    NT_DELETE_PENDING      = (i32)0xc0000056,
    NT_NOT_SUPPORTED       = (i32)0xc00000bb,
    NT_FILE_IS_A_DIRECTORY = (i32)0xc00000ba,
    NT_DIRECTORY_NOT_EMPTY = (i32)0xc0000101,
    NT_NOT_A_DIRECTORY     = (i32)0xc0000103,
    NT_CANNOT_DELETE       = (i32)0xc0000121,
    NT_NOT_A_REPARSE_POINT = (i32)0xc0000275,
};

enum : u32 {                        // Win32 errors
    ERR_FILE_NOT_FOUND     = 2,
    ERR_PATH_NOT_FOUND     = 3,
    ERR_TOO_MANY_OPEN      = 4,
    ERR_ACCESS_DENIED      = 5,
    ERR_INVALID_HANDLE     = 6,
    ERR_NOT_ENOUGH_MEMORY  = 8,
    ERR_OUTOFMEMORY        = 14,
    ERR_NOT_SAME_DEVICE    = 17,
    ERR_WRITE_PROTECT      = 19,
    ERR_SHARING_VIOLATION  = 32,
    ERR_LOCK_VIOLATION     = 33,
    ERR_HANDLE_EOF         = 38,
    ERR_HANDLE_DISK_FULL   = 39,
    ERR_NOT_SUPPORTED      = 50,
    ERR_FILE_EXISTS        = 80,
    ERR_INVALID_PARAMETER  = 87,
    ERR_BROKEN_PIPE        = 109,
    ERR_DISK_FULL          = 112,
    ERR_INVALID_NAME       = 123,
    ERR_NEGATIVE_SEEK      = 131,
    ERR_DIR_NOT_EMPTY      = 145,
    ERR_BUSY               = 170,
    ERR_ALREADY_EXISTS     = 183,
    ERR_FILENAME_TOO_LONG  = 206,
    ERR_NO_DATA            = 232,
    ERR_DIRECTORY          = 267,
    ERR_OPERATION_ABORTED  = 995,
    ERR_NOT_A_REPARSE      = 4390,
    ERR_PRIVILEGE_NOT_HELD = 1314,
    ERR_CANT_RESOLVE       = 1921,
    ERR_INVALID_FUNCTION   = 1,
};

struct UnicodeString {
    u16  len;                       // in bytes
    u16  cap;
    c16 *buf;
};

struct ObjectAttributes {
    u32            len;
    uz             root;
    UnicodeString *name;
    u32            attrs;
    void          *security;
    void          *qos;
};

struct IoStatus {
    uz status;
    uz info;
};

struct Overlapped {
    uz  internal;
    uz  internalhigh;
    u32 offset;
    u32 offsethigh;
    uz  event;
};

struct MemInfo {                    // MEMORY_BASIC_INFORMATION
    void *base;
    void *allocbase;
    u32   allocprotect;             // (PartitionId and padding after)
    uz    size;
    u32   state;
    u32   protect;
    u32   type;
};

struct ByHandleInfo {
    u32 attrs;
    u32 ctime[2];
    u32 atime[2];
    u32 wtime[2];
    u32 volume;
    u32 sizehigh;
    u32 sizelow;
    u32 nlinks;
    u32 indexhigh;
    u32 indexlow;
};

struct BasicInfo {
    i64 creation;                   // FILETIME, 0 for no change
    i64 access;
    i64 write;
    i64 change;
    u32 attrs;
};

struct RenameInfo {                 // and FILE_LINK_INFORMATION
    u32 flags;                      // or a BOOLEAN ReplaceIfExists
    uz  root;
    u32 namelen;                    // in bytes
    c16 name[1];
};

#define W32(r, p) extern "C" __declspec(dllimport) r __stdcall p noexcept
W32(i32,    BCryptGenRandom(uz, u8 *, u32, u32));
W32(void,   AcquireSRWLockExclusive(uz *));
W32(b32,    CancelSynchronousIo(uz));
W32(b32,    CloseHandle(uz));
W32(uz,     CreateEventW(uz, b32, b32, c16 *));
W32(uz,     CreateFileW(c16 *, u32, u32, uz, u32, u32, uz));
W32(uz,     CreateSemaphoreW(uz, i32, i32, c16 *));
W32(uz,     CreateThread(uz, uz, u32 (__stdcall *)(void *), void *, u32,
                         u32 *));
W32(u8,     CreateSymbolicLinkW(c16 *, c16 *, u32));
W32(uz,     CreateWaitableTimerExW(uz, c16 *, u32, u32));
W32(b32,    DeviceIoControl(uz, u32, void *, u32, void *, u32, u32 *, uz));
W32(b32,    DuplicateHandle(uz, uz, uz, uz *, u32, b32, u32));
W32(void,   ExitProcess[[noreturn]](u32));
W32(b32,    FlushFileBuffers(uz));
W32(b32,    FreeEnvironmentStringsW(c16 *));
W32(c16 *,  GetCommandLineW());
W32(b32,    GetConsoleMode(uz, u32 *));
W32(uz,     GetCurrentProcess());
W32(uz,     GetCurrentThread());
W32(c16 *,  GetEnvironmentStringsW());
W32(b32,    GetFileInformationByHandle(uz, ByHandleInfo *));
W32(b32,    GetFileSizeEx(uz, i64 *));
W32(u32,    GetFileType(uz));
W32(u32,    GetFinalPathNameByHandleW(uz, c16 *, u32, u32));
W32(u32,    GetFullPathNameW(c16 *, u32, c16 *, c16 **));
W32(u32,    GetLastError());
W32(b32,    GetProcessTimes(uz, u64 *, u64 *, u64 *, u64 *));
W32(uz,     GetStdHandle(u32));
W32(void,   GetSystemTimePreciseAsFileTime(u64 *));
W32(b32,    GetThreadTimes(uz, u64 *, u64 *, u64 *, u64 *));
W32(i32,    NtCreateFile(uz *, u32, ObjectAttributes *, IoStatus *, i64 *,
                         u32, u32, u32, u32, void *, u32));
W32(i32,    NtQueryDirectoryFile(uz, uz, void *, void *, IoStatus *, void *,
                                 u32, u32, u8, UnicodeString *, u8));
W32(i32,    NtQueryInformationFile(uz, IoStatus *, void *, u32, u32));
W32(i32,    NtSetInformationFile(uz, IoStatus *, void *, u32, u32));
W32(b32,    PeekNamedPipe(uz, void *, u32, u32 *, u32 *, u32 *));
W32(b32,    QueryPerformanceCounter(i64 *));
W32(b32,    QueryPerformanceFrequency(i64 *));
W32(b32,    QueueUserWorkItem(u32 (__stdcall *)(void *), void *, u32));
W32(b32,    ReadConsoleW(uz, c16 *, u32, u32 *, void *));
W32(b32,    ReadFile(uz, u8 *, u32, u32 *, Overlapped *));
W32(b32,    ReleaseSemaphore(uz, i32, i32 *));
W32(void,   ReleaseSRWLockExclusive(uz *));
W32(u32,    RtlNtStatusToDosError(i32));
W32(b32,    SetConsoleCtrlHandler(b32 (__stdcall *)(u32), b32));
W32(b32,    SetEvent(uz));
W32(b32,    SetFilePointerEx(uz, i64, i64 *, u32));
W32(b32,    SetWaitableTimer(uz, i64 *, i32, void *, void *, b32));
W32(b32,    SleepConditionVariableSRW(uz *, uz *, u32, u32));
W32(b32,    SwitchToThread());
W32(void *, VirtualAlloc(void *, uz, u32, u32));
W32(b32,    VirtualFree(void *, uz, u32));
W32(uz,     VirtualQuery(void *, MemInfo *, uz));
W32(u32,    WaitForMultipleObjects(u32, uz *, b32, u32));
W32(void,   WakeAllConditionVariable(uz *));
W32(b32,    WriteConsoleW(uz, c16 *, u32, u32 *, void *));
W32(b32,    WriteFile(uz, u8 *, u32, u32 *, Overlapped *));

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

    bool operator==(Str16 s)
    {
        return len==s.len &&
               (!len || !__builtin_memcmp(data, s.data, (uz)len*2));
    }
};

// Decode one code point, advancing *i. A byte that starts no valid
// sequence decodes as itself; surrogates (WTF-8) decode as themselves.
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
    static i32 const least[] = {0, 0x80, 0x800, 0x10000};
    if (r<least[n] || r>0x10ffff) {
        return c;                   // overlong or too large: never "/"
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
    Str r  = {};
    r.data = alloc<u8>(a, 3*len);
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

static Str span(u8 *beg, u8 *end)
{
    return {beg, end-beg};
}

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

// Absolute, extended-length, null-terminated form of a host path. Falls
// back to the plain conversion if the system rejects the path, leaving
// the error for the caller's system call to report.
static Str16 widepath(Arena *a, Str path)
{
    Str16 rel = towide(a, path);
    c16  *buf = alloc<c16>(a, 0x8000 + 8);
    u32   len = GetFullPathNameW(rel.data, 0x8000, buf+6, 0);
    if (!len || len>=0x8000) {
        return rel;
    }
    return extendpath(buf, len);
}


// Platform state, errors and names

struct Peek {                       // a question to a pipe (askpipe)
    Poll p;                         // and its answer
    uz   sem;                       // released as it's asked, and as it's
    b32  late;                      //   answered, which may come late
};

struct Os {
    uz  stdio[3];                   // as fds 0-2 began
    b32 stream[3];                  // not a file: a pipe, console, device
    b32 console[3];
    Peek peeks[3];                  // for those that are pipes
    u8  pending[4];                 // console output: an incomplete
    i32 npending;                   //   UTF-8 sequence, held for more
    u8  input[4096];                // console input as UTF-8, unread
    iz  inbeg;
    iz  inend;
    c16 high;                       // console input: a high surrogate
    uz  timer;                      // for sleeps
    i64 qpf;                        // QueryPerformanceFrequency
    uz  lock;                       // --dap's mailbox: an SRWLOCK
    uz  cond;                       //   and a CONDITION_VARIABLE
    b32 (*threadfn)(void *);
    void *threadctx;
};

struct OsDir {
    uz  h;
    u8 *buf;
    u32 cap;
    u32 len;
    u32 pos;
    b32 started;
    b32 done;
    u8  name[3*256];                // the last entry's, as UTF-8
};

static volatile i32 interrupted;
static swashm_Exec *interruptexec;
static uz           interruptevent;
static uz           mainthread;

static i32 winerr(u32 e)
{
    switch (e) {
    case 0:                      return 0;
    case ERR_FILE_NOT_FOUND:
    case ERR_PATH_NOT_FOUND:     return E_NOENT;
    case ERR_TOO_MANY_OPEN:      return E_MFILE;
    case ERR_ACCESS_DENIED:      return E_ACCES;
    case ERR_INVALID_HANDLE:     return E_BADF;
    case ERR_NOT_ENOUGH_MEMORY:
    case ERR_OUTOFMEMORY:        return E_NOMEM;
    case ERR_NOT_SAME_DEVICE:    return E_XDEV;
    case ERR_WRITE_PROTECT:      return E_ROFS;
    case ERR_SHARING_VIOLATION:
    case ERR_LOCK_VIOLATION:
    case ERR_BUSY:               return E_BUSY;
    case ERR_HANDLE_DISK_FULL:
    case ERR_DISK_FULL:          return E_NOSPC;
    case ERR_NOT_SUPPORTED:      return E_NOTSUP;
    case ERR_FILE_EXISTS:
    case ERR_ALREADY_EXISTS:     return E_EXIST;
    case ERR_INVALID_PARAMETER:
    case ERR_INVALID_NAME:
    case ERR_NEGATIVE_SEEK:
    case ERR_NOT_A_REPARSE:      return E_INVAL;
    case ERR_BROKEN_PIPE:
    case ERR_NO_DATA:            return E_PIPE;
    case ERR_DIR_NOT_EMPTY:      return E_NOTEMPTY;
    case ERR_FILENAME_TOO_LONG:  return E_NAMETOOLONG;
    case ERR_DIRECTORY:          return E_NOTDIR;
    case ERR_OPERATION_ABORTED:  return interrupted ? E_INTR : E_IO;
    case ERR_PRIVILEGE_NOT_HELD: return E_PERM;
    case ERR_CANT_RESOLVE:       return E_LOOP;
    case ERR_INVALID_FUNCTION:   return E_INVAL;
    }
    return E_IO;
}

static i32 lasterr()
{
    return winerr(GetLastError());
}

static i32 nterr(i32 status)
{
    switch (status) {
    case 0:                      return 0;
    case NT_FILE_IS_A_DIRECTORY: return E_ISDIR;
    case NT_NOT_A_DIRECTORY:     return E_NOTDIR;
    case NT_DIRECTORY_NOT_EMPTY: return E_NOTEMPTY;
    case NT_DELETE_PENDING:      return E_NOENT;
    case NT_NOT_A_REPARSE_POINT: return E_INVAL;
    }
    return winerr(RtlNtStatusToDosError(status));
}

// Whether a name is one Win32 can use, as one component: none of its
// reserved characters, no trailing dot or space, no DOS device. The
// core passes no ".", "..", '/' or NUL, and traps here if it ever does.
static b32 winname(Str name)
{
    if (name==Str(".") || name==Str("..") || findbyte(name, '/')>=0 ||
        findbyte(name, 0)>=0) {
        __builtin_trap();
    }
    if (!name.len) {
        return 1;                   // the handle itself
    }
    for (iz i = 0; i < name.len; i++) {
        u8 c = name[i];
        if (c<0x20 || c=='\\' || c==':' || c=='*' || c=='?' || c=='"' ||
            c=='<' || c=='>' || c=='|') {
            return 0;
        }
    }
    u8 last = name[name.len-1];
    if (last=='.' || last==' ') {
        return 0;
    }

    // The stem, before any extension, less trailing spaces, upper case
    iz stem = findbyte(name, '.');
    stem = stem<0 ? name.len : stem;
    for (; stem>0 && name[stem-1]==' '; stem--) {}
    if (stem<3 || stem>7) {
        return 1;
    }
    u8 up[8] = {};
    for (iz i = 0; i < stem; i++) {
        u8 c = name[i];
        up[i] = c>='a' && c<='z' ? (u8)(c - 32) : c;
    }
    Str s = {up, stem};
    if (s==Str("CON") || s==Str("PRN") || s==Str("AUX") || s==Str("NUL") ||
        s==Str("CONIN$") || s==Str("CONOUT$")) {
        return 0;
    }
    Str base = takehead(s, 3);
    if (base==Str("COM") || base==Str("LPT")) {
        Str tail = cuthead(s, 3);
        if ((tail.len==1 && tail[0]>='0' && tail[0]<='9') ||
            tail==Str("\xc2\xb9") || tail==Str("\xc2\xb2") ||
            tail==Str("\xc2\xb3")) {
            return 0;
        }
    }
    return 1;
}

// Open a name relative to a directory handle, never following a reparse
// point. An empty name opens the handle's own file again.
static i32 ntopen(uz *h, uz dir, Str16 name, u32 access, u32 disp, u32 opts)
{
    UnicodeString us = {};
    us.len = us.cap = (u16)(name.len * 2);
    us.buf = name.data;
    ObjectAttributes oa = {};
    oa.len   = sizeof(oa);
    oa.root  = dir;
    oa.name  = &us;
    oa.attrs = OBJ_CASE_INSENSITIVE;
    IoStatus io = {};
    *h = 0;
    i32 s = NtCreateFile(h, access|ACCESS_SYNCHRONIZE, &oa, &io, 0,
                         ATTR_NORMAL, FILE_SHARE_ALL, disp,
                         opts|FILE_SYNC_NONALERT|FILE_OPEN_REPARSE, 0, 0);
    return nterr(s);
}

struct Name {
    Str16 s;
    i32   err;
};

// A single name of a platform call for the system, with its checks.
static Name widename(Arena *a, Str name)
{
    Name r = {};
    if (!winname(name)) {
        r.err = E_INVAL;
        return r;
    }
    r.s   = towide(a, name);
    r.err = r.s.len>255 ? E_NAMETOOLONG : 0;
    return r;
}

struct Opened {
    uz  h;
    i32 err;
};

// Open a single name for a platform call.
static Opened openname(Arena a, iz dir, Str name, u32 access, u32 disp,
                       u32 opts)
{
    Opened r = {};
    Name   n = widename(&a, name);
    r.err = n.err ? n.err : ntopen(&r.h, (uz)dir, n.s, access, disp, opts);
    return r;
}

struct AttrTag {
    u32 attrs;
    u32 tag;
    i32 err;
};

static AttrTag attrtag(uz h)
{
    AttrTag  r  = {};
    IoStatus io = {};
    u32      buf[2] = {};
    r.err = nterr(NtQueryInformationFile(h, &io, buf, sizeof(buf),
                                         CLASS_ATTRIBUTE_TAG));
    r.attrs = buf[0];
    r.tag   = buf[1];
    return r;
}

// A symlink, a junction, or another reparse point naming another file.
static b32 islink(AttrTag t)
{
    return t.attrs&ATTR_REPARSE && t.tag&TAG_SURROGATE;
}

// A reparse point that stands for its own data, kept elsewhere or
// stored differently, so opening it through its filter reaches only that
// file: cloud files, deduplication, WOF compression, HSM, SIS. Others,
// such as container (WCI) and projected (ProjFS) trees, may redirect.
static b32 isdatatag(u32 tag)
{
    return (tag&0xffff0fff)==0x9000001a || tag==0x80000013 ||
           tag==0x80000017 || tag==0xc0000004 || tag==0x80000006 ||
           tag==0x80000007;
}

static b32 isdir(AttrTag t)
{
    return t.attrs&ATTR_DIRECTORY && !islink(t);
}

// The standard stream with this handle that is a pipe, a console or
// another device, or -1. No other handle is: a mount has none of these,
// whatever its names.
static i32 streamof(Os *os, iz h)
{
    for (i32 i = 0; i < 3; i++) {
        if (os->stream[i] && os->stdio[i]==(uz)h) {
            return i;
        }
    }
    return -1;
}

static b32 isconsole(Os *os, iz h)
{
    for (i32 i = 0; i < 3; i++) {
        if (os->console[i] && os->stdio[i]==(uz)h) {
            return 1;
        }
    }
    return 0;
}

// A pipe has no offsets, but the system ignores one rather than say so.
static b32 ispipe(Os *os, iz h)
{
    return streamof(os, h)>=0 && GetFileType((uz)h)==FILE_TYPE_PIPE;
}

static u8 filetypeof(uz h, AttrTag t)
{
    if (islink(t)) {
        return FT_SYMLINK;
    } else if (t.attrs & ATTR_DIRECTORY) {
        return FT_DIR;
    }
    switch (GetFileType(h)) {
    case FILE_TYPE_DISK: return FT_REG;
    case FILE_TYPE_CHAR: return FT_CHAR;
    }
    return FT_UNKNOWN;              // a pipe
}


// Platform API: files

static Handle os_open(Os *, Arena a, iz dir, Str name, i32 flags)
{
    Handle r      = {};
    u32    access = FILE_READ_ATTRIBUTES;
    u32    disp   = FILE_OPEN;
    u32    opts   = 0;
    if (flags & OS_SEARCH) {
        access |= FILE_TRAVERSE | FILE_READ_DATA;
    } else {
        if (flags & OS_WRITE) {
            access |= FILE_WRITE_DATA | FILE_APPEND_DATA |
                      FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA;
        }
        if (!(flags&OS_WRITE) || flags&OS_READ) {
            access |= FILE_READ_DATA | FILE_READ_EA;
        }
        if (flags & OS_EXCL) {
            disp = FILE_CREATE;     // EEXIST for a directory too
        } else if (flags & OS_CREAT) {
            disp = FILE_OPEN_IF;
            opts = FILE_NON_DIRECTORY;
        }
    }

    Opened o = openname(a, dir, name, access, disp, opts);
    if (o.err) {
        r.err = o.err;
        return r;
    }
    AttrTag t = attrtag(o.h);
    if (t.err || islink(t)) {
        r.err = t.err ? t.err : E_LOOP;
        CloseHandle(o.h);
        return r;
    } else if (flags&(OS_DIR|OS_SEARCH) && !(t.attrs&ATTR_DIRECTORY)) {
        r.err = E_NOTDIR;
        CloseHandle(o.h);
        return r;
    }

    if (t.attrs&ATTR_REPARSE && !isdatatag(t.tag)) {
        r.err = E_ACCES;            // a kind that might lead elsewhere
        CloseHandle(o.h);
        return r;
    } else if (t.attrs & ATTR_REPARSE) {
        // A cloud placeholder, deduplicated file and the like, which
        // names no other file: open it through its driver
        uz  h = 0;
        UnicodeString us = {};
        ObjectAttributes oa = {};
        oa.len   = sizeof(oa);
        oa.root  = o.h;
        oa.name  = &us;
        IoStatus io = {};
        i32 s = NtCreateFile(&h, access|ACCESS_SYNCHRONIZE, &oa, &io, 0,
                             ATTR_NORMAL, FILE_SHARE_ALL, FILE_OPEN,
                             FILE_SYNC_NONALERT, 0, 0);
        CloseHandle(o.h);
        if (s < 0) {
            r.err = nterr(s);
            return r;
        }
        o.h = h;
    }

    if (flags&OS_TRUNC && !(t.attrs&ATTR_DIRECTORY)) {
        IoStatus io  = {};
        i64      eof = 0;
        i32 s = NtSetInformationFile(o.h, &io, &eof, sizeof(eof),
                                     CLASS_END_OF_FILE);
        if (s < 0) {
            r.err = nterr(s);
            CloseHandle(o.h);
            return r;
        }
    }
    r.h    = (iz)o.h;
    r.type = filetypeof(o.h, t);
    return r;
}

static void os_close(Os *, iz h)
{
    CloseHandle((uz)h);
}

static u32 chunk(iz len)            // bound a single ReadFile/WriteFile
{
    iz max = 1<<30;
    return (u32)(len<max ? len : max);
}

// Console input, as UTF-8: buffered ReadConsoleW, a line at a time when
// the console is in line mode, ending in LF rather than CRLF. A line
// beginning with Ctrl-Z is the end.
static Count consoleread(Os *os, iz h, Iov *v, i32 n)
{
    Count r = {};
    while (os->inbeg == os->inend) {    // a lone surrogate reads again
        c16 buf[512];
        u32 len = 0;
        i32 off = 0;
        if (os->high) {
            buf[off++] = os->high;
            os->high   = 0;
        }
        if (!ReadConsoleW((uz)h, buf+off, (u32)(countof(buf)-1-off), &len, 0)) {
            r.err = lasterr();
            return r;
        } else if (!len) {
            // Ctrl-C ends a read with nothing, perhaps before its handler,
            // on another thread, has said so: give it a moment
            WaitForMultipleObjects(1, &interruptevent, 0, 1000);
            if (!interrupted) {
                os->high = off ? buf[0] : 0;    // keep it for next time
                return r;           // nothing, as at the end
            }
        }
        if (interrupted) {
            r.err = E_INTR;
            return r;
        }
        len += (u32)off;
        if (len && buf[0]==0x1a) {
            return r;               // Ctrl-Z
        } else if (len && buf[len-1]>=0xd800 && buf[len-1]<=0xdbff) {
            os->high = buf[--len];  // its pair comes next
        }
        os->inbeg = os->inend = 0;
        for (u32 i = 0; i < len; i++) {
            i32 c = buf[i];
            if (c=='\r' && i+1<len && buf[i+1]=='\n') {
                continue;
            } else if (c>=0xd800 && c<=0xdbff && i+1<len &&
                    buf[i+1]>=0xdc00 && buf[i+1]<=0xdfff) {
                c = 0x10000 + ((c - 0xd800)<<10) + (buf[++i] - 0xdc00);
            }
            os->inend += utf8encode(os->input+os->inend, c);
        }
    }
    for (i32 i = 0; i<n && os->inbeg<os->inend; i++) {
        iz len = os->inend - os->inbeg;
        len = len<v[i].len ? len : v[i].len;
        copybytes(v[i].buf, os->input+os->inbeg, len);
        os->inbeg += len;
        r.n       += len;
    }
    return r;
}

static Count os_read(Os *os, Arena, iz h, Iov *v, i32 n, i64 off)
{
    Count r = {};
    if (isconsole(os, h)) {
        return consoleread(os, h, v, n);
    } else if (off>=0 && ispipe(os, h)) {
        r.err = E_SPIPE;
        return r;
    }

    // A read at an offset leaves the position as it was
    i64 pos = 0;
    if (off>=0 && !SetFilePointerEx((uz)h, 0, &pos, 1)) {
        r.err = lasterr();
        return r;
    }
    b32 stream = streamof(os, h) >= 0;
    for (i32 i = 0; i < n; i++) {
        for (iz done = 0; done < v[i].len;) {
            Overlapped  ov  = {};
            Overlapped *at  = 0;
            i64         o   = off + r.n;
            if (off >= 0) {
                ov.offset     = (u32)o;
                ov.offsethigh = (u32)(o >> 32);
                at = &ov;
            }
            u32 len = 0;
            if (!ReadFile((uz)h, v[i].buf+done, chunk(v[i].len-done), &len,
                          at)) {
                u32 e = GetLastError();
                if (e!=ERR_HANDLE_EOF && e!=ERR_BROKEN_PIPE && !r.n) {
                    r.err = winerr(e);
                    if (r.err==E_IO && interrupted) {
                        r.err = E_INTR;
                    }
                }
                goto out;
            }
            done += len;
            r.n  += len;
            if (!len || done<v[i].len || stream) {
                goto out;           // the end, or all there is for now:
            }                       //   a stream would wait for more
        }
    }
    out:
    if (off >= 0) {
        SetFilePointerEx((uz)h, pos, 0, 0);
    }
    return r;
}

static b32 writeconsole(uz h, c16 *buf, iz len)
{
    for (iz off = 0; off < len;) {
        u32 n = 0;
        u32 want = (u32)(len-off < 4096 ? len-off : 4096);
        if (!WriteConsoleW(h, buf+off, want, &n, 0) || !n) {
            return 0;
        }
        off += n;
    }
    return 1;
}

// Write buf[0..*len) to the console as UTF-16, but for an incomplete
// sequence at the end, which moves to the front for more.
static b32 flushconsole(uz h, u8 *buf, iz *len, c16 *w)
{
    iz end = *len;
    for (iz k = 1; k<=3 && k<=*len; k++) {
        u8 c = buf[*len-k];
        if ((c & 0xc0) == 0x80) {
            continue;
        }
        i32 need = c>=0xf0 ? 4 : c>=0xe0 ? 3 : c>=0xc0 ? 2 : 1;
        if (need > k) {
            end = *len - k;
        }
        break;
    }
    Str s  = {buf, end};
    iz  nw = 0;
    for (iz i = 0; i < s.len;) {
        nw += utf16encode(w+nw, utf8decode(s, &i));
    }
    b32 ok = writeconsole(h, w, nw);
    copybytes(buf, buf+end, *len-end);
    *len -= end;
    return ok;
}

// Console output, as UTF-16, converted a chunk at a time. A UTF-8
// sequence split between writes waits in os->pending for the rest.
static Count consolewrite(Os *os, Arena a, iz h, Iov *v, i32 n)
{
    enum { CHUNK = 1<<14 };
    Count r    = {};
    u8   *buf  = alloc<u8>(&a, CHUNK);
    c16  *w    = alloc<c16>(&a, CHUNK);
    iz    old  = os->npending;     // carried bytes at the front, not ours
    iz    len  = old;
    i64   took = 0;                 // the guest's bytes taken into buf
    copybytes(buf, os->pending, len);
    for (i32 i = 0; i <= n; i++) {
        iz vlen = i<n ? v[i].len : 0;
        for (iz off = 0; off<vlen || (i==n && len>old);) {
            if (i < n) {
                iz take = CHUNK-len<vlen-off ? CHUNK-len : vlen-off;
                copybytes(buf+len, v[i].buf+off, take);
                len  += take;
                off  += take;
                took += take;
                if (len < CHUNK) {
                    continue;       // fill the chunk first
                }
            }
            iz unwritten = len - old;   // of the guest's, should it fail
            if (!flushconsole((uz)h, buf, &len, w)) {
                r.n   = took - unwritten;
                r.err = r.n ? 0 : lasterr();
                return r;
            }
            old          = 0;       // the carry went out with it
            os->npending = 0;
            if (i == n) {
                break;              // left: an incomplete sequence
            }
        }
    }
    os->npending = (i32)len;        // at most 3
    copybytes(os->pending, buf, len);
    r.n = took;
    return r;
}

static Count os_write(Os *os, Arena a, iz h, Iov *v, i32 n, i64 off)
{
    Count r = {};
    if (isconsole(os, h)) {
        return consolewrite(os, a, h, v, n);
    } else if (off>=0 && ispipe(os, h)) {
        r.err = E_SPIPE;
        return r;
    }

    i64 pos  = 0;
    b32 keep = off>=0 || off==-3;
    if (keep && !SetFilePointerEx((uz)h, 0, &pos, 1)) {
        r.err = lasterr();
        return r;
    }
    for (i32 i = 0; i < n; i++) {
        for (iz done = 0; done < v[i].len;) {
            Overlapped  ov = {};
            Overlapped *at = 0;
            if (off < -1) {
                ov.offset = ov.offsethigh = 0xffffffff;     // the end
                at = &ov;
            } else if (off >= 0) {
                i64 o = off + r.n;
                ov.offset     = (u32)o;
                ov.offsethigh = (u32)(o >> 32);
                at = &ov;
            }
            u32 len = 0;
            if (!WriteFile((uz)h, v[i].buf+done, chunk(v[i].len-done), &len,
                           at) || !len) {
                if (!r.n) {
                    r.err = lasterr();
                }
                goto out;
            }
            done += len;
            r.n  += len;
        }
    }
    out:
    if (keep) {
        SetFilePointerEx((uz)h, pos, 0, 0);
    }
    return r;
}

static Count os_seek(Os *, iz h, i64 off, i32 whence)
{
    Count r = {};
    if (GetFileType((uz)h) != FILE_TYPE_DISK) {
        r.err = E_SPIPE;
        return r;
    }
    u32 method = whence==WH_SET ? 0 : whence==WH_CUR ? 1 : 2;
    if (!SetFilePointerEx((uz)h, off, &r.n, method)) {
        r.err = lasterr();
    }
    return r;
}

// The system flushes only through a handle with write access, where
// fsync takes any descriptor. Open the file again for such a handle. If
// that's refused there's nothing to do, nor on a file system that knows
// no flush of a directory (SMB): a success, as POSIX systems have it.
static i32 os_sync(Os *, iz h, b32)
{
    if (GetFileType((uz)h) != FILE_TYPE_DISK) {
        return E_INVAL;
    } else if (FlushFileBuffers((uz)h)) {
        return 0;
    } else if (GetLastError() != ERR_ACCESS_DENIED) {
        return lasterr();
    }
    i32   e    = 0;
    uz    w    = 0;
    c16   none = 0;
    Str16 self = {&none, 0};
    if (!ntopen(&w, (uz)h, self, FILE_APPEND_DATA, FILE_OPEN, 0)) {
        e = FlushFileBuffers(w) ? 0 : lasterr();
        CloseHandle(w);
    }
    return e==E_INVAL ? 0 : e;
}

static i32 os_truncate(Os *, iz h, i64 size)
{
    IoStatus io = {};
    return nterr(NtSetInformationFile((uz)h, &io, &size, sizeof(size),
                                      CLASS_END_OF_FILE));
}

// The core appends by offset (os_write's -2), and non-blocking mode has
// no counterpart for synchronous handles: nothing to do.
static i32 os_setflags(Os *, iz, i32)
{
    return 0;
}

static u64 nsoffiletime(i64 ft)
{
    i64 epoch = 116444736000000000; // 1601 to 1970, in 100 ns
    return ft<epoch ? 0 : (u64)(ft - epoch)*100;
}

static i64 filetimeofns(u64 ns)
{
    return (i64)(ns/100) + 116444736000000000;
}

// Stat an open handle, whatever its type.
static Stat statof(uz h)
{
    Stat    r    = {};
    b32     file = GetFileType(h) == FILE_TYPE_DISK;
    AttrTag t    = file ? attrtag(h) : AttrTag{};
    if (!file || t.err) {
        // A console or pipe: only its type. The system would answer no
        // question about a pipe while another process waits to read it
        r.type = filetypeof(h, {});
        return r;
    }
    r.type = filetypeof(h, t);
    ByHandleInfo bi = {};
    IoStatus     io = {};
    BasicInfo    b  = {};
    if (!GetFileInformationByHandle(h, &bi)) {
        r.err = lasterr();
        return r;
    }
    i32 s = NtQueryInformationFile(h, &io, &b, sizeof(b), CLASS_BASIC);
    if (s < 0) {
        r.err = nterr(s);
        return r;
    }
    r.dev   = bi.volume;
    r.ino   = (u64)bi.indexhigh<<32 | bi.indexlow;
    r.nlink = bi.nlinks;
    r.size  = r.type==FT_DIR ? 0 : (u64)bi.sizehigh<<32 | bi.sizelow;
    r.atim  = nsoffiletime(b.access);
    r.mtim  = nsoffiletime(b.write);
    r.ctim  = nsoffiletime(b.change);
    return r;
}

static Link targetof(Arena *, uz h);

static Stat os_stat(Os *, Arena a, iz dir, Str name)
{
    if (!name.len) {
        return statof((uz)dir);
    }
    Stat   r = {};
    Opened o = openname(a, dir, name, FILE_READ_ATTRIBUTES, FILE_OPEN, 0);
    if (o.err) {
        r.err = o.err;
        return r;
    }
    r = statof(o.h);
    if (!r.err && r.type==FT_SYMLINK) {
        // The system says 0. That stays for a target that can't be read
        r.size = (u64)targetof(&a, o.h).target.len;
    }
    CloseHandle(o.h);
    return r;
}

static i32 os_utimes(Os *, Arena a, iz dir, Str name, u64 atim, u64 mtim,
                     u32 fst)
{
    Opened o = openname(a, dir, name, FILE_WRITE_ATTRIBUTES, FILE_OPEN, 0);
    if (o.err) {
        return o.err;
    }
    u64 now = 0;
    GetSystemTimePreciseAsFileTime(&now);
    BasicInfo b = {};               // zero for no change
    b.access = fst&FST_ATIM_NOW ? (i64)now :
               fst&FST_ATIM     ? filetimeofns(atim) : 0;
    b.write  = fst&FST_MTIM_NOW ? (i64)now :
               fst&FST_MTIM     ? filetimeofns(mtim) : 0;
    IoStatus io = {};
    i32 e = nterr(NtSetInformationFile(o.h, &io, &b, sizeof(b), CLASS_BASIC));
    CloseHandle(o.h);
    return e;
}

// An open symlink's target, or a junction's, as the guest reads it. The
// caller knows h for a reparse point.
static Link targetof(Arena *a, uz h)
{
    Link r = {};
    u32 cap = 1<<14;                // the largest reparse data
    u8 *buf = (u8 *)alloc<u64>(a, cap/8);     // aligned for the system
    u32 len = 0;
    b32 ok  = DeviceIoControl(h, FSCTL_GET_REPARSE, 0, 0, buf, cap, &len, 0);
    r.err = ok ? 0 : lasterr();
    if (r.err) {
        return r;
    }

    u32 tag  = ld32(buf);
    u32 path = tag==TAG_SYMLINK ? 20 : 16;
    if (len<path || (tag!=TAG_SYMLINK && tag!=TAG_MOUNT_POINT)) {
        r.err = E_NOTSUP;           // another kind of link
        return r;
    }
    u32 off  = ld16(buf+8);
    u32 size = ld16(buf+10);
    if (!size) {                    // no substitute name: the print name
        off  = ld16(buf+12);
        size = ld16(buf+14);
    }
    if (path+off+size > len) {
        r.err = E_IO;
        return r;
    }
    c16 *w = alloc<c16>(a, size/2);
    copybytes(w, buf+path+off, size/2*2);
    Str  s = fromwide(a, w, size/2);
    for (iz i = 0; i < s.len; i++) {
        s[i] = s[i]=='\\' ? '/' : s[i];
    }

    // Anything but a relative symlink is absolute, which the core
    // refuses: give it a leading slash if it has none
    b32 relative = tag==TAG_SYMLINK && ld32(buf+16)&SYMLINK_RELATIVE;
    if (!relative && (!s.len || s[0]!='/')) {
        Str t  = {alloc<u8>(a, s.len+1), s.len+1};
        t[0]   = '/';
        copybytes(t.data+1, s.data, s.len);
        s = t;
    }
    if (s.len > PATHMAX) {
        r.err = E_NAMETOOLONG;
        return r;
    }
    r.target = s;
    return r;
}

static Link os_readlink(Os *, Arena *a, iz dir, Str name)
{
    Link   r = {};
    Opened o = openname(*a, dir, name, FILE_READ_ATTRIBUTES, FILE_OPEN, 0);
    if (o.err) {
        r.err = o.err;
        return r;
    }
    AttrTag t = attrtag(o.h);
    if (t.err || !(t.attrs&ATTR_REPARSE)) {
        r.err = t.err ? t.err : E_INVAL;
    } else {
        r = targetof(a, o.h);
    }
    CloseHandle(o.h);
    return r;
}

static i32 os_mkdir(Os *, Arena a, iz dir, Str name)
{
    Opened o = openname(a, dir, name, FILE_READ_ATTRIBUTES, FILE_CREATE,
                        FILE_DIRECTORY_FILE);
    if (!o.err) {
        CloseHandle(o.h);
    }
    return o.err;
}

static void setattrs(uz h, u32 attrs)
{
    IoStatus  io = {};
    BasicInfo b  = {};
    b.attrs = (attrs & ATTR_SETTABLE) | ATTR_NORMAL;
    NtSetInformationFile(h, &io, &b, sizeof(b), CLASS_BASIC);
}

// Delete an open file, at once even while others have it open where the
// file system can, else when the last handle closes. A read-only file
// too: where the system can't ignore the mark, it's taken off for the
// moment, and back on for the file's other links.
static i32 removeopen(uz h)
{
    IoStatus io    = {};
    u32      flags = DISPOSE_DELETE | DISPOSE_POSIX | DISPOSE_IGNORE_RO;
    u32      size  = sizeof(flags);
    u32      how   = CLASS_DISPOSITION_EX;
    i32 s = NtSetInformationFile(h, &io, &flags, size, how);
    if (s == NT_INVALID_PARAMETER) {
        flags &= ~(u32)DISPOSE_IGNORE_RO;   // from Windows 10 1809
        s = NtSetInformationFile(h, &io, &flags, size, how);
    }
    if (s==NT_INVALID_PARAMETER || s==NT_INVALID_INFO_CLASS ||
        s==NT_NOT_SUPPORTED) {
        flags = DISPOSE_DELETE;     // a byte here, without POSIX
        size  = 1;
        how   = CLASS_DISPOSITION;
        s = NtSetInformationFile(h, &io, &flags, size, how);
    }
    if (s==NT_CANNOT_DELETE && !(flags & DISPOSE_IGNORE_RO)) {
        AttrTag t    = attrtag(h);
        uz      w    = 0;
        c16     none = 0;
        Str16   self = {&none, 0};
        if (t.attrs&ATTR_READONLY &&
            !ntopen(&w, h, self, FILE_WRITE_ATTRIBUTES, FILE_OPEN, 0)) {
            setattrs(w, t.attrs & ~(u32)ATTR_READONLY);
            s = NtSetInformationFile(h, &io, &flags, size, how);
            setattrs(w, t.attrs);
            CloseHandle(w);
        }
    }
    return nterr(s);
}

// Remove a name: a directory (dir) or anything else (!dir).
static i32 removename(Arena a, iz dir, Str name, b32 wantdir)
{
    Opened o = openname(a, dir, name, ACCESS_DELETE|FILE_READ_ATTRIBUTES,
                        FILE_OPEN, 0);
    if (o.err) {
        return o.err;
    }
    AttrTag t = attrtag(o.h);
    i32     e = t.err;
    if (!e && wantdir && !isdir(t)) {
        e = E_NOTDIR;
    } else if (!e && !wantdir && isdir(t)) {
        e = E_ISDIR;
    }
    e = e ? e : removeopen(o.h);
    CloseHandle(o.h);
    return e;
}

static i32 os_rmdir(Os *, Arena a, iz dir, Str name)
{
    return removename(a, dir, name, 1);
}

static i32 os_unlink(Os *, Arena a, iz dir, Str name)
{
    return removename(a, dir, name, 0);
}

// The name as FILE_RENAME_INFORMATION (or FILE_LINK_INFORMATION) wants.
static RenameInfo *renameinfo(Arena *a, u32 flags, iz to, Str16 name,
                              u32 *size)
{
    iz          len = (iz)sizeof(RenameInfo) + name.len*2;
    RenameInfo *r   = (RenameInfo *)alloc<u64>(a, (len+7)/8);
    r->flags   = flags;
    r->root    = (uz)to;
    r->namelen = (u32)(name.len * 2);
    copybytes(r->name, name.data, name.len*2);
    *size = (u32)len;
    return r;
}

// An open file's path from the top of its volume, its names as they are
// stored, however it was opened: in another case, or by a short name. A
// file has a path for each hard link, and a handle has the one it was
// opened by. Empty if the system can't say.
static Str16 finalpath(Arena *a, uz h)
{
    u32 cap = 1<<15;                // no path is longer
    c16 *p  = alloc<c16>(a, cap);
    u32 n   = GetFinalPathNameByHandleW(h, p, cap, VOLUME_NAME_NONE);
    return {p, n<cap ? (iz)n : 0};
}

// The last component of a final path.
static Str16 lastname(Str16 path)
{
    iz i = path.len;
    for (; i>0 && path.data[i-1]!='\\'; i--) {}
    return {path.data+i, path.len-i};
}

// Whether directory dir is the directory h or lies within it, by their
// final paths. Only for choosing an error, so a race costs nothing.
static b32 within(Arena a, uz dir, uz h)
{
    Str16 d = finalpath(&a, dir);
    Str16 p = finalpath(&a, h);
    if (!p.len || d.len<p.len) {
        return 0;
    }
    b32 whole = d.len==p.len || d.data[p.len]=='\\';
    d.len = p.len;
    return whole && d==p;
}

// Whether two handles are one file: by FILE_ID_INFORMATION, whose
// 128-bit IDs are unique on ReFS too, else by the 64-bit index.
static b32 samefile(uz a, uz b, Stat sa, Stat sb)
{
    u64      ia[3] = {};
    u64      ib[3] = {};
    IoStatus io    = {};
    if (NtQueryInformationFile(a, &io, ia, sizeof(ia), CLASS_ID)>=0 &&
        NtQueryInformationFile(b, &io, ib, sizeof(ib), CLASS_ID)>=0) {
        return ia[0]==ib[0] && ia[1]==ib[1] && ia[2]==ib[2];
    }
    return sa.dev==sb.dev && sa.ino==sb.ino;
}

// Whether an open directory has no entries but "." and "..".
static i32 dirempty(Arena a, uz h)
{
    uz    d    = 0;
    c16   none = 0;
    Str16 self = {&none, 0};
    i32   e    = ntopen(&d, h, self, FILE_READ_DATA, FILE_OPEN,
                        FILE_DIRECTORY_FILE);
    if (e) {
        return e;
    }
    u32 cap = 1<<12;
    u8 *buf = (u8 *)alloc<u64>(&a, cap/8);    // aligned for the system
    for (u8 restart = 1; !e; restart = 0) {
        IoStatus io = {};
        i32 s = NtQueryDirectoryFile(d, 0, 0, 0, &io, buf, cap,
                                     CLASS_NAMES, 0, 0, restart);
        if (s==NT_NO_MORE_FILES || s==NT_NO_SUCH_FILE) {
            break;
        } else if (s < 0) {
            e = nterr(s);
            break;
        }
        // FILE_NAMES_INFORMATION: next, index, length, name
        for (u32 pos = 0; pos < (u32)io.info;) {
            u8 *p    = buf + pos;
            u32 next = ld32(p);
            u32 size = ld32(p+8);
            b32 dot  = size==2 && ld16(p+12)=='.';
            b32 dots = size==4 && ld16(p+12)=='.' && ld16(p+14)=='.';
            if (!dot && !dots) {
                e = E_NOTEMPTY;
                break;
            }
            pos = next ? pos+next : (u32)io.info;
        }
    }
    CloseHandle(d);
    return e;
}

// Rename an open file to name in directory to, replacing nothing.
static i32 renameopen(Arena a, uz h, iz to, Str16 name)
{
    u32         size = 0;
    RenameInfo *ri   = renameinfo(&a, 0, to, name, &size);
    IoStatus    io   = {};
    return nterr(NtSetInformationFile(h, &io, ri, size, CLASS_RENAME));
}

// Set a name's attributes. False if it can't be opened for that.
static b32 markname(Arena a, iz dir, Str name, u32 attrs)
{
    Opened o = openname(a, dir, name, FILE_WRITE_ATTRIBUTES, FILE_OPEN, 0);
    if (o.err) {
        return 0;
    }
    setattrs(o.h, attrs);
    CloseHandle(o.h);
    return 1;
}

static i32 os_rename(Os *, Arena a, iz dir, Str name, iz to, Str toname)
{
    Name to16 = widename(&a, toname);
    if (to16.err) {
        return to16.err;
    }
    Opened src = openname(a, dir, name, ACCESS_DELETE|FILE_READ_ATTRIBUTES,
                          FILE_OPEN, 0);
    if (src.err) {
        return src.err;
    }
    AttrTag st = attrtag(src.h);
    i32     e  = st.err;

    // POSIX rules for what is already there: a file for a file, an
    // empty directory for a directory, and nothing for the same file.
    // A directory replaced moves aside first, and comes back if the
    // rename fails, since Windows replaces no directory.
    Opened dst   = openname(a, to, toname, ACCESS_DELETE|FILE_READ_ATTRIBUTES,
                            FILE_OPEN, 0);
    b32    aside = 0;
    Str16  back  = {};              // its name, to put it back
    u32    mark  = 0;               // a replaced file's attributes, if it's
                                    //   read-only and has no other link
    if (!e && !dst.err) {
        AttrTag dt = attrtag(dst.h);
        Stat    ss = statof(src.h);
        Stat    ds = statof(dst.h);
        if (dt.err || ss.err || ds.err) {
            e = dt.err ? dt.err : ss.err ? ss.err : ds.err;
        } else if (samefile(src.h, dst.h, ss, ds)) {
            // Hard links stay as they are, as does a name renamed to
            // itself. Else it's one name in two cases: change it. For a
            // file with more links, equal final paths say that it is,
            // but not if they are empty
            Str16 from = finalpath(&a, src.h);
            Str16 into = finalpath(&a, dst.h);
            b32   one  = ss.nlink<2 || (from.len && from==into);
            if (name==toname || !one) {
                CloseHandle(dst.h);
                CloseHandle(src.h);
                return 0;
            }
        } else if (isdir(st) && !isdir(dt)) {
            e = E_NOTDIR;
        } else if (!isdir(st) && isdir(dt)) {
            e = E_ISDIR;
        } else if (isdir(dt)) {
            e = dirempty(a, dst.h);
            back = lastname(finalpath(&a, dst.h));
            if (!e && !back.len) {
                e = E_IO;
            }
            if (!e) {
                u8 rnd[8] = {};
                os_random(0, rnd, countof(rnd));
                u8 tmp[40] = ".swashm-wasi-";
                iz len     = 13;
                for (iz i = 0; i < countof(rnd); i++) {
                    tmp[len++] = (u8)"0123456789abcdef"[rnd[i]>>4];
                    tmp[len++] = (u8)"0123456789abcdef"[rnd[i]&15];
                }
                // Not within the call: it copies the arena, before or
                // after the name takes its place there
                Str16 wide = towide(&a, {tmp, len});
                e = renameopen(a, dst.h, to, wide);
                aside = !e;
            }
        } else if (dt.attrs&ATTR_READONLY && ds.nlink<2) {
            mark = dt.attrs;
        }
    }

    if (!dst.err && !aside) {
        CloseHandle(dst.h);         // no open file is replaced without
    }                               //   POSIX semantics, as over SMB

    if (!e) {
        u32         size  = 0;
        u32         flags = RENAME_REPLACE | RENAME_POSIX;
        RenameInfo *ri    = renameinfo(&a, flags|RENAME_IGNORE_RO, to, to16.s,
                                       &size);
        u32         how   = CLASS_RENAME_EX;
        IoStatus    io    = {};
        i32 s = NtSetInformationFile(src.h, &io, ri, size, how);
        if (s == NT_INVALID_PARAMETER) {
            ri->flags = flags;      // the last is from Windows 10 1809
            s = NtSetInformationFile(src.h, &io, ri, size, how);
        }
        if (s==NT_INVALID_PARAMETER || s==NT_INVALID_INFO_CLASS ||
            s==NT_NOT_SUPPORTED) {
            ri->flags = 1;          // ReplaceIfExists, without POSIX
            how = CLASS_RENAME;
            s = NtSetInformationFile(src.h, &io, ri, size, how);
        }
        // The mark wasn't ignored: FAT calls that a collision
        if (mark && !(ri->flags & RENAME_IGNORE_RO) &&
            (s==NT_ACCESS_DENIED || s==NT_NAME_COLLISION) &&
            markname(a, to, toname, mark & ~(u32)ATTR_READONLY)) {
            s = NtSetInformationFile(src.h, &io, ri, size, how);
            if (s < 0) {
                markname(a, to, toname, mark);
            }
        }
        e = nterr(s);
    }
    if (e==E_ACCES && isdir(st) && within(a, (uz)to, src.h)) {
        e = E_INVAL;                // into itself, as POSIX says
    }
    if (aside) {
        if (e) {
            renameopen(a, dst.h, to, back);     // put it back
        } else {
            // Rarely fails (another process filling it): the rename
            // stands, as does the aside
            removeopen(dst.h);
        }
        CloseHandle(dst.h);
    }
    CloseHandle(src.h);
    return e;
}

static i32 os_link(Os *, Arena a, iz dir, Str name, iz to, Str toname)
{
    Name to16 = widename(&a, toname);
    if (to16.err) {
        return to16.err;
    }
    Opened src = openname(a, dir, name, FILE_READ_ATTRIBUTES, FILE_OPEN, 0);
    if (src.err) {
        return src.err;
    }
    AttrTag t = attrtag(src.h);
    i32     e = t.err ? t.err : isdir(t) ? E_PERM : 0;
    if (!e) {
        u32         size = 0;
        RenameInfo *li   = renameinfo(&a, 0, to, to16.s, &size);
        IoStatus    io   = {};
        e = nterr(NtSetInformationFile(src.h, &io, li, size, CLASS_LINK));
    }
    CloseHandle(src.h);
    return e;
}

static i32 os_symlink(Os *, Arena a, Str target, iz dir, Str name,
                      b32 targetdir)
{
    Name n = widename(&a, name);
    if (n.err) {
        return n.err;
    }
    for (iz i = 0; i < target.len; i++) {
        if (target[i]=='\\' || target[i]==':') {
            return E_INVAL;         // a separator, or a drive or stream
        }
    }

    // Something already there is EEXIST, which CreateSymbolicLinkW calls
    // access denied for a directory
    Opened o = openname(a, dir, name, FILE_READ_ATTRIBUTES, FILE_OPEN, 0);
    if (!o.err) {
        CloseHandle(o.h);
        return E_EXIST;
    }

    // CreateSymbolicLinkW wants a path: the directory's, and the name
    u32  cap  = 0x8000;
    c16 *path = alloc<c16>(&a, cap+256+2);
    u32  len  = GetFinalPathNameByHandleW((uz)dir, path, cap, 0);
    if (!len || len>=cap) {
        return len ? E_NAMETOOLONG : lasterr();
    }
    path[len++] = '\\';
    copybytes(path+len, n.s.data, n.s.len*2);
    path[len+(u32)n.s.len] = 0;

    Str16 t = towide(&a, target);
    for (iz i = 0; i < t.len; i++) {
        t.data[i] = t.data[i]=='/' ? '\\' : t.data[i];
    }
    u32 flags = targetdir ? (u32)SYMLINK_DIRECTORY : 0;
    if (CreateSymbolicLinkW(path, t.data, flags|SYMLINK_UNPRIVILEGED)) {
        return 0;
    }
    u32 e = GetLastError();
    if (e == ERR_INVALID_PARAMETER) {   // a system without the flag
        if (CreateSymbolicLinkW(path, t.data, flags)) {
            return 0;
        }
        e = GetLastError();
    }
    return winerr(e);
}

static Dir os_opendir(Os *, iz h)
{
    Dir   r    = {};
    uz    d    = 0;
    c16   none = 0;
    Str16 self = {&none, 0};
    r.err = ntopen(&d, (uz)h, self, FILE_READ_DATA|FILE_READ_ATTRIBUTES,
                   FILE_OPEN, FILE_DIRECTORY_FILE);
    if (r.err) {
        return r;
    }
    iz    cap = 1<<16;
    byte *mem = os_alloc((iz)sizeof(OsDir) + cap);
    if (!mem) {
        CloseHandle(d);
        r.err = E_NOMEM;
        return r;
    }
    OsDir *od = (OsDir *)mem;
    od->h   = d;
    od->buf = (u8 *)(mem + sizeof(OsDir));
    od->cap = (u32)cap;
    r.d = od;
    return r;
}

static Entry os_readdir(Os *, OsDir *d)
{
    for (;;) {
        Entry r = {};
        if (d->pos >= d->len) {
            if (d->done) {
                return r;
            }
            IoStatus io = {};
            i32 s = NtQueryDirectoryFile(d->h, 0, 0, 0, &io, d->buf, d->cap,
                                         CLASS_ID_FULL_DIR, 0, 0,
                                         !d->started);
            d->started = 1;
            if (s==NT_NO_MORE_FILES || s==NT_NO_SUCH_FILE) {
                d->done = 1;
                return r;
            } else if (s < 0) {
                r.err = nterr(s);
                return r;
            }
            d->len = (u32)io.info;
            d->pos = 0;
            if (!d->len) {
                d->done = 1;
                return r;
            }
        }

        // FILE_ID_FULL_DIR_INFORMATION
        u8 *e    = d->buf + d->pos;
        u32 next = ld32(e+0);
        u32 attr = ld32(e+56);
        u32 size = ld32(e+60);
        u32 tag  = ld32(e+64);
        d->pos = next ? d->pos+next : d->len;

        if (size > 2*255) {
            continue;               // longer than any that can be opened
        }
        Arena room = {(byte *)d->name, (byte *)d->name + sizeof(d->name)};
        r.name = fromwide(&room, (c16 *)(e + 80), size/2);
        if (r.name==Str(".") || r.name==Str("..")) {
            continue;
        }
        r.ino = ld64(e+72);
        AttrTag t = {attr, tag, 0};
        r.type = islink(t) ? FT_SYMLINK :
                 attr&ATTR_DIRECTORY ? FT_DIR : FT_REG;
        return r;
    }
}

static void os_closedir(Os *, OsDir *d)
{
    CloseHandle(d->h);
    VirtualFree(d, 0, MEM_RELEASE);
}

static Handle os_stdio(Os *os, i32 fd)
{
    Handle r = {};
    uz     h = GetStdHandle((u32)(-10 - fd));
    u32    t = h && h!=(uz)-1 ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    u32    m = 0;
    if (t == FILE_TYPE_UNKNOWN) {
        r.err = E_BADF;
        return r;
    }
    r.h    = (iz)h;
    r.type = t==FILE_TYPE_DISK ? FT_REG :
             t==FILE_TYPE_CHAR ? FT_CHAR : FT_UNKNOWN;
    r.tty  = t==FILE_TYPE_CHAR && GetConsoleMode(h, &m);
    os->stdio[fd]   = h;
    os->stream[fd]  = t != FILE_TYPE_DISK;
    os->console[fd] = r.tty;
    if (t==FILE_TYPE_PIPE && !os->peeks[fd].sem) {
        os->peeks[fd].sem = CreateSemaphoreW(0, 0, 2, 0);
    }
    return r;
}

// It ends for whoever has its other end when this process does.
static void os_endstdio(Os *, iz) {}

static Handle os_mount(Os *, Arena a, Str path)
{
    Handle r = {};
    uz     h = CreateFileW(widepath(&a, path).data,
                           FILE_READ_DATA|FILE_TRAVERSE|FILE_READ_ATTRIBUTES|
                           ACCESS_SYNCHRONIZE, FILE_SHARE_ALL, 0,
                           OPEN_EXISTING, FLAG_BACKUP_SEMANTICS, 0);
    if (h == (uz)-1) {
        r.err = lasterr();
        return r;
    }
    AttrTag t = attrtag(h);
    if (t.err || !(t.attrs&ATTR_DIRECTORY)) {
        r.err = t.err ? t.err : E_NOTDIR;
        CloseHandle(h);
        return r;
    }
    r.h    = (iz)h;
    r.type = FT_DIR;
    return r;
}


// Platform API: the rest

static i64 os_clock(Os *os, i32 id)
{
    u64 a = 0, b = 0, kernel = 0, user = 0;
    switch (id) {
    case CLK_REALTIME:
        GetSystemTimePreciseAsFileTime(&a);
        return (i64)nsoffiletime((i64)a);
    case CLK_MONOTONIC: {
        i64 c = 0;
        QueryPerformanceCounter(&c);
        return c/os->qpf*1000000000 + c%os->qpf*1000000000/os->qpf;
    }
    case CLK_PROCESS:
        if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &kernel, &user)) {
            return -1;
        }
        return (i64)((kernel + user) * 100);
    }
    if (!GetThreadTimes(GetCurrentThread(), &a, &b, &kernel, &user)) {
        return -1;
    }
    return (i64)((kernel + user) * 100);
}

static i64 os_clockres(Os *os, i32 id)
{
    if (id == CLK_MONOTONIC) {
        i64 r = 1000000000 / os->qpf;
        return r ? r : 1;
    }
    return 100;
}

static i32 os_random(Os *, u8 *buf, iz len)
{
    for (iz off = 0; off < len;) {
        u32 n = chunk(len - off);
        if (BCryptGenRandom(0, buf+off, n, RNG_SYSTEM_PREFERRED) < 0) {
            return E_IO;
        }
        off += n;
    }
    return 0;
}

// Ask a pipe whether it has data or is at its end, perhaps on a thread.
static u32 __stdcall peekmain(void *arg)
{
    Peek *q     = (Peek *)arg;
    u32   avail = 0;
    ReleaseSemaphore(q->sem, 1, 0);
    q->p.hangup = !PeekNamedPipe((uz)q->p.h, 0, 0, 0, &avail, 0);
    q->p.ready  = q->p.hangup || avail;
    ReleaseSemaphore(q->sem, 1, 0);
    return 0;
}

// Whether a pipe is ready to read. Programs that share it have handles to
// one file object, which takes a call at a time: while another waits to
// read, a question would wait too. The handle is signaled if no call is in
// progress. If it's not, a thread asks, and with no answer at once the pipe
// isn't ready. So only a read that starts just after this look can still
// hold it up.
static void askpipe(Peek *q, Poll *p)
{
    uz h = (uz)p->h;
    if (q->late && WaitForMultipleObjects(1, &q->sem, 0, 10)!=0) {
        return;                     // the last question still waits
    }
    q->p = *p;                      // else its answer is old: ask again
    if (WaitForMultipleObjects(1, &h, 0, 0)==0 ||
        !QueueUserWorkItem(peekmain, q, 0)) {
        peekmain(q);
    }
    WaitForMultipleObjects(1, &q->sem, 0, INFINITE_);
    q->late = WaitForMultipleObjects(1, &q->sem, 0, 10) != 0;
    if (!q->late) {
        *p = q->p;
    }
}

// Wait for readiness: files always are, and so is anything to write.
// Consoles signal input, and pipes are peeked at every 10 ms. That's once
// for each standard stream, however many subscriptions it has.
static i32 os_poll(Os *os, Arena, Poll *p, i32 n, i64 timeout)
{
    i64  start = os_clock(os, CLK_MONOTONIC);
    b32  any   = 0;
    Poll in[3] = {};                // the streams to read, h set if so
    for (i32 i = 0; i < n; i++) {
        i32 s = p[i].write ? -1 : streamof(os, p[i].h);
        p[i].ready = s < 0;
        any |= p[i].ready;
        if (s >= 0) {
            in[s].h = p[i].h;
        }
    }

    for (;;) {
        if (interrupted) {
            return E_INTR;
        }
        uz  waits[5] = {interruptevent};    // the consoles, the timer
        u32 nwaits   = 1;
        b32 pipes    = 0;
        for (i32 s = 0; s < 3; s++) {
            uz h = (uz)in[s].h;
            if (!h) {
                continue;
            } else if (os->console[s]) {
                in[s].ready = os->inbeg<os->inend ||
                              WaitForMultipleObjects(1, &h, 0, 0)==0;
                if (!in[s].ready) {
                    waits[nwaits++] = h;
                }
            } else if (GetFileType(h) != FILE_TYPE_PIPE) {
                in[s].ready = 1;    // NUL and the like
            } else {
                askpipe(os->peeks+s, in+s);
                pipes |= !in[s].ready;
            }
            any |= in[s].ready;
        }
        if (any) {
            break;
        }

        i64 left = INFINITE_;
        if (timeout >= 0) {
            left = timeout - (os_clock(os, CLK_MONOTONIC) - start);
            if (left <= 0) {
                return 0;
            }
            // A high-resolution timer for the deadline, when it's sooner
            // than any other wake
            i64 due = -(left + 99)/100;
            if (os->timer && SetWaitableTimer(os->timer, &due, 0, 0, 0, 0)) {
                waits[nwaits++] = os->timer;
                left = INFINITE_;
            } else {
                left = left/1000000 + 1;
            }
        }
        u32 ms = left<INFINITE_ ? (u32)left : (u32)INFINITE_;
        if (pipes) {
            ms = ms<10 ? ms : 10;
        }
        u32 w = WaitForMultipleObjects(nwaits, waits, 0, ms);
        if (w==nwaits-1 && waits[w]==os->timer) {
            return 0;               // the deadline
        } else if (!n && w!=0) {
            return 0;               // a plain sleep
        }
    }

    for (i32 i = 0; i < n; i++) {
        i32 s = p[i].write ? -1 : streamof(os, p[i].h);
        if (s >= 0) {
            p[i].ready  = in[s].ready;
            p[i].hangup = in[s].hangup;
        }
    }
    return 0;
}

static void os_yield(Os *)
{
    SwitchToThread();
}

static Str *os_environ(Os *, Arena *a, i32 *n)
{
    c16 *env   = GetEnvironmentStringsW();
    i32  count = 0;
    for (c16 *p = env; p && *p; count++) {
        for (; *p; p++) {}
        p++;
    }
    Str *r = alloc<Str>(a, count);
    *n = 0;
    for (c16 *p = env; p && *p;) {
        iz len = 0;
        for (; p[len]; len++) {}
        if (p[0] != '=') {          // not cmd.exe's per-drive directories
            r[(*n)++] = fromwide(a, p, len);
        }
        p += len + 1;
    }
    if (env) {
        FreeEnvironmentStringsW(env);
    }
    return r;
}

static byte *os_alloc(iz len)
{
    return (byte *)VirtualAlloc(0, (uz)len, MEM_COMMIT|MEM_RESERVE,
                                PAGE_READWRITE);
}

// A whole block, released, or a block's tail, decommitted.
static void os_free(byte *p, iz len)
{
    MemInfo mi = {};
    if (VirtualQuery(p, &mi, sizeof(mi)) && mi.allocbase==p) {
        VirtualFree(p, 0, MEM_RELEASE);
    } else {
        VirtualFree(p, (uz)len, MEM_DECOMMIT);
    }
}

static Str os_readfile(Os *, Arena scratch, Str path)
{
    Str r = {};
    uz  h = CreateFileW(widepath(&scratch, path).data, GENERIC_READ,
                        FILE_SHARE_ALL, 0, OPEN_EXISTING, ATTR_NORMAL, 0);
    i64 size = 0;
    if (h == (uz)-1) {
        return r;
    } else if (GetFileType(h)!=FILE_TYPE_DISK || !GetFileSizeEx(h, &size) ||
               (u64)size>(uz)-1>>2) {
        CloseHandle(h);
        return r;
    }
    r.data = (u8 *)os_alloc((iz)size + 1);
    while (r.data && r.len<size) {
        u32 got = 0;
        if (!ReadFile(h, r.data+r.len, chunk((iz)size-r.len), &got, 0) ||
            !got) {
            os_free((byte *)r.data, (iz)size + 1);
            r.data = 0;
            break;
        }
        r.len += got;
    }
    CloseHandle(h);
    return r.data ? r : Str{};
}

static void os_print(Os *, Str s)
{
    uz  h = GetStdHandle((u32)-12);
    u32 m = 0;
    if (GetConsoleMode(h, &m)) {
        byte mem[1<<10];
        for (iz off = 0; off < s.len;) {
            Arena a   = {mem, mem+sizeof(mem)};
            iz    len = s.len-off < 500 ? s.len-off : 500;
            for (i32 k = 0; k<3 && off+len<s.len &&
                            (s[off+len]&0xc0)==0x80; k++) {
                len--;              // not mid-sequence, if it's UTF-8
            }
            Str16 w = towide(&a, {s.data+off, len});
            writeconsole(h, w.data, w.len);
            off += len;
        }
        return;
    }
    for (iz off = 0; off < s.len;) {
        u32 n = 0;
        if (!WriteFile(h, s.data+off, chunk(s.len-off), &n, 0) || !n) {
            return;
        }
        off += n;
    }
}

[[noreturn]] static void os_oom()
{
    os_print(0, "swashm-wasi: out of memory\n");
    ExitProcess(STATUS_FAIL);
}

// The console runs this on a thread of its own. It stops the guest at
// its next fuel slice (swashm_interrupt is the one call another thread
// may make), cancels a blocked read, and wakes a wait. The second
// Ctrl-C terminates.
static b32 __stdcall onctrl(u32 event)
{
    static i32 count;
    if ((event!=CTRL_C_EVENT && event!=CTRL_BREAK_EVENT) || count++) {
        return 0;
    }
    interrupted = 1;
    if (interruptexec) {
        swashm_interrupt(interruptexec);
    }
    SetEvent(interruptevent);
    CancelSynchronousIo(mainthread);
    return 1;
}

static void os_oninterrupt(Os *, swashm_Exec *x)
{
    interruptexec = x;
    SetConsoleCtrlHandler(onctrl, 1);
}

// The memory hook: reserve the memory's whole max (at most 8 GiB, or
// 256 MiB on 32-bit hosts), commit min, commit growth in place, release
// it all. The reservation is a function of max alone, so growth and
// release recompute it.
static uz hookreserve(iz max)
{
    uz cap = sizeof(void *)==8 ? (uz)1<<33 : (uz)1<<28;
    uz r   = (uz)max<cap ? (uz)max : cap;
    return r ? r : 1;               // a size-0 max still needs a block
}

static void *os_memhook(void *, void *ptr, iz old, iz size, iz max)
{
    uz reserve = hookreserve(max);
    if (!ptr) {
        if ((uz)size > reserve) {
            return 0;
        }
        byte *p = (byte *)VirtualAlloc(0, reserve, MEM_RESERVE,
                                       PAGE_NOACCESS);
        if (p && size && !VirtualAlloc(p, (uz)size, MEM_COMMIT,
                                       PAGE_READWRITE)) {
            VirtualFree(p, 0, MEM_RELEASE);
            return 0;
        }
        return p;
    } else if (!size) {
        VirtualFree(ptr, 0, MEM_RELEASE);
        return 0;
    }
    if ((uz)size>reserve || !VirtualAlloc((byte *)ptr+old, (uz)(size-old),
                                          MEM_COMMIT, PAGE_READWRITE)) {
        return 0;
    }
    return ptr;
}

// x86 entry points may get a misaligned stack; realign it for SSE.
#if defined(__x86_64__) || defined(__i386__)
#  define ENTRY extern "C" __attribute((force_align_arg_pointer))
#  define REALIGN __attribute((force_align_arg_pointer))
#else
#  define ENTRY extern "C"
#  define REALIGN
#endif

static i32 os_exitcode(i64 status)
{
    return status==STATUS_TRAP      ? 3 :
           status==STATUS_INTERRUPT ? (i32)STATUS_CONTROL_C_EXIT : (i32)status;
}

static iz os_recv(Os *, u8 *buf, iz cap)
{
    u32 n = 0;
    if (!ReadFile(GetStdHandle((u32)-10), buf, chunk(cap), &n, 0)) {
        return 0;                   // ERROR_BROKEN_PIPE, at its end
    }
    return n;
}

static b32 os_send(Os *, Str s)
{
    uz h = GetStdHandle((u32)-11);
    for (iz off = 0; off < s.len;) {
        u32 n = 0;
        if (WriteFile(h, s.data+off, chunk(s.len-off), &n, 0)) {
            if (!n) {
                return 0;
            }
        } else if (GetLastError() != ERR_OPERATION_ABORTED) {
            return 0;               // but Ctrl-C's cancel, onctrl's, is
        }                           //   meant for the guest's I/O
        off += n;
    }
    return 1;
}

REALIGN static u32 __stdcall threadmain(void *arg)
{
    Os *os = (Os *)arg;
    while (os->threadfn(os->threadctx)) {}
    return 0;
}

static b32 os_thread(Os *os, b32 (*fn)(void *), void *ctx)
{
    os->threadfn  = fn;
    os->threadctx = ctx;
    uz h = CreateThread(0, 0, threadmain, os, 0, 0);
    if (h) {
        CloseHandle(h);
    }
    return !!h;
}

static void os_lock(Os *os)
{
    AcquireSRWLockExclusive(&os->lock);
}

static void os_unlock(Os *os)
{
    ReleaseSRWLockExclusive(&os->lock);
}

static void os_wait(Os *os)
{
    SleepConditionVariableSRW(&os->cond, &os->lock, (u32)-1, 0);
}

static void os_wake(Os *os)
{
    WakeAllConditionVariable(&os->cond);
}

ENTRY void mainCRTStartup()
{
    iz    cap = (iz)1 << 26;        // options, descriptors, listings
    byte *mem = os_alloc(cap);
    if (!mem) {
        os_oom();
    }
    Arena a  = {mem, mem+cap};
    Os   *os = alloc<Os>(&a);
    QueryPerformanceFrequency(&os->qpf);
    os->timer = CreateWaitableTimerExW(0, 0, TIMER_HIGH_RESOLUTION,
                                       TIMER_ALL_ACCESS);
    if (!os->timer) {               // before Windows 10 1803
        os->timer = CreateWaitableTimerExW(0, 0, 0, TIMER_ALL_ACCESS);
    }
    interruptevent = CreateEventW(0, 1, 0, 0);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(),
                    GetCurrentProcess(), &mainthread, 0, 0,
                    DUPLICATE_SAME_ACCESS);

    c16 *cmd = GetCommandLineW();
    iz   len = 0;
    for (; cmd[len]; len++) {}
    Args args = splitcmdline(&a, fromwide(&a, cmd, len));
    i64  r    = run(os, a, args.args, args.nargs);
    ExitProcess((u32)os_exitcode(r));
}

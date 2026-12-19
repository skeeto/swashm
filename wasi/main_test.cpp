// swashm-wasi's unit tests: the core on an in-memory platform
//
// $ c++ -std=c++20 -g3 -fsanitize=undefined -fsanitize-trap -o wasi-unit
//       wasi/main_test.cpp libswashm.a
//
// The platform is a small file system in memory that checks the core's
// side of the platform API as it goes, trapping on a violation: every
// handle the core passes is open, every name is a single component and
// never "." or "..", nothing outside the mounts is ever reached, and
// the core closes every handle it opens. The tests call the WASI
// functions directly, as a guest would, mostly on paths: escapes by
// "..", absolute paths and symlinks, loops, trailing slashes, read-only
// mounts and rights. fuzz_wasi.cpp includes this file with WASI_FUZZ
// defined, for the platform without the tests.
//
// This is free and unencumbered software released into the public domain.
#include "wasi.cpp"


// The in-memory platform

struct Inode;

struct Ent {                        // a directory entry
    Ent   *next;
    Str    name;
    Inode *node;
};

enum {
    FILEMAX = 1<<16,                // a file's largest size
    OPENMAX = 64,                   // handles open at once: EMFILE
};

struct Inode {
    Ent   *kids;                    // a directory's entries, in order
    Inode *parent;                  // a directory's, 0 at the top
    u8    *data;                    // a file's bytes, a symlink's target;
    iz     len;                     //   bytes past len are zero
    iz     cap;
    u64    ino;
    u64    nlink;
    u64    atim;
    u64    mtim;
    u64    ctim;
    u8     type;
    u8     outside;                 // beyond the mounts: never reached
    u8     removed;                 // a directory no longer linked
    u8     pipe;                    // a stream: no position, no seeking
};

struct Open {
    Inode *node;
    i64    pos;
    i32    flags;                   // OS_*
    b32    live;
};

struct OsDir {
    Ent **ents;                     // a snapshot of the entries
    iz    len;
    iz    next;
};

struct Os {
    Arena  arena;                   // the file system's own memory
    Inode *root;
    Inode *stdio[3];
    Open  *opens;
    i32    nopens;
    i32    live;                    // handles open, stdio aside
    u64    lastino;
    u64    clock;                   // monotonic ns
    u64    rng;
    Str    errout;                  // os_print's text
};

static Open *gethandle(Os *os, iz h)
{
    if (h<0 || h>=os->nopens || !os->opens[h].live) {
        __builtin_trap();           // a handle never opened, or closed
    }
    return os->opens + h;
}

static Inode *reach(Inode *n)
{
    if (n->outside) {
        __builtin_trap();           // an escape from the mounts
    }
    return n;
}

static void checkname(Str name)
{
    if (name==Str(".") || name==Str("..") || findbyte(name, '/')>=0 ||
        findbyte(name, 0)>=0) {
        __builtin_trap();           // not a single name
    }
}

static Str copystr(Arena *a, Str s)
{
    Str r  = {};
    r.data = alloc<u8>(a, s.len);
    r.len  = s.len;
    copybytes(r.data, s.data, s.len);
    return r;
}

static Inode *newnode(Os *os, u8 type, Inode *dir)
{
    Inode *n   = alloc<Inode>(&os->arena);
    n->type    = type;
    n->ino     = ++os->lastino;
    n->nlink   = 1;
    n->outside = dir ? dir->outside : 1;
    n->parent  = type==FT_DIR ? dir : 0;
    n->atim    = n->mtim = n->ctim = os->clock;
    return n;
}

static Ent *findent(Inode *dir, Str name)
{
    for (Ent *e = dir->kids; e; e = e->next) {
        if (e->name == name) return e;
    }
    return 0;
}

static void addent(Os *os, Inode *dir, Str name, Inode *n)
{
    Ent *e  = alloc<Ent>(&os->arena);
    e->name = copystr(&os->arena, name);
    e->node = n;
    Ent **p = &dir->kids;
    for (; *p; p = &(*p)->next) {}
    *p = e;
}

static void delent(Inode *dir, Ent *e)
{
    for (Ent **p = &dir->kids; *p; p = &(*p)->next) {
        if (*p == e) {
            *p = e->next;
            e->node->nlink--;
            return;
        }
    }
}

// The node of a handle that must be a directory, or 0.
static Inode *dirof(Os *os, iz h)
{
    Inode *d = reach(gethandle(os, h)->node);
    return d->type==FT_DIR ? d : 0;
}

static iz newopen(Os *os, Inode *n, i32 flags)
{
    i32 h = 0;
    for (; h<os->nopens && os->opens[h].live; h++) {}
    if (h == os->nopens) {
        os->nopens++;
    }
    Open *o  = os->opens + h;
    *o       = Open{};
    o->node  = n;
    o->flags = flags;
    o->live  = 1;
    os->live++;
    return h;
}

static Handle os_open(Os *os, Arena, iz dir, Str name, i32 flags)
{
    Handle r = {};
    Inode *d = dirof(os, dir);
    checkname(name);
    if (!d) {
        r.err = E_NOTDIR;
        return r;
    }
    Inode *n = d;
    if (name.len) {
        Ent *e = findent(d, name);
        if (e && flags&OS_CREAT && flags&OS_EXCL) {
            r.err = E_EXIST;
            return r;
        } else if (e) {
            n = reach(e->node);
        } else if (!(flags&OS_CREAT) || flags&OS_SEARCH || d->removed) {
            r.err = E_NOENT;
            return r;
        } else if (flags & OS_DIR) {
            r.err = E_INVAL;        // as Linux says for O_CREAT|O_DIRECTORY
            return r;
        } else {
            n = newnode(os, FT_REG, d);
            addent(os, d, name, n);
        }
    }
    if (n->type == FT_SYMLINK) {
        r.err = E_LOOP;
        return r;
    } else if (flags&(OS_DIR|OS_SEARCH) && n->type!=FT_DIR) {
        r.err = E_NOTDIR;
        return r;
    } else if (n->type==FT_DIR && flags&(OS_WRITE|OS_TRUNC)) {
        r.err = E_ISDIR;
        return r;
    } else if (os->live == OPENMAX) {
        r.err = E_MFILE;
        return r;
    }
    if (flags & OS_TRUNC) {
        n->len = 0;
    }
    r.h    = newopen(os, n, flags);
    r.type = n->type;
    return r;
}

static void os_close(Os *os, iz h)
{
    Open *o = gethandle(os, h);
    if (h < 3) {
        __builtin_trap();           // the core must keep the stdio
    }
    o->live = 0;
    os->live--;
}

// Make room for len bytes in a file, zero-filled. False if too large.
static b32 growfile(Os *os, Inode *f, i64 len)
{
    if (len > FILEMAX) {
        return 0;
    } else if (len > f->cap) {
        iz cap = f->cap ? f->cap : 64;
        for (; cap < len; cap *= 2) {}
        u8 *data = alloc<u8>(&os->arena, cap);
        copybytes(data, f->data, f->len);
        f->data = data;
        f->cap  = cap;
    }
    return 1;
}

static Count os_read(Os *os, Arena, iz h, Iov *v, i32 n, i64 off)
{
    Count  r = {};
    Open  *o = gethandle(os, h);
    Inode *f = reach(o->node);
    if (f->type == FT_DIR) {
        r.err = E_ISDIR;
        return r;
    } else if (!(o->flags & OS_READ)) {
        r.err = E_BADF;
        return r;
    }
    i64 pos = f->pipe || off<0 ? o->pos : off;
    for (i32 i = 0; i<n && pos<f->len; i++) {
        iz len = f->len-pos < v[i].len ? (iz)(f->len-pos) : v[i].len;
        copybytes(v[i].buf, f->data+pos, len);
        pos += len;
        r.n += len;
    }
    if (f->pipe || off<0) {
        o->pos = pos;
    }
    return r;
}

static Count os_write(Os *os, Arena, iz h, Iov *v, i32 n, i64 off)
{
    Count  r = {};
    Open  *o = gethandle(os, h);
    Inode *f = reach(o->node);
    if (f->type == FT_DIR) {
        r.err = E_ISDIR;
        return r;
    } else if (!(o->flags & OS_WRITE)) {
        r.err = E_BADF;
        return r;
    }
    i64 pos = f->pipe || off==-2 || (off==-1 && o->flags&OS_APPEND) ? f->len
            : off<0 ? o->pos : off;
    i64 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += v[i].len;
    }
    if (pos>FILEMAX || total>FILEMAX || !growfile(os, f, pos+total)) {
        r.err = E_FBIG;
        return r;
    }
    for (i32 i = 0; i < n; i++) {
        copybytes(f->data+pos, v[i].buf, v[i].len);
        pos += v[i].len;
    }
    f->len  = pos>f->len ? (iz)pos : f->len;   // at most FILEMAX
    f->mtim = os->clock;
    if (off < 0) {
        o->pos = pos;
    }
    r.n = total;
    return r;
}

static Count os_seek(Os *os, iz h, i64 off, i32 whence)
{
    Count  r = {};
    Open  *o = gethandle(os, h);
    Inode *f = reach(o->node);
    if (f->pipe) {
        r.err = E_SPIPE;
        return r;
    }
    i64 base = whence==WH_SET ? 0 : whence==WH_CUR ? o->pos : f->len;
    if (off<-2*FILEMAX || off>2*FILEMAX || base+off<0) {
        r.err = E_INVAL;
        return r;
    }
    r.n = o->pos = base + off;
    return r;
}

static i32 os_sync(Os *os, iz h, b32)
{
    gethandle(os, h);
    return 0;
}

static i32 os_truncate(Os *os, iz h, i64 size)
{
    Open  *o = gethandle(os, h);
    Inode *f = reach(o->node);
    if (f->type!=FT_REG || !(o->flags&OS_WRITE)) {
        return E_INVAL;
    } else if (!growfile(os, f, size)) {
        return E_FBIG;
    } else if (size < f->len) {
        __builtin_memset(f->data+size, 0, (uz)(f->len-size));
    }
    f->len = (iz)size;
    return 0;
}

static i32 os_setflags(Os *os, iz h, i32 flags)
{
    Open *o  = gethandle(os, h);
    o->flags = (o->flags & ~(OS_APPEND|OS_NONBLOCK)) | flags;
    return 0;
}

// The node named in a directory handle, or the handle's own for an
// empty name, with an errno.
struct Found {
    Inode *node;
    Ent   *ent;
    i32    err;
};

static Found lookup(Os *os, iz dir, Str name)
{
    Found r = {};
    checkname(name);
    if (!name.len) {
        r.node = reach(gethandle(os, dir)->node);
        return r;
    }
    Inode *d = dirof(os, dir);
    r.ent    = d ? findent(d, name) : 0;
    r.node   = r.ent ? reach(r.ent->node) : 0;
    r.err    = !d ? E_NOTDIR : !r.ent ? E_NOENT : 0;
    return r;
}

static Stat os_stat(Os *os, Arena, iz dir, Str name)
{
    Stat  r = {};
    Found f = lookup(os, dir, name);
    if (f.err) {
        r.err = f.err;
        return r;
    }
    Inode *n = f.node;
    r.dev   = 1;
    r.ino   = n->ino;
    r.nlink = n->nlink;
    r.size  = (u64)n->len;
    r.atim  = n->atim;
    r.mtim  = n->mtim;
    r.ctim  = n->ctim;
    r.type  = n->type;
    return r;
}

static i32 os_utimes(Os *os, Arena, iz dir, Str name, u64 atim, u64 mtim,
                     u32 fst)
{
    Found f = lookup(os, dir, name);
    if (f.err) {
        return f.err;
    }
    Inode *n = f.node;
    n->atim = fst&FST_ATIM_NOW ? os->clock : fst&FST_ATIM ? atim : n->atim;
    n->mtim = fst&FST_MTIM_NOW ? os->clock : fst&FST_MTIM ? mtim : n->mtim;
    return 0;
}

static Link os_readlink(Os *os, Arena *a, iz dir, Str name)
{
    Link  r = {};
    Found f = lookup(os, dir, name);
    if (f.err) {
        r.err = f.err;
    } else if (f.node->type != FT_SYMLINK) {
        r.err = E_INVAL;
    } else {
        r.target = copystr(a, {f.node->data, f.node->len});
    }
    return r;
}

static i32 os_mkdir(Os *os, Arena, iz dir, Str name)
{
    Found f = lookup(os, dir, name);
    if (f.err != E_NOENT) {
        return f.err ? f.err : E_EXIST;
    }
    Inode *d = dirof(os, dir);
    if (d->removed) {
        return E_NOENT;
    }
    addent(os, d, name, newnode(os, FT_DIR, d));
    return 0;
}

static i32 os_rmdir(Os *os, Arena, iz dir, Str name)
{
    Found f = lookup(os, dir, name);
    if (f.err) {
        return f.err;
    } else if (f.node->type != FT_DIR) {
        return E_NOTDIR;
    } else if (f.node->kids) {
        return E_NOTEMPTY;
    }
    delent(dirof(os, dir), f.ent);
    f.node->removed = 1;
    f.node->parent  = 0;
    return 0;
}

static i32 os_unlink(Os *os, Arena, iz dir, Str name)
{
    Found f = lookup(os, dir, name);
    if (f.err) {
        return f.err;
    } else if (f.node->type == FT_DIR) {
        return E_ISDIR;
    }
    delent(dirof(os, dir), f.ent);
    return 0;
}

static i32 os_rename(Os *os, Arena, iz dir, Str name, iz to, Str toname)
{
    Found s = lookup(os, dir, name);
    Found t = lookup(os, to, toname);
    if (s.err) {
        return s.err;
    } else if (t.err && t.err!=E_NOENT) {
        return t.err;
    }
    Inode *from = dirof(os, dir);
    Inode *into = dirof(os, to);
    if (s.node->type == FT_DIR) {
        for (Inode *p = into; p; p = p->parent) {
            if (p == s.node) {
                return E_INVAL;     // into itself
            }
        }
    }
    if (t.node == s.node) {
        return 0;
    } else if (t.node && s.node->type==FT_DIR) {
        if (t.node->type != FT_DIR) {
            return E_NOTDIR;
        } else if (t.node->kids) {
            return E_NOTEMPTY;
        }
    } else if (t.node && t.node->type==FT_DIR) {
        return E_ISDIR;
    } else if (into->removed) {
        return E_NOENT;
    }
    if (t.node) {
        delent(into, t.ent);
        t.node->removed = t.node->type==FT_DIR;
    }
    Inode *n = s.node;
    delent(from, s.ent);
    addent(os, into, toname, n);
    n->nlink++;
    n->parent = n->type==FT_DIR ? into : 0;
    return 0;
}

static i32 os_link(Os *os, Arena, iz dir, Str name, iz to, Str toname)
{
    Found s = lookup(os, dir, name);
    Found t = lookup(os, to, toname);
    if (s.err) {
        return s.err;
    } else if (s.node->type == FT_DIR) {
        return E_PERM;
    } else if (!t.err) {
        return E_EXIST;
    } else if (t.err != E_NOENT) {
        return t.err;
    }
    Inode *into = dirof(os, to);
    if (into->removed) {
        return E_NOENT;
    }
    addent(os, into, toname, s.node);
    s.node->nlink++;
    return 0;
}

static i32 os_symlink(Os *os, Arena, Str target, iz dir, Str name, b32)
{
    Found f = lookup(os, dir, name);
    if (f.err != E_NOENT) {
        return f.err ? f.err : E_EXIST;
    }
    Inode *d = dirof(os, dir);
    if (d->removed) {
        return E_NOENT;
    }
    Inode *n = newnode(os, FT_SYMLINK, d);
    Str    t = copystr(&os->arena, target);
    n->data  = t.data;
    n->len   = t.len;
    addent(os, d, name, n);
    return 0;
}

static Dir os_opendir(Os *os, iz h)
{
    Dir    r = {};
    Inode *d = dirof(os, h);
    if (!d) {
        r.err = E_NOTDIR;
        return r;
    }
    OsDir *s = alloc<OsDir>(&os->arena);
    for (Ent *e = d->kids; e; e = e->next) {
        s->len++;
    }
    s->ents = alloc<Ent *>(&os->arena, s->len);
    iz i = 0;
    for (Ent *e = d->kids; e; e = e->next) {
        s->ents[i++] = e;
    }
    os->live++;                     // a stream counts as a handle
    r.d = s;
    return r;
}

static Entry os_readdir(Os *, Arena *, OsDir *s)
{
    Entry r = {};
    if (s->next < s->len) {
        Ent *e = s->ents[s->next++];
        r.name = e->name;
        r.ino  = e->node->ino;
        r.type = e->node->type;
    }
    return r;
}

static void os_closedir(Os *os, OsDir *s)
{
    if (s->next < 0) {
        __builtin_trap();           // closed twice
    }
    s->next = -1;
    os->live--;
}

static Handle os_stdio(Os *os, i32 fd)
{
    Handle r = {};
    if (!os->stdio[fd]) {
        r.err = E_BADF;
        return r;
    }
    r.h    = fd;
    r.type = os->stdio[fd]->type;
    return r;
}

// The host's own paths, from the top, unchecked.
static Handle os_mount(Os *os, Arena, Str path)
{
    Handle r = {};
    Inode *n = os->root;
    while (path.len) {
        iz  i = findbyte(path, '/');
        Str c = i<0 ? path : takehead(path, i);
        path  = i<0 ? Str{} : cuthead(path, i+1);
        Ent *e = c.len ? findent(n, c) : 0;
        n = !c.len ? n : e ? e->node : 0;
        if (!n || n->type!=FT_DIR) {
            r.err = E_NOENT;
            return r;
        }
    }
    r.h    = newopen(os, n, OS_READ|OS_DIR);
    r.type = FT_DIR;
    return r;
}

// Advance the clock by ns, stopping at the largest i64, so that every
// deadline comes and no time overflows.
static void advance(Os *os, u64 ns)
{
    u64 max = (u64)-1 >> 1;
    os->clock += ns<max-os->clock ? ns : max-os->clock;
}

static i64 os_clock(Os *os, i32 id)
{
    advance(os, 1000);
    u64 epoch = 1700000000000000000;
    u64 max   = (u64)-1 >> 1;
    switch (id) {
    case CLK_REALTIME:
        return (i64)(os->clock<max-epoch ? os->clock+epoch : max);
    case CLK_MONOTONIC:
        return (i64)os->clock;
    }
    return (i64)os->clock / 2;
}

static i64 os_clockres(Os *, i32)
{
    return 1000;
}

static i32 os_random(Os *os, u8 *buf, iz len)
{
    for (iz i = 0; i < len; i++) {
        os->rng = os->rng*0x3243f6a8885a308d + 1;
        buf[i]  = (u8)(os->rng >> 56);
    }
    return 0;
}

// Everything is always ready, and a sleep passes at once.
static i32 os_poll(Os *os, Arena, Poll *p, i32 n, i64 timeout)
{
    for (i32 i = 0; i < n; i++) {
        gethandle(os, p[i].h);
        p[i].ready = 1;
    }
    if (!n) {
        advance(os, (u64)timeout);
    }
    return 0;
}

static void os_yield(Os *) {}

static Str *os_environ(Os *, Arena *a, i32 *n)
{
    static Str env[] = {"HOME=/home/guest", "LANG=C.UTF-8", "EMPTY="};
    Str *r = alloc<Str>(a, countof(env));
    for (iz i = 0; i < countof(env); i++) {
        r[i] = env[i];
    }
    *n = countof(env);
    return r;
}

static Str  os_readfile(Os *, Arena, Str) { return {}; }
static void os_free(byte *, iz) {}

// Big blocks for run(), never freed: testoptions resets the pool.
static byte pool[1<<25];
static iz   pooluse;

static byte *os_alloc(iz len)
{
    if (len > countof(pool)-pooluse) {
        return 0;
    }
    byte *r = pool + pooluse;
    pooluse += (len + 4095) & -4096;
    __builtin_memset(r, 0, (uz)len);
    return r;
}
static void os_oninterrupt(Os *, swashm_Exec *) {}
static void *os_memhook(void *, void *, iz, iz, iz) { return 0; }

static void os_print(Os *os, Str s)
{
    Str r = {};
    r.data = alloc<u8>(&os->arena, os->errout.len + s.len);
    r.len  = os->errout.len + s.len;
    copybytes(r.data, os->errout.data, os->errout.len);
    copybytes(r.data+os->errout.len, s.data, s.len);
    os->errout = r;
}

[[noreturn]] static void os_oom()
{
    __builtin_trap();
}


// Fixtures

// Create a node at a host path from the top, its parents included as
// directories, outside the mounts unless under one made by mkmount.
static Inode *mknode(Os *os, Str path, u8 type, Str data)
{
    Inode *d = os->root;
    for (;;) {
        iz  i    = findbyte(path, '/');
        Str c    = i<0 ? path : takehead(path, i);
        b32 last = i < 0;
        Ent *e   = findent(d, c);
        if (last) {
            if (e) return e->node;
            Inode *n = newnode(os, type, d);
            Str    t = copystr(&os->arena, data);
            n->data  = t.data;
            n->len   = t.len;
            n->cap   = t.len;
            addent(os, d, c, n);
            return n;
        }
        if (!e) {
            addent(os, d, c, newnode(os, FT_DIR, d));
            e = findent(d, c);
        }
        d    = e->node;
        path = cuthead(path, i+1);
    }
}

static Inode *mkmount(Os *os, Str path)
{
    Inode *n   = mknode(os, path, FT_DIR, {});
    n->outside = 0;
    return n;
}

struct Fixture {
    Os   *os;
    Wasi *w;
    Mem   m;                        // guest memory
};

enum {
    MEMLEN = 1<<16,
};

// The file system the tests and the fuzzer share, with arenas of cap
// bytes. Guest descriptors: 3 is /mount as "/", read-write; 4 is /ro as
// "/ro", read-only.
static Fixture *newfixture(Arena *a, u8 *mem, iz cap)
{
    Fixture *t = alloc<Fixture>(a);
    Os      *os = t->os = alloc<Os>(a);
    os->arena.beg = alloc<byte>(a, 4*cap);
    os->arena.end = os->arena.beg + 4*cap;
    os->opens     = alloc<Open>(&os->arena, OPENMAX+8);
    os->root      = newnode(os, FT_DIR, 0);
    os->rng       = 1;

    // The standard streams are handles 0-2, pipes
    for (i32 i = 0; i < 3; i++) {
        Inode *n = os->stdio[i] = newnode(os, FT_UNKNOWN, 0);
        n->pipe    = 1;
        n->outside = 0;
        newopen(os, n, i ? OS_WRITE : OS_READ);
    }
    os->live = 0;
    Str in = "stdin text\n";
    os->stdio[0]->data = in.data;
    os->stdio[0]->len  = in.len;

    mknode(os, "outside/secret", FT_REG, "secret");
    mkmount(os, "mount");
    mkmount(os, "ro");
    mknode(os, "mount/file", FT_REG, "hello");
    mknode(os, "mount/dir/sub/deep", FT_REG, "deep");
    mknode(os, "mount/dir/empty", FT_DIR, {});
    mknode(os, "mount/link", FT_SYMLINK, "file");
    mknode(os, "mount/dirlink", FT_SYMLINK, "dir");
    mknode(os, "mount/dir/uplink", FT_SYMLINK, "../file");
    mknode(os, "mount/escape", FT_SYMLINK, "../outside/secret");
    mknode(os, "mount/dir/escape", FT_SYMLINK, "../../outside");
    mknode(os, "mount/abs", FT_SYMLINK, "/outside/secret");
    mknode(os, "mount/loop", FT_SYMLINK, "loop");
    mknode(os, "mount/loopa", FT_SYMLINK, "loopb");
    mknode(os, "mount/loopb", FT_SYMLINK, "loopa");
    mknode(os, "mount/self", FT_SYMLINK, ".");
    mknode(os, "mount/dangling", FT_SYMLINK, "nothing");
    mknode(os, "mount/empty", FT_SYMLINK, "");
    mknode(os, "ro/file", FT_REG, "read only");
    mknode(os, "ro/dir/file", FT_REG, "read only");

    Options o = {};
    o.mounts  = alloc<Mount>(a, 2);
    o.nmounts = 2;
    o.mounts[0] = {"/mount", "/", 0};
    o.mounts[1] = {"/ro", "/ro", 1};
    o.args    = alloc<Str>(a, 2);
    o.args[0] = "prog.wasm";
    o.args[1] = "arg";
    o.nargs   = 2;
    Arena scratch = {};
    scratch.beg = alloc<byte>(a, cap);
    scratch.end = scratch.beg + cap;
    Arena perm = {};
    perm.beg = alloc<byte>(a, cap);
    perm.end = perm.beg + cap;
    Buf *err = newbuf(a, os, 256);
    t->w = newwasi(os, perm, &o, scratch, err);
    t->m = {mem, MEMLEN};
    if (!t->w) {
        __builtin_trap();
    }
    return t;
}

// Close every guest descriptor, then check that nothing else is open.
static void closeall(Fixture *t)
{
    Wasi *w = t->w;
    for (i32 fd = 0; fd < w->nfds; fd++) {
        if (w->fds[fd].open) {
            closefd(w, fd);
        }
    }
    if (t->os->live) {
        __builtin_trap();           // a leaked handle or stream
    }
}


#if !WASI_FUZZ
// The tests

#include <stdio.h>
#include <stdlib.h>

static i32 failures;

static void check(i64 got, i64 want, i32 line, char const *what)
{
    if (got != want) {
        fprintf(stderr, "main_test.cpp:%d: %s: got %lld, want %lld\n",
                line, what, (long long)got, (long long)want);
        failures++;
    }
}

// Each operand is evaluated once.
#define expect(got, want) check((i64)(got), (i64)(want), __LINE__, #got)

enum : u32 {
    OUT  = 0,                       // results
    PATH = 0x400,                   // a path argument
    PATH2 = 0x800,                  // a second one
    BUF  = 0x1000,                  // data
    IOV  = 0x3000,
};

static u32 putstr(Fixture *t, u32 at, Str s)
{
    copybytes(t->m.base+at, s.data, s.len);
    return (u32)s.len;
}

static i32 call(Fixture *t, Impl fn, u64 *args)
{
    i32 e = fn(t->w, t->m, t->w->scratch, args);
    if (e<0 || e>E_NOTCAPABLE) {
        __builtin_trap();
    }
    return e;
}

// path_open; the new descriptor in *fd.
static i32 wopen(Fixture *t, u32 dir, Str path, u32 lookup, u32 oflags,
                 u64 rights, u32 fdflags, u32 *fd)
{
    u32 len    = putstr(t, PATH, path);
    u64 args[] = {dir, lookup, PATH, len, oflags, rights, rights|R_FILE,
                  fdflags, OUT};
    st32(t->m.base+OUT, 0xffffffff);
    i32 e = call(t, pathopen, args);
    *fd = ld32(t->m.base+OUT);
    return e;
}

static i32 wclose(Fixture *t, u32 fd)
{
    u64 args[] = {fd};
    return call(t, fdclose, args);
}

// Open a path for reading and return the errno, closing it again.
static i32 tryopen(Fixture *t, u32 dir, Str path, u32 lookup)
{
    u32 fd;
    i32 e = wopen(t, dir, path, lookup, 0, R_FD_READ, 0, &fd);
    if (!e) {
        wclose(t, fd);
    }
    return e;
}

static i32 trydir(Fixture *t, u32 dir, Str path, u32 lookup)
{
    u32 fd;
    i32 e = wopen(t, dir, path, lookup, OF_DIRECTORY, R_FD_READDIR, 0, &fd);
    if (!e) {
        wclose(t, fd);
    }
    return e;
}

// The file type at a path, or 0x100 + errno.
static i32 ptype(Fixture *t, u32 dir, Str path, u32 lookup)
{
    u32 len    = putstr(t, PATH, path);
    u64 args[] = {dir, lookup, PATH, len, BUF};
    i32 e      = call(t, pathfilestatget, args);
    return e ? 0x100+e : t->m.base[BUF+16];
}

// Read a whole small file into BUF, returning it, or null data.
static Str readfile(Fixture *t, u32 dir, Str path)
{
    u32 fd;
    Str r = {};
    if (wopen(t, dir, path, LOOKUP_FOLLOW, 0, R_FD_READ, 0, &fd)) {
        return r;
    }
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, 256);
    u64 args[] = {fd, IOV, 1, OUT};
    if (!call(t, fdread, args)) {
        r = {t->m.base+BUF, (iz)ld32(t->m.base+OUT)};
    }
    wclose(t, fd);
    return r;
}

static i32 writefile(Fixture *t, u32 dir, Str path, Str data)
{
    u32 fd;
    i32 e = wopen(t, dir, path, 0, OF_CREAT|OF_TRUNC, R_FD_WRITE, 0, &fd);
    if (e) {
        return e;
    }
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, putstr(t, BUF, data));
    u64 args[] = {fd, IOV, 1, OUT};
    e = call(t, fdwrite, args);
    wclose(t, fd);
    return e;
}

static i32 simple(Fixture *t, Impl fn, u32 dir, Str path)
{
    u32 len    = putstr(t, PATH, path);
    u64 args[] = {dir, PATH, len};
    return call(t, fn, args);
}

static i32 twopath(Fixture *t, Impl fn, u32 dir, Str path, u32 to, Str dst)
{
    u32 len    = putstr(t, PATH, path);
    u32 len2   = putstr(t, PATH2, dst);
    u64 args[] = {dir, PATH, len, to, PATH2, len2};
    return call(t, fn, args);
}

static i32 plink(Fixture *t, u32 lookup, Str path, Str dst)
{
    u32 len    = putstr(t, PATH, path);
    u32 len2   = putstr(t, PATH2, dst);
    u64 args[] = {3, lookup, PATH, len, 3, PATH2, len2};
    return call(t, pathlink, args);
}

static i32 psymlink(Fixture *t, Str target, Str path)
{
    u32 len    = putstr(t, PATH, target);
    u32 len2   = putstr(t, PATH2, path);
    u64 args[] = {PATH, len, 3, PATH2, len2};
    return call(t, pathsymlink, args);
}

static void testescapes(Fixture *t)
{
    expect(tryopen(t, 3, "file", 0), 0);
    expect(tryopen(t, 3, "../outside/secret", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "dir/../../outside/secret", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "dir/sub/../../file", 0), 0);
    expect(tryopen(t, 3, "/outside/secret", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "/file", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "escape", LOOKUP_FOLLOW), E_NOTCAPABLE);
    expect(tryopen(t, 3, "escape", 0), E_LOOP);
    expect(tryopen(t, 3, "dir/escape/secret", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "abs", LOOKUP_FOLLOW), E_NOTCAPABLE);
    expect(tryopen(t, 3, "abs", 0), E_LOOP);
    expect(trydir(t, 3, "..", 0), E_NOTCAPABLE);
    expect(trydir(t, 3, ".", 0), 0);
    expect(trydir(t, 3, "dir/..", 0), 0);
    expect(trydir(t, 3, "self/self/self", LOOKUP_FOLLOW), 0);
    expect(trydir(t, 3, "self/..", 0), E_NOTCAPABLE);

    // From a subdirectory, ".." stops there, not at the mount
    u32 sub;
    expect(wopen(t, 3, "dir", 0, OF_DIRECTORY, R_DIR, 0, &sub), 0);
    expect(tryopen(t, sub, "uplink", LOOKUP_FOLLOW), E_NOTCAPABLE);
    expect(tryopen(t, sub, "../file", 0), E_NOTCAPABLE);
    expect(tryopen(t, sub, "sub/../sub/deep", 0), 0);

    // A directory renamed while open stays the base, wherever it is
    expect(twopath(t, pathrename, 3, "dir", 3, "dir/../moved"), 0);
    expect(tryopen(t, sub, "sub/deep", 0), 0);
    expect(tryopen(t, sub, "../moved/sub/deep", 0), E_NOTCAPABLE);
    expect(tryopen(t, 3, "moved/sub/deep", 0), 0);
    expect(twopath(t, pathrename, 3, "moved", 3, "dir"), 0);
    expect(wclose(t, sub), 0);

    // Nothing may be renamed or linked out of a mount either
    expect(twopath(t, pathrename, 3, "file", 3, "../stolen"), E_NOTCAPABLE);
    expect(twopath(t, pathrename, 3, "../outside", 3, "x"), E_NOTCAPABLE);
    expect(plink(t, 0, "file", "../stolen"), E_NOTCAPABLE);
    expect(plink(t, LOOKUP_FOLLOW, "escape", "x"), E_NOTCAPABLE);
    expect(psymlink(t, "/outside/secret", "x"), E_PERM);
    expect(ptype(t, 3, "x", 0), 0x100+E_NOENT);
    expect(simple(t, pathunlinkfile, 3, "../outside/secret"), E_NOTCAPABLE);
    expect(simple(t, pathremovedirectory, 3, ".."), E_NOTCAPABLE);
    expect(simple(t, pathcreatedirectory, 3, "../new"), E_NOTCAPABLE);
}

static void testsymlinks(Fixture *t)
{
    expect(readfile(t, 3, "link")==Str("hello"), 1);
    expect(readfile(t, 3, "dirlink/sub/deep")==Str("deep"), 1);
    expect(readfile(t, 3, "dirlink/uplink")==Str("hello"), 1);
    expect(readfile(t, 3, "self/self/link")==Str("hello"), 1);
    expect(ptype(t, 3, "dirlink", 0), FT_SYMLINK);
    expect(ptype(t, 3, "dirlink", LOOKUP_FOLLOW), FT_DIR);
    expect(ptype(t, 3, "dirlink/", 0), FT_DIR);
    expect(ptype(t, 3, "link/", 0), 0x100+E_NOTDIR);
    expect(ptype(t, 3, "loop", 0), FT_SYMLINK);
    expect(ptype(t, 3, "loop", LOOKUP_FOLLOW), 0x100+E_LOOP);
    expect(ptype(t, 3, "loopa/x", 0), 0x100+E_LOOP);
    expect(ptype(t, 3, "dangling", LOOKUP_FOLLOW), 0x100+E_NOENT);
    expect(ptype(t, 3, "empty", LOOKUP_FOLLOW), 0x100+E_NOENT);
    expect(tryopen(t, 3, "dangling", LOOKUP_FOLLOW), E_NOENT);

    // A chain of 40 symlinks resolves; 41 is a loop
    for (i32 i = 1; i <= 41; i++) {
        u8  name[8] = {'c', (u8)('0'+i/10), (u8)('0'+i%10)};
        u8  next[8] = {'c', (u8)('0'+(i-1)/10), (u8)('0'+(i-1)%10)};
        Str target  = i>1 ? Str{next, 3} : Str("file");
        expect(psymlink(t, target, {name, 3}), 0);
    }
    expect(readfile(t, 3, "c40")==Str("hello"), 1);
    expect(tryopen(t, 3, "c41", LOOKUP_FOLLOW), E_LOOP);

    // Creating through a dangling symlink makes its target, in the mount
    u32 fd;
    expect(wopen(t, 3, "dangling", LOOKUP_FOLLOW, OF_CREAT, R_FD_WRITE, 0,
                 &fd), 0);
    expect(wclose(t, fd), 0);
    expect(ptype(t, 3, "nothing", 0), FT_REG);
    expect(wopen(t, 3, "dangling", 0, OF_CREAT, R_FD_WRITE, 0, &fd), E_LOOP);
}

static void testpaths(Fixture *t)
{
    expect(tryopen(t, 3, "", 0), E_NOENT);
    expect(tryopen(t, 3, Str{(u8 *)"fi\0le", 5}, 0), E_INVAL);
    expect(tryopen(t, 3, Str{(u8 *)"fi\xffle", 5}, 0), E_ILSEQ);
    expect(tryopen(t, 3, Str{(u8 *)"\xed\xa0\x80", 3}, 0), E_NOENT);
    expect(tryopen(t, 3, "file/", 0), E_NOTDIR);
    expect(tryopen(t, 3, "file/.", 0), E_NOTDIR);
    expect(trydir(t, 3, "dir/", 0), 0);
    expect(trydir(t, 3, "dir//sub///", 0), 0);
    expect(trydir(t, 3, "./dir/./sub/.", 0), 0);
    expect(tryopen(t, 3, "nonesuch/file", 0), E_NOENT);
    expect(tryopen(t, 3, "file/nonesuch", 0), E_NOTDIR);
    expect(tryopen(t, 1, "file", 0), E_NOTDIR);
    expect(tryopen(t, 99, "file", 0), E_BADF);

    // Too long to walk, or too long at all
    static u8 deep[PATHMAX+2];
    for (iz i = 0; i < countof(deep); i += 2) {
        deep[i]   = '.';
        deep[i+1] = '/';
    }
    expect(tryopen(t, 3, {deep, PATHMAX}, 0), 0);
    expect(tryopen(t, 3, {deep, PATHMAX+2}, 0), E_NAMETOOLONG);

    // Trailing slashes and directories as the last name
    expect(simple(t, pathcreatedirectory, 3, "made/"), 0);
    expect(simple(t, pathcreatedirectory, 3, "made"), E_EXIST);
    expect(simple(t, pathcreatedirectory, 3, "."), E_EXIST);
    expect(simple(t, pathunlinkfile, 3, "made"), E_ISDIR);
    expect(simple(t, pathunlinkfile, 3, "made/"), E_ISDIR);
    expect(simple(t, pathunlinkfile, 3, "file/"), E_NOTDIR);
    expect(simple(t, pathunlinkfile, 3, "."), E_ISDIR);
    expect(simple(t, pathremovedirectory, 3, "file"), E_NOTDIR);
    expect(simple(t, pathremovedirectory, 3, "file/"), E_NOTDIR);
    expect(simple(t, pathremovedirectory, 3, "."), E_INVAL);
    expect(simple(t, pathremovedirectory, 3, "dir"), E_NOTEMPTY);
    expect(simple(t, pathremovedirectory, 3, "made/"), 0);
    expect(psymlink(t, "file", "new/"), E_NOENT);
    expect(psymlink(t, "file", "dir/"), E_EXIST);
    expect(psymlink(t, "", "new"), E_NOENT);
    expect(plink(t, 0, "file", "new/"), E_NOENT);
    expect(plink(t, 0, "dir", "new"), E_PERM);
    expect(plink(t, 0, "file", "file"), E_EXIST);
    expect(plink(t, 0, "file/", "new"), E_NOTDIR);
    expect(plink(t, 0, "dangling", "new"), 0);
    expect(ptype(t, 3, "new", 0), FT_SYMLINK);
    expect(simple(t, pathunlinkfile, 3, "new"), 0);
    expect(twopath(t, pathrename, 3, "file/", 3, "x"), E_NOTDIR);
    expect(twopath(t, pathrename, 3, "dir/empty/", 3, "x/"), 0);
    expect(twopath(t, pathrename, 3, "x", 3, "file/"), E_NOTDIR);
    expect(twopath(t, pathrename, 3, "x", 3, "dir"), E_NOTEMPTY);
    expect(twopath(t, pathrename, 3, "x", 3, "x/inside"), E_INVAL);
    expect(twopath(t, pathrename, 3, "file", 3, "x"), E_ISDIR);
    expect(twopath(t, pathrename, 3, ".", 3, "y"), E_INVAL);
    expect(twopath(t, pathrename, 3, "x", 3, "dir/empty"), 0);
}

static void testreadonly(Fixture *t)
{
    u32 fd;
    expect(readfile(t, 4, "file")==Str("read only"), 1);
    expect(writefile(t, 4, "file", "x"), E_ROFS);
    expect(writefile(t, 4, "new", "x"), E_ROFS);
    expect(wopen(t, 4, "file", 0, OF_CREAT|OF_EXCL, R_FD_READ, 0, &fd),
           E_EXIST);
    expect(wopen(t, 4, "dir", 0, 0, R_FD_WRITE, 0, &fd), E_ISDIR);
    expect(wopen(t, 4, "nonesuch", 0, 0, R_FD_WRITE, 0, &fd), E_NOENT);
    expect(simple(t, pathcreatedirectory, 4, "new"), E_ROFS);
    expect(simple(t, pathunlinkfile, 4, "file"), E_ROFS);
    expect(simple(t, pathremovedirectory, 4, "dir"), E_ROFS);
    expect(twopath(t, pathrename, 4, "file", 3, "x"), E_ROFS);
    expect(twopath(t, pathrename, 3, "file", 4, "x"), E_ROFS);
    expect(readfile(t, 4, "file")==Str("read only"), 1);

    // Opened for reading, then refusing writes on its own
    expect(wopen(t, 4, "file", 0, OF_CREAT, R_FD_READ|R_FD_WRITE, 0, &fd),
           E_ROFS);
    expect(wopen(t, 4, "file", 0, OF_CREAT, R_FD_READ, 0, &fd), 0);
    u64 size[] = {fd, 0};
    expect(call(t, fdfilestatsetsize, size), E_NOTCAPABLE);
    expect(wclose(t, fd), 0);
    u32 dir;
    expect(wopen(t, 4, "dir", 0, OF_DIRECTORY, R_DIR, 0, &dir), 0);
    expect(writefile(t, dir, "file", "x"), E_ROFS);
    expect(wclose(t, dir), 0);
}

static void testrights(Fixture *t)
{
    u32 fd;
    expect(writefile(t, 3, "file", "hello"), 0);
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &fd), 0);
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, 4);
    u64 rw[] = {fd, IOV, 1, OUT};
    expect(call(t, fdwrite, rw), E_NOTCAPABLE);
    expect(call(t, fdread, rw), 0);
    expect(ld32(t->m.base+OUT), 4);
    u64 widen[] = {fd, R_FD_READ|R_FD_WRITE, 0};
    expect(call(t, fdfdstatsetrights, widen), E_NOTCAPABLE);
    u64 narrow[] = {fd, 0, 0};
    expect(call(t, fdfdstatsetrights, narrow), 0);
    expect(call(t, fdread, rw), E_NOTCAPABLE);
    expect(wclose(t, fd), 0);

    // A directory's rights pass down, and only narrow
    u32 dir;
    expect(wopen(t, 3, "dir", 0, OF_DIRECTORY, R_PATH_OPEN|R_FD_READ, 0,
                 &dir), 0);
    u64 inherit[] = {dir, R_PATH_OPEN, R_FD_READ};
    expect(call(t, fdfdstatsetrights, inherit), 0);
    expect(wopen(t, dir, "sub/deep", 0, 0, R_FD_READ|R_FD_WRITE, 0, &fd), 0);
    u64 stat[] = {fd, OUT};
    expect(call(t, fdfdstatget, stat), 0);
    expect(ld64(t->m.base+OUT+8), R_FD_READ);
    expect(wclose(t, fd), 0);
    expect(simple(t, pathcreatedirectory, dir, "x"), E_NOTCAPABLE);
    expect(wclose(t, dir), 0);

    // Directories never read, write or seek as files
    expect(wopen(t, 3, "dir", 0, OF_DIRECTORY, R_DIR|R_FD_READ|R_FD_SEEK, 0,
                 &dir), 0);
    u64 dstat[] = {dir, OUT};
    expect(call(t, fdfdstatget, dstat), 0);
    expect(ld64(t->m.base+OUT+8), R_DIR);
    u64 drw[] = {dir, IOV, 1, OUT};
    expect(call(t, fdread, drw), E_NOTCAPABLE);
    u64 seek[] = {dir, 0, WH_CUR, OUT};
    expect(call(t, fdseek, seek), E_NOTCAPABLE);
    expect(wclose(t, dir), 0);
    expect(wopen(t, 3, "dir", 0, 0, R_FD_WRITE, 0, &dir), E_ISDIR);
    expect(wopen(t, 3, ".", 0, OF_TRUNC, R_FD_READ, 0, &dir), E_ISDIR);
}

static void testfds(Fixture *t)
{
    // Preopens report as such, others are EBADF, which ends the scan
    u64 pre[] = {3, OUT};
    expect(call(t, fdprestatget, pre), 0);
    expect(ld32(t->m.base+OUT+4), 1);
    u64 name[] = {4, BUF, 2};
    expect(call(t, fdprestatdirname, name), E_NAMETOOLONG);
    name[2] = 3;
    expect(call(t, fdprestatdirname, name), 0);
    expect(Str(t->m.base+BUF, 3)==Str("/ro"), 1);
    u64 notpre[] = {0, OUT};
    expect(call(t, fdprestatget, notpre), E_BADF);

    // The lowest free descriptor, renumbering, and closing preopens
    u32 a, b;
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &a), 0);
    expect(a, 5);
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &b), 0);
    expect(b, 6);
    expect(wclose(t, a), 0);
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &a), 0);
    expect(a, 5);
    u64 renum[] = {b, a};
    expect(call(t, fdrenumber, renum), 0);
    expect(wclose(t, 6), E_BADF);
    renum[0] = 7;
    expect(call(t, fdrenumber, renum), E_BADF);
    renum[0] = renum[1] = 5;
    expect(call(t, fdrenumber, renum), 0);
    expect(wclose(t, 4), 0);
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &b), 0);
    expect(b, 4);
    expect(wclose(t, 1), 0);
    expect(wclose(t, 1), E_BADF);

    // Sockets: none exist
    u64 sock[] = {3, 0};
    expect(call(t, sockany, sock), E_NOTSOCK);
    sock[0] = 99;
    expect(call(t, sockany, sock), E_BADF);
}

static void testreaddir(Fixture *t)
{
    u32 dir;
    expect(simple(t, pathcreatedirectory, 3, "many"), 0);
    expect(wopen(t, 3, "many", 0, OF_DIRECTORY, R_DIR, 0, &dir), 0);
    i32 n = 1000;
    for (i32 i = 0; i < n; i++) {
        u8 name[8] = {'f', (u8)('0'+i/100), (u8)('0'+i/10%10),
                      (u8)('0'+i%10)};
        u32 fd;
        expect(wopen(t, dir, {name, 4}, 0, OF_CREAT, 0, 0, &fd), 0);
        expect(wclose(t, fd), 0);
    }

    // Read it all through small buffers, entries split across calls
    static u8 seen[1000];
    i32 count  = 0;
    u64 cookie = 0;
    for (i32 calls = 0;; calls++) {
        if (calls == 10000) {
            expect(calls, 0);
            break;
        }
        u32 len    = 50;
        u64 args[] = {dir, BUF, len, cookie, OUT};
        expect(call(t, fdreaddir, args), 0);
        u32 used = ld32(t->m.base+OUT);
        if (used < 24) {
            expect(used, 0);
            break;
        }
        u8 *d   = t->m.base + BUF;
        u32 nl  = ld32(d+16);
        if (used < 24+nl) {
            // Truncated: read it again from its cookie with more room
            u64 again[] = {dir, BUF, 24+nl, cookie, OUT};
            expect(call(t, fdreaddir, again), 0);
        }
        cookie = ld64(d);
        if (nl==4 && d[24]=='f') {
            i32 i = (d[25]-'0')*100 + (d[26]-'0')*10 + (d[27]-'0');
            expect(seen[i], 0);
            seen[i] = 1;
            count++;
        }
    }
    expect(count, n);

    // From the start again it sees changes
    expect(simple(t, pathunlinkfile, dir, "f000"), 0);
    u64 args[] = {dir, BUF, 1<<14, 0, OUT};
    expect(call(t, fdreaddir, args), 0);
    expect(ld32(t->m.base+OUT), 1<<14);
    expect(wclose(t, dir), 0);
}

static void testmisc(Fixture *t)
{
    u64 sizes[] = {OUT, OUT+4};
    expect(call(t, argssizesget, sizes), 0);
    expect(ld32(t->m.base+OUT), 2);
    expect(ld32(t->m.base+OUT+4), 14);
    u64 args[] = {OUT, BUF};
    expect(call(t, argsget, args), 0);
    expect(ld32(t->m.base+OUT+4), BUF+10);
    expect(Str(t->m.base+BUF, 13)==Str("prog.wasm\0arg"), 1);
    u64 bad[] = {MEMLEN-4, BUF};
    expect(call(t, argsget, bad), E_FAULT);
    u64 env[] = {OUT, OUT+4};
    expect(call(t, environsizesget, env), 0);
    expect(ld32(t->m.base+OUT), 0);

    // Guest pointers stay in range, even when they wrap
    st32(t->m.base+IOV+0, MEMLEN-2);
    st32(t->m.base+IOV+4, 4);
    u64 rw[] = {1, IOV, 1, OUT};
    expect(call(t, fdwrite, rw), E_FAULT);
    st32(t->m.base+IOV+0, 0xfffffff0);
    st32(t->m.base+IOV+4, 0x20);
    expect(call(t, fdwrite, rw), E_FAULT);
    u64 iovs[] = {1, 0xfffffffc, 2, OUT};
    expect(call(t, fdwrite, iovs), E_FAULT);
    u64 path[] = {3, 0, MEMLEN-1, 2, 0, 0, 0, 0, OUT};
    expect(call(t, pathopen, path), E_FAULT);
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, putstr(t, BUF, "out"));
    rw[3] = MEMLEN - 3;
    expect(call(t, fdwrite, rw), E_FAULT);
    rw[3] = OUT;
    expect(call(t, fdwrite, rw), 0);
    expect(t->os->stdio[1]->len, 3);

    // poll_oneoff: a relative sleep passes; an unknown clock is an event
    u8 *s = t->m.base + BUF;
    __builtin_memset(s, 0, 96);
    st64(s+0, 7);
    s[8] = EVT_CLOCK;
    st32(s+16, CLK_MONOTONIC);
    st64(s+24, 1000000);
    st64(s+48, 8);
    s[56] = EVT_CLOCK;
    st32(s+64, CLK_PROCESS);
    u64 poll[] = {BUF, BUF+0x200, 1, OUT};
    expect(call(t, polloneoff, poll), 0);
    expect(ld32(t->m.base+OUT), 1);
    expect(ld64(t->m.base+BUF+0x200), 7);
    poll[2] = 2;
    expect(call(t, polloneoff, poll), 0);
    expect(ld32(t->m.base+OUT), 1);
    expect(ld64(t->m.base+BUF+0x200), 8);
    expect(ld16(t->m.base+BUF+0x208), E_INVAL);
    poll[2] = 0;
    expect(call(t, polloneoff, poll), E_INVAL);

    u64 code[] = {42};
    expect(call(t, procexit, code), 0);
    expect(t->w->exited, 1);
    expect(t->w->exitcode, 42);
}

// run() with these arguments: its status, its diagnostics in errout.
static i64 runargs(Fixture *t, Arena a, Str *argv, i32 argc)
{
    // On failure run() leaves to the process exit what it opened: close
    // those handles here, all of them past the fixture's own
    Os  *os     = t->os;
    i32  nopens = os->nopens;
    b32 *was    = alloc<b32>(&a, OPENMAX+8);
    for (i32 h = 0; h < nopens; h++) {
        was[h] = os->opens[h].live;
    }
    pooluse    = 0;
    os->errout = {};
    i64 r = run(os, a, argv, argc);
    for (i32 h = 3; h < os->nopens; h++) {
        if (os->opens[h].live && (h>=nopens || !was[h])) {
            os_close(os, h);
        }
    }
    return r;
}

static b32 startswith(Str s, Str prefix)
{
    return s.len>=prefix.len && takehead(s, prefix.len)==prefix;
}

static void testoptions(Fixture *t)
{
    Arena a = t->w->scratch;        // run() makes a state of its own
    Os   *os = t->os;
    struct {
        Str  argv[6];
        i32  argc;
        i64  status;
        Str  err;
    } cases[] = {
        {{"swashm-wasi"}, 1, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-h"}, 2, 0, "usage:"},
        {{"swashm-wasi", "--"}, 2, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-f", "-1", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-R", "0", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-s", "7", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-p", "x", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-e", "=x", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-d", "::/", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-d", "/mount::", "x.wasm"}, 4, STATUS_FAIL,
         "usage:"},
        {{"swashm-wasi", "-x", "1", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-d"}, 2, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-d", "/nonesuch", "x.wasm"}, 4, STATUS_FAIL,
         "swashm-wasi: cannot mount /nonesuch\n"},
        {{"swashm-wasi", "-d", "/mount/file", "x.wasm"}, 4, STATUS_FAIL,
         "swashm-wasi: cannot mount /mount/file\n"},
        {{"swashm-wasi", "-r", "/ro", "x.wasm"}, 4, STATUS_FAIL,
         "swashm-wasi: cannot read x.wasm\n"},
        {{"swashm-wasi", "--", "-x.wasm"}, 3, STATUS_FAIL,
         "swashm-wasi: cannot read -x.wasm\n"},
        {{"swashm-wasi", "-f", "0x7fffffffffffffff", "-E", "x.wasm", "-d"},
         6, STATUS_FAIL, "swashm-wasi: cannot read x.wasm\n"},
    };
    for (iz i = 0; i < countof(cases); i++) {
        i64 status = runargs(t, a, cases[i].argv, cases[i].argc);
        expect(status, cases[i].status);
        expect(startswith(os->errout, cases[i].err), 1);
    }

    // The environment: -E, then each -e in order, replacing by name
    Options o = {};
    Str envs[] = {"LANG", "X=1", "HOME=/", "X=2", "NONESUCH"};
    o.envs   = envs;
    o.nenvs  = countof(envs);
    i32  n   = 0;
    Str *env = buildenv(os, &a, &o, &n);
    expect(n, 3);
    expect(env[0]==Str("LANG=C.UTF-8"), 1);
    expect(env[1]==Str("X=2"), 1);
    expect(env[2]==Str("HOME=/"), 1);
    o.allenv = 1;
    env = buildenv(os, &a, &o, &n);
    expect(n, 4);
    expect(env[0]==Str("HOME=/"), 1);
    expect(env[2]==Str("EMPTY="), 1);
    expect(env[3]==Str("X=2"), 1);
}

int main()
{
    static byte heap[1<<26];
    static u8   mem[MEMLEN];
    struct {
        char const *name;
        void      (*fn)(Fixture *);
    } tests[] = {
        {"escapes",  testescapes},
        {"symlinks", testsymlinks},
        {"paths",    testpaths},
        {"readonly", testreadonly},
        {"rights",   testrights},
        {"fds",      testfds},
        {"readdir",  testreaddir},
        {"misc",     testmisc},
        {"options",  testoptions},
    };
    for (iz i = 0; i < countof(tests); i++) {
        Arena    a = {heap, heap + countof(heap)};
        Fixture *t = newfixture(&a, mem, (iz)1<<22);
        __builtin_memset(mem, 0, sizeof(mem));
        i32 before = failures;
        tests[i].fn(t);
        closeall(t);
        fprintf(stderr, "%-10s %s\n", tests[i].name,
                failures==before ? "ok" : "FAIL");
    }
    return failures ? 1 : 0;
}
#endif

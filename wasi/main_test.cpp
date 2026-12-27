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
#include "../swashm.h"

// The adapter's calls of this come here, to count them
static int nstackviews;

static swashm_Size countstack(swashm_Exec *x, swashm_Size frame,
                              swashm_Val *vals, swashm_Size cap,
                              swashm_Arena scratch)
{
    nstackviews++;
    return swashm_debugstack(x, frame, vals, cap, scratch);
}

#define swashm_debugstack countstack
#include "wasi.cpp"
#undef swashm_debugstack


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
    b32    ended;                   // a standard stream, let go of
};

struct OsDir {
    Ent **ents;                     // a snapshot of the entries
    iz    len;
    iz    next;
    u8   *name;                     // the last one read: the next call
};                                  //   writes over it

struct Os {
    Arena  arena;                   // the file system's own memory
    Inode *root;
    Inode *stdio[3];
    Open  *opens;
    i32    nopens;
    i32    live;                    // handles open, stdio aside,
    i32    streams;                 //   and of those, directory streams
    u64    lastino;
    u64    clock;                   // monotonic ns
    u64    readyat;                 // when polled handles get ready
    u64    rng;
    Str    errout;                  // os_print's text
    iz     readfail;                // os_readdir fails after so many
                                    //   entries, if not 0
    i32    syncerr;                 // os_sync's result, but for a pipe
    i32    nsyncs;                  // calls of it, and whether the last was
    b32    dataonly;                //   for the data alone
    i32    nasked;                  // calls of os_stat and os_seek
    i32    npolls;                  // calls of os_poll
    i64    wrote;                   // what os_write and os_truncate did, in
                                    //   fuel: a unit per iovec and per 32
                                    //   bytes, with those left out

    // --dap: input in chunks of inchunk bytes (0: all at once), output
    // captured, and the input "thread" run by os_wait on the caller's
    Str    input;
    iz     inpos;
    iz     inchunk;
    u8    *output;
    iz     outlen;
    iz     outcap;
    b32    sendfail;                // os_send fails
    i32    failafter;               //   or does after so many sends
    i32    nsends;
    b32    midrun;                  // the input thread also runs a step
                                    //   at each send, as the program runs
    b32    nothread;                // os_thread fails
    b32  (*threadfn)(void *);
    void  *threadctx;
    b32    threaddone;              // threadfn returned 0
    b32    inthread;
    b32    locked;
};

static Open *gethandle(Os *os, iz h)
{
    if (h<0 || h>=os->nopens || !os->opens[h].live || os->opens[h].ended) {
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
    if (flags&OS_CREAT && flags&OS_DIR) {
        __builtin_trap();           // on some systems it makes a file
    } else if (!d) {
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
        __builtin_trap();           // os_endstdio's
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
    b32 append = o->flags & OS_APPEND;
    if (append && off>=0 && f->type==FT_REG && !f->pipe) {
        __builtin_trap();           // systems differ on where that goes
    } else if (off==-3 && (!append || f->type!=FT_REG)) {
        __builtin_trap();           // a device may well mind its offset
    }
    i64 pos   = f->pipe || off<-1 || append ? f->len
              : off<0 ? o->pos : off;
    i64 total = 0;
    for (i32 i = 0; i < n; i++) {
        total += v[i].len;
    }
    if (pos>FILEMAX || total>FILEMAX || !growfile(os, f, pos+total)) {
        r.err = E_FBIG;
        return r;
    }
    os->wrote += n + (pos>f->len ? pos-f->len : 0)/32 + total/32;
    for (i32 i = 0; i < n; i++) {
        copybytes(f->data+pos, v[i].buf, v[i].len);
        pos += v[i].len;
    }
    f->len  = pos>f->len ? (iz)pos : f->len;   // at most FILEMAX
    f->mtim = os->clock;
    if (off==-1 || off==-2) {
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
    os->nasked++;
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

static i32 os_sync(Os *os, iz h, b32 dataonly)
{
    os->nsyncs++;
    os->dataonly = dataonly;
    return gethandle(os, h)->node->pipe ? E_INVAL : os->syncerr;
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
    } else {
        os->wrote += (size - f->len)/32;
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
    os->nasked++;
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
    if (!d || os->live==OPENMAX) {
        r.err = d ? E_MFILE : E_NOTDIR;
        return r;
    }
    OsDir *s    = alloc<OsDir>(&os->arena);
    iz     room = 0;
    for (Ent *e = d->kids; e; e = e->next) {
        s->len++;
        room = e->name.len>room ? e->name.len : room;
    }
    s->ents = alloc<Ent *>(&os->arena, s->len);
    s->name = alloc<u8>(&os->arena, room);
    iz i = 0;
    for (Ent *e = d->kids; e; e = e->next) {
        s->ents[i++] = e;
    }
    os->live++;                     // a stream counts as a handle
    os->streams++;
    r.d = s;
    return r;
}

static Entry os_readdir(Os *os, OsDir *s)
{
    Entry r = {};
    if (os->readfail && s->next>=os->readfail) {
        r.err = E_IO;
    } else if (s->next < s->len) {
        Ent *e = s->ents[s->next++];
        r.name = {s->name, e->name.len};
        copybytes(s->name, e->name.data, e->name.len);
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
    os->streams--;
}

static Handle os_stdio(Os *os, i32 fd)
{
    Handle r = {};
    if (!os->stdio[fd]) {
        r.err = E_BADF;
        return r;
    }
    os->opens[fd].ended = 0;        // a new program has its own
    r.h      = fd;
    r.type   = os->stdio[fd]->type;
    r.append = !!(gethandle(os, fd)->flags & OS_APPEND);
    return r;
}

static void os_endstdio(Os *os, iz h)
{
    if (h > 2) {
        __builtin_trap();
    }
    gethandle(os, h)->ended = 1;    // it stays live, so h isn't reused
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

// Every handle is ready from os->readyat on, which is always unless a test
// sets it, and a wait passes at once.
static i32 os_poll(Os *os, Arena, Poll *p, i32 n, i64 timeout)
{
    u64 left  = os->readyat>os->clock ? os->readyat-os->clock : 0;
    b32 ready = n && (timeout<0 || left<=(u64)timeout);
    for (i32 i = 0; i < n; i++) {
        gethandle(os, p[i].h);
        p[i].ready = (u8)ready;
    }
    if (!n && timeout<0) {
        __builtin_trap();           // a wait for nothing
    }
    advance(os, ready ? left : (u64)timeout);
    os->npolls++;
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

// A regular file of the in-memory file system by host path, mounts or
// not, copied as the real layers copy it.
static Str os_readfile(Os *os, Arena, Str path)
{
    Inode *d = os->root;
    while (path.len && path[0]=='/') {
        path = cuthead(path, 1);
    }
    for (;;) {
        iz   i = findbyte(path, '/');
        Ent *e = findent(d, i<0 ? path : takehead(path, i));
        if (!e) {
            return {};
        } else if (i < 0) {
            if (e->node->type != FT_REG) {
                return {};
            }
            Str r  = {};
            r.data = (u8 *)os_alloc(e->node->len + 1);
            r.len  = r.data ? e->node->len : 0;
            copybytes(r.data, e->node->data, r.len);
            return r;
        }
        d    = e->node;
        path = cuthead(path, i+1);
    }
}

#if defined(__SANITIZE_ADDRESS__)
#  define TEST_ASAN 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define TEST_ASAN 1
#  endif
#endif
#ifdef TEST_ASAN
extern "C" void __asan_poison_memory_region(void const volatile *, uz);
extern "C" void __asan_unpoison_memory_region(void const volatile *, uz);
#endif

// Big blocks for run(), not reused before runargs resets the pool. Under
// ASan the rest of a block's last page is poisoned. The pool may still
// hold what the last run's store poisoned, its abandoned lists, so a
// block is unpoisoned first.
static byte pool[1<<27];
static iz   pooluse;
static i32  allocs;                 // os_alloc's calls in this run, and
static i32  allocfail;              //   the one that fails, if not 0

static byte *os_alloc(iz len)
{
    if (++allocs==allocfail || len>countof(pool)-pooluse) {
        return 0;
    }
    byte *r   = pool + pooluse;
    iz    cap = (len + 4095) & -4096;
    pooluse  += cap;
    #ifdef TEST_ASAN
    __asan_unpoison_memory_region(r, (uz)len);
    __asan_poison_memory_region(r+len, (uz)(cap-len));
    #endif
    __builtin_memset(r, 0, (uz)len);
    return r;
}

// A freed block is junk, or poisoned.
static void os_free(byte *p, iz len)
{
    #ifdef TEST_ASAN
    __asan_poison_memory_region(p, (uz)len);
    #else
    __builtin_memset(p, 0xa5, (uz)len);
    #endif
}

static void os_oninterrupt(Os *, swashm_Exec *) {}
// Linear memory from the pool, its max reserved, up to 4 MiB.
static void *os_memhook(void *, void *ptr, iz, iz size, iz max)
{
    iz cap = max<((iz)1<<22) ? max : (iz)1<<22;
    if (size > cap) {
        return 0;
    } else if (!ptr) {
        return os_alloc(cap ? cap : 1);
    }
    return size ? ptr : 0;
}

static i32 os_exitcode(i64 status)
{
    return status==STATUS_TRAP      ? 134 :
           status==STATUS_INTERRUPT ? 130 : (i32)status;
}

static iz os_recv(Os *os, u8 *buf, iz cap)
{
    if (!os->inthread) {
        __builtin_trap();           // only the input thread reads
    }
    iz n = os->input.len - os->inpos;
    n    = os->inchunk && os->inchunk<n ? os->inchunk : n;
    n    = n<cap ? n : cap;
    copybytes(buf, os->input.data+os->inpos, n);
    os->inpos += n;
    return n;
}

static b32 os_send(Os *os, Str s)
{
    if (os->inthread) {
        __builtin_trap();           // only the program's thread writes
    } else if (os->sendfail || (os->failafter && os->nsends>=os->failafter)) {
        return 0;
    }
    os->nsends++;
    if (os->midrun && os->threadfn && !os->threaddone && !os->locked) {
        os->inthread   = 1;         // input arriving meanwhile
        os->threaddone = !os->threadfn(os->threadctx);
        os->inthread   = 0;
    }
    if (s.len > os->outcap-os->outlen) {
        iz cap = os->outcap ? os->outcap : 1<<12;
        while (s.len > cap-os->outlen) {
            cap *= 2;
        }
        if (!fits<u8>(&os->arena, cap+(1<<16))) {   // room for errout
            os->sendfail = 1;       // more than the test can hold: from
            return 0;               //   here on, a client gone
        }
        u8 *out = alloc<u8>(&os->arena, cap);
        copybytes(out, os->output, os->outlen);
        os->output = out;
        os->outcap = cap;
    }
    copybytes(os->output+os->outlen, s.data, s.len);
    os->outlen += s.len;
    return 1;
}

static b32 os_thread(Os *os, b32 (*fn)(void *), void *ctx)
{
    if (os->threadfn) {
        __builtin_trap();           // one thread
    }
    os->threadfn  = fn;
    os->threadctx = ctx;
    return !os->nothread;
}

static void os_lock(Os *os)
{
    if (os->locked) {
        __builtin_trap();           // not recursive
    }
    os->locked = 1;
}

static void os_unlock(Os *os)
{
    if (!os->locked) {
        __builtin_trap();
    }
    os->locked = 0;
}

// Waiting, the program's thread lets the input thread run a step. The
// input thread itself never waits here: that would be a full mailbox,
// which the tests' inputs never fill.
static void os_wait(Os *os)
{
    if (!os->locked || os->inthread || os->threaddone) {
        __builtin_trap();           // unlocked, or a wait forever
    }
    os->locked   = 0;
    os->inthread = 1;
    os->threaddone = !os->threadfn(os->threadctx);
    os->inthread = 0;
    if (os->locked) {
        __builtin_trap();           // a step left it locked
    }
    os->locked = 1;
}

static void os_wake(Os *os)
{
    if (!os->locked) {
        __builtin_trap();           // a wake outside the lock
    }
}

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

// An arena of cap zeroed bytes from a. Not by alloc, whose loop over them
// is most of a session's time in fuzz_dap, where it is instrumented.
static Arena newarena(Arena *a, iz cap)
{
    assert(fits<byte>(a, cap));
    Arena r = {a->beg, a->beg+cap};
    a->beg += cap;
    __builtin_memset(r.beg, 0, (uz)cap);
    return r;
}

// The file system the tests and the fuzzer share, with arenas of cap
// bytes. Guest descriptors: 3 is /mount as "/", read-write; 4 is /ro as
// "/ro", read-only.
static Fixture *newfixture(Arena *a, u8 *mem, iz cap)
{
    Fixture *t = alloc<Fixture>(a);
    Os      *os = t->os = alloc<Os>(a);
    os->arena     = newarena(a, 4*cap);
    os->opens     = alloc<Open>(&os->arena, OPENMAX+8);
    os->root      = newnode(os, FT_DIR, 0);
    os->rng       = 1;

    // The standard streams are handles 0-2, pipes, the last opened to
    // append
    for (i32 i = 0; i < 3; i++) {
        Inode *n = os->stdio[i] = newnode(os, FT_UNKNOWN, 0);
        n->pipe    = 1;
        n->outside = 0;
        newopen(os, n, i==0 ? OS_READ : i==1 ? OS_WRITE : OS_WRITE|OS_APPEND);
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
    Arena scratch = newarena(a, cap);
    Arena perm    = newarena(a, cap);
    Buf *err = newbuf(a, os, 256);
    t->w = newwasi(os, perm, &o, scratch, err, {});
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


// Start over with o's mounts. (fuzz_dap has no use for this, nor for the
// next two.)
[[maybe_unused]] static void restart(Fixture *t, Options *o)
{
    closeall(t);
    t->w->nfds    = 0;
    t->w->lowfree = 0;
    if (!openfds(t->w, o, t->w->scratch, 0)) {
        __builtin_trap();
    }
}

// The same with a directory, a file and another opened to append for
// standard streams. What the directory holds is outside, as the streams
// are no mounts.
[[maybe_unused]] static void filestreams(Fixture *t, Options *o)
{
    Os    *os      = t->os;
    Inode *nodes[] = {
        mknode(os, "given", FT_DIR, {}),
        mknode(os, "out", FT_REG, "written"),
        mknode(os, "log", FT_REG, "logged\n"),
    };
    i32 flags[] = {OS_READ, OS_READ|OS_WRITE, OS_WRITE|OS_APPEND};
    mknode(os, "given/file", FT_REG, "");
    mknode(os, "given/dir", FT_DIR, {});

    for (i32 i = 0; i < 3; i++) {
        nodes[i]->outside  = 0;
        os->stdio[i]       = nodes[i];
        os->opens[i].node  = nodes[i];
        os->opens[i].pos   = 0;
        os->opens[i].flags = flags[i];
    }
    restart(t, o);
}


enum : i64 {
    MS = 1000000,
};

// A Stdio like that of a program with a console of its own: text is typed
// there at one time, and what the guest writes is read at another. A wait
// passes at once, as os_poll's do.
struct Term {
    Os  *os;
    Str  in;                        // typed, not yet read. Empty: the end
    u64  typedat;                   // when, on os->clock
    u64  readat;                    // when a stream that is full is read
    i32  err;                       // what stdin fails with, if not 0
    i32  calls;                     // of termio
    i32  stops;                     // how many waits to stop
    i32  waits;                     // how many there were, ready or not,
    i64  timeout;                   //   and the last one's
    u8   out[3][64];
    iz   len[3];
};

[[maybe_unused]] static Count termio(void *ctx, i32 stream, Iov *v, i32 n,
                                     i64 timeout)
{
    Term *term = (Term *)ctx;
    Os   *os   = term->os;
    Count c    = {};
    b32   full = stream>0 && term->len[stream]==countof(term->out[0]);
    assert(stream<0 ? !n && timeout>=0 : !stream || n);
    term->calls++;
    if (!stream && term->err) {
        c.err = term->err;
        return c;
    }
    if (stream<=0 || full) {
        u64 when = stream<0 ? (u64)-1 : full ? term->readat : term->typedat;
        u64 left = when>os->clock ? when-os->clock : 0;
        term->waits++;
        term->timeout = timeout;
        if (term->stops) {
            term->stops--;
            c.err = E_INTR;
            return c;
        } else if (timeout>=0 && left>(u64)timeout) {
            advance(os, (u64)timeout);
            c.err = E_AGAIN;
            return c;
        }
        advance(os, left);
    }
    if (full) {
        term->len[stream] = 0;
    }
    for (i32 i = 0; i < n; i++) {
        iz *used = term->len + stream;
        iz  have = stream ? countof(term->out[0])-*used : term->in.len;
        iz  len  = v[i].len<have ? v[i].len : have;
        if (stream) {
            copybytes(term->out[stream]+*used, v[i].buf, len);
            *used += len;
        } else {
            copybytes(v[i].buf, term->in.data, len);
            term->in = cuthead(term->in, len);
        }
        c.n += len;
    }
    return c;
}


// run() with these arguments: its status, its diagnostics in errout.
static i64 runargs(Fixture *t, Arena a, Str *argv, i32 argc)
{
    // On failure run() leaves to the process exit what it opened: close
    // those handles here, all of them past the fixture's own, and count
    // the directory streams as closed
    Os  *os      = t->os;
    i32  nopens  = os->nopens;
    i32  streams = os->streams;
    b32 *was     = alloc<b32>(&a, OPENMAX+8);
    for (i32 h = 0; h < nopens; h++) {
        was[h] = os->opens[h].live;
    }
    pooluse    = 0;
    allocs     = 0;
    os->errout = {};
    i64 r = run(os, a, argv, argc);
    for (i32 h = 0; h < 3; h++) {
        os->opens[h].ended = 0;     // the fixture's own weren't
    }
    for (i32 h = 3; h < os->nopens; h++) {
        if (os->opens[h].live && (h>=nopens || !was[h])) {
            os_close(os, h);
        }
    }
    os->live   -= os->streams - streams;
    os->streams = streams;
    return r;
}


// --dap sessions. A script is lines of JSON requests, each given its
// seq and type, framed and fed to run() as its input; the messages it
// sends are parsed and must match the expected lines in order, each a
// later message than the last: every member an expected object names,
// recursively, arrays element by element and of the same length, and a
// string ending in * by its prefix.

#include "tests/dap/programs.inc"

struct DapRun {
    i64   status;
    Json *msgs[4096];
    i32   nmsgs;
    b32   bad;                      // output not framed messages
};

// Run input with the arguments (space-separated) after "-R 8", and
// --dap last unless they hold it, each test program at prog/NAME.wasm,
// spin's and louder's only if asked for (not by fuzz_dap).
static DapRun *rundap(Fixture *t, Arena *a, Str opts, Str input,
                      b32 spin = 1)
{
    Os *os = t->os;
    struct {
        Str name;
        Str bytes;
    } progs[] = {
        {"prog/calc.wasm",   {dap_calc,   countof(dap_calc)}},
        {"prog/echo.wasm",   {dap_echo,   countof(dap_echo)}},
        {"prog/throw.wasm",  {dap_throw,  countof(dap_throw)}},
        {"prog/values.wasm", {dap_values, countof(dap_values)}},
        {"prog/spin.wasm",   {dap_spin,   countof(dap_spin)}},
        {"prog/start.wasm",  {dap_start,  countof(dap_start)}},
        {"prog/seek.wasm",   {dap_seek,   countof(dap_seek)}},  // for runfuel
        {"prog/iovs.wasm",   {dap_iovs,   countof(dap_iovs)}},
        {"prog/paths.wasm",  {dap_paths,  countof(dap_paths)}},
        {"prog/grow.wasm",   {dap_grow,   countof(dap_grow)}},
        {"prog/trap.wasm",   {dap_trap,   countof(dap_trap)}},
        {"prog/renum.wasm",  {dap_renum,  countof(dap_renum)}},
        {"prog/split.wasm",  {dap_split,  countof(dap_split)}},
        {"prog/names.wasm",  {dap_names,  countof(dap_names)}},
        {"prog/loud.wasm",   {dap_loud,   countof(dap_loud)}},
        {"prog/louder.wasm", {dap_louder, countof(dap_louder)}},
        {"prog/reads.wasm",  {dap_reads,  countof(dap_reads)}},
        {"prog/casts.wasm",  {dap_casts,  countof(dap_casts)}},
        {"prog/nans.wasm",   {dap_nans,   countof(dap_nans)}},
        {"prog/sigs.wasm",   {dap_sigs,   countof(dap_sigs)}},
        {"prog/refs.wasm",   {dap_refs,   countof(dap_refs)}},
        {"prog/order.wasm",  {dap_order,  countof(dap_order)}},
        {"prog/ops.wasm",    {dap_ops,    countof(dap_ops)}},
        {"prog/mounts.wasm", {dap_mounts, countof(dap_mounts)}},
        {"prog/deep.wasm",   {dap_deep,   countof(dap_deep)}},
        {"prog/walk.wasm",   {dap_walk,   countof(dap_walk)}},
        {"prog/stdio.wasm",  {dap_stdio,  countof(dap_stdio)}},
        {"prog/create.wasm", {dap_create, countof(dap_create)}},
        {"prog/args.wasm",   {dap_args,   countof(dap_args)}},
        {"prog/nap.wasm",    {dap_nap,    countof(dap_nap)}},
        {"prog/empty.wasm",  "\0asm\1\0\0\0"},
        {"prog/in.txt",      "in\xe2\x82"},
    };
    mkmount(os, "prog");            // sessions mount it, too
    for (iz i = 0; i < countof(progs); i++) {
        if (!spin && (progs[i].name==Str("prog/spin.wasm") ||
                      progs[i].name==Str("prog/louder.wasm"))) {
            continue;
        }
        mknode(os, progs[i].name, FT_REG, progs[i].bytes);
    }

    Str *argv = alloc<Str>(a, 16);
    i32  argc = 0;
    argv[argc++] = "swashm-wasi";
    argv[argc++] = "-R";
    argv[argc++] = "8";
    b32 hasdap = 0;
    while (opts.len && argc<14) {
        iz i = findbyte(opts, ' ');
        argv[argc] = i<0 ? opts : takehead(opts, i);
        hasdap |= argv[argc++] == Str("--dap");
        opts = cuthead(opts, i<0 ? opts.len : i+1);
    }
    if (!hasdap) {
        argv[argc++] = "--dap";
    }

    os->input      = input;
    os->inpos      = 0;
    os->output     = 0;
    os->outlen     = os->outcap = 0;
    os->threadfn   = 0;
    os->threaddone = 0;
    DapRun *r = alloc<DapRun>(a);
    r->status = runargs(t, *a, argv, argc);
    if (os->locked || os->inthread) {
        __builtin_trap();           // left the lock held
    }

    Str out = {os->output, os->outlen};
    while (out.len && r->nmsgs<countof(r->msgs)) {
        iz end = -1;
        for (iz i = 0; i+3 < out.len; i++) {
            if (out[i]=='\r' && out[i+1]=='\n' && out[i+2]=='\r' &&
                out[i+3]=='\n') {
                end = i;
                break;
            }
        }
        // Its own header, unbounded: output may exceed MSGMAX
        Str pre = "Content-Length: ";
        iz  len = end>pre.len && takehead(out, pre.len)==pre ? 0 : -1;
        for (iz i = pre.len; len>=0 && i<end; i++) {
            len = out[i]<'0' || out[i]>'9' ? -1 : len*10 + (out[i] - '0');
        }
        if (len<0 || len>out.len-end-4) {
            r->bad = 1;
            break;
        }
        Json *msg = jsonparse(a, {out.data+end+4, len});
        r->bad |= !msg;
        r->msgs[r->nmsgs++] = msg;
        out = cuthead(out, end+4+len);
    }
    return r;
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

// A descriptor's rights, or ~0 if it's closed.
static u64 getrights(Fixture *t, u32 fd)
{
    u64 args[] = {fd, OUT};
    return call(t, fdfdstatget, args) ? ~0ull : ld64(t->m.base+OUT+8);
}

// Whether the system has a descriptor open for writing.
static b32 iswritable(Fixture *t, u32 fd)
{
    return !!(gethandle(t->os, t->w->fds[fd].h)->flags & OS_WRITE);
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

// Opens that fail: there's no such file, or it's a directory.
static void failopens(Fixture *t)
{
    u32 fd;
    expect(wopen(t, 3, "nonesuch", 0, 0, R_FD_READ, 0, &fd), E_NOENT);
    expect(wopen(t, 3, "dir", 0, 0, R_FD_WRITE, 0, &fd), E_ISDIR);
}

// Open files until no more go. How many, as the next descriptors.
static i32 openall(Fixture *t)
{
    u32 fd;
    i32 n = 0;
    for (; !wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &fd); n++) {}
    return n;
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

    // To open can make no directory, which is what O_DIRECTORY and a slash
    // ask for: whatever has the name, O_CREAT is refused then, on either
    // mount, before the platform might make a file of it
    struct {
        Str path;
        u32 oflags;
    } creats[] = {
        {"new",     OF_DIRECTORY},
        {"new",     OF_DIRECTORY|OF_EXCL},
        {"new/",    0},
        {"new/",    OF_EXCL},
        {"dir",     OF_DIRECTORY},
        {"dir/",    0},
        {"dir/",    OF_DIRECTORY|OF_TRUNC},
        {"file",    OF_DIRECTORY},
        {"file/",   OF_TRUNC},
        {".",       OF_DIRECTORY},
        {"./",      0},
        {"slashed", 0},
    };
    mknode(t->os, "mount/slashed", FT_SYMLINK, "new/");
    mknode(t->os, "ro/slashed", FT_SYMLINK, "new/");
    for (iz i = 0; i < countof(creats); i++) {
        u32 fd;
        u32 oflags = OF_CREAT | creats[i].oflags;
        expect(wopen(t, 3, creats[i].path, LOOKUP_FOLLOW, oflags, R_FD_READ,
                     0, &fd), E_INVAL);
        expect(wopen(t, 4, creats[i].path, LOOKUP_FOLLOW, oflags, R_FD_READ,
                     0, &fd), E_INVAL);
    }
    expect(ptype(t, 3, "new", 0), 0x100+E_NOENT);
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

    // Rights to change a file's size alone don't make it a write
    u64 resize = R_FD_ALLOCATE | R_FD_FILESTAT_SET_SIZE;
    expect(wopen(t, 4, "file", 0, 0, R_FD_READ|resize, 0, &fd), 0);
    expect(getrights(t, fd), R_FD_READ);
    expect(wclose(t, fd), 0);
    expect(wopen(t, 4, "dir", 0, 0, R_DIR|resize, 0, &fd), 0);
    expect(getrights(t, fd), R_DIR);
    expect(wclose(t, fd), 0);
    expect(wopen(t, 4, "file", 0, 0, R_FD_WRITE|resize, 0, &fd), E_ROFS);
    expect(wopen(t, 4, "file", 0, OF_TRUNC, resize, 0, &fd), E_ROFS);
    expect(wopen(t, 4, "dir", 0, 0, R_FD_WRITE|resize, 0, &fd), E_ISDIR);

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

    // A file is open for writing for FD_WRITE and O_TRUNC, and without
    // them has no right to change its size
    u64 resize = R_FD_ALLOCATE | R_FD_FILESTAT_SET_SIZE;
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ|resize, 0, &fd), 0);
    expect(iswritable(t, fd), 0);
    expect(getrights(t, fd), R_FD_READ);
    u64 size[] = {fd, 0};
    expect(call(t, fdfilestatsetsize, size), E_NOTCAPABLE);
    u64 allocate[] = {fd, 0, 100};
    expect(call(t, fdallocate, allocate), E_NOTCAPABLE);
    expect(wclose(t, fd), 0);
    expect(wopen(t, 3, "file", 0, 0, R_FD_WRITE|resize, 0, &fd), 0);
    expect(iswritable(t, fd), 1);
    expect(getrights(t, fd), R_FD_WRITE|resize);
    expect(call(t, fdallocate, allocate), 0);
    expect(wclose(t, fd), 0);
    expect(wopen(t, 3, "file", 0, OF_TRUNC, R_FD_READ|resize, 0, &fd), 0);
    expect(iswritable(t, fd), 1);
    expect(getrights(t, fd), R_FD_READ|resize);
    expect(call(t, fdfilestatsetsize, size), 0);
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

    // Who may create files beneath a directory may truncate them as well,
    // which Go doesn't ask for, but only if its parent may pass that on
    u64 create = R_PATH_OPEN | R_PATH_CREATE_FILE;
    u64 trunc  = R_PATH_FILESTAT_SET_SIZE;
    expect(wopen(t, 3, "dir", 0, 0, create, 0, &dir), 0);
    expect(getrights(t, dir), create|trunc);
    expect(wopen(t, dir, "sub/deep", 0, OF_CREAT|OF_TRUNC, R_FD_WRITE, 0,
                 &fd), 0);
    expect(getrights(t, fd), R_FD_WRITE);
    expect(wclose(t, fd), 0);
    expect(wclose(t, dir), 0);
    expect(wopen(t, 3, "dir", 0, 0, R_PATH_OPEN, 0, &dir), 0);
    expect(getrights(t, dir), R_PATH_OPEN);
    expect(wclose(t, dir), 0);
    u64 args[] = {3, 0, PATH, putstr(t, PATH, "dir"), 0, create, create, 0,
                  OUT};
    expect(call(t, pathopen, args), 0);
    dir = ld32(t->m.base+OUT);
    expect(wopen(t, dir, "sub", 0, 0, create, 0, &fd), 0);
    expect(getrights(t, fd), create);
    expect(wopen(t, fd, "deep", 0, OF_TRUNC, 0, 0, &fd), E_NOTCAPABLE);
    expect(wclose(t, dir+1), 0);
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

static i32 setflags(Fixture *t, u32 fd, u32 flags)
{
    u64 args[] = {fd, flags};
    return call(t, fdfdstatsetflags, args);
}

// A descriptor's flags, or 0x100 + errno.
static i32 getflags(Fixture *t, u32 fd)
{
    u64 args[] = {fd, OUT};
    i32 e      = call(t, fdfdstatget, args);
    return e ? 0x100+e : ld16(t->m.base+OUT+2);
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

    // The lowest free descriptor, renumbering, and closing preopens. An
    // open that fails takes none
    u32 a, b;
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &a), 0);
    expect(a, 5);
    failopens(t);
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
    // Flags read back as set. A standard stream opened to append always
    // does, and says so, under another number too
    expect(getflags(t, 1), 0);
    expect(setflags(t, 1, FDF_ALL), 0);
    expect(setflags(t, 1, FDF_ALL+1), E_INVAL);
    expect(getflags(t, 1), FDF_ALL);
    expect(setflags(t, 1, 0), 0);
    expect(getflags(t, 1), 0);
    expect(getflags(t, 2), FDF_APPEND);
    expect(setflags(t, 2, FDF_NONBLOCK), 0);
    expect(getflags(t, 2), FDF_APPEND|FDF_NONBLOCK);
    renum[0] = 2;
    renum[1] = b;
    expect(call(t, fdrenumber, renum), 0);
    expect(getflags(t, 2), 0x100+E_BADF);
    expect(getflags(t, b), FDF_APPEND|FDF_NONBLOCK);
    expect(setflags(t, b, 0), 0);
    expect(getflags(t, b), FDF_APPEND);

    // Closing the host's streams lets go of them, under any number, and so
    // does moving another descriptor there
    expect(wclose(t, b), 0);
    expect(t->os->opens[2].ended, 1);
    expect(wclose(t, 1), 0);
    expect(t->os->opens[1].ended, 1);
    expect(wclose(t, 1), E_BADF);
    expect(t->os->opens[0].ended, 0);
    renum[0] = a;
    renum[1] = 0;
    expect(call(t, fdrenumber, renum), 0);
    expect(t->os->opens[0].ended, 1);

    // A full table: nothing is made or truncated, and it isn't searched
    // again until a descriptor is closed. An open that fails takes none
    // between others either
    Arena perm = t->w->perm;
    t->w->perm.end = t->w->perm.beg;    // no room for a larger one
    openall(t);
    expect(wopen(t, 3, "file", 0, OF_TRUNC, R_FD_WRITE, 0, &a), E_MFILE);
    expect(wopen(t, 3, "made", 0, OF_CREAT, R_FD_WRITE, 0, &a), E_MFILE);
    expect(ptype(t, 3, "made", 0), 0x100+E_NOENT);
    expect(wclose(t, 7), 0);
    failopens(t);
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &a), 0);
    expect(a, 7);
    expect(tryopen(t, 3, "file", 0), E_MFILE);
    expect(t->w->lowfree, t->w->nfds);
    t->w->perm = perm;
    expect(readfile(t, 3, "file")==Str("hello"), 1);

    // Sockets: none exist
    u64 sock[] = {3, 0};
    expect(call(t, sockany, sock), E_NOTSOCK);
    sock[0] = 99;
    expect(call(t, sockany, sock), E_BADF);

    // A standard stream that was closed at the start stays closed, and the
    // others and the mounts keep their numbers
    Mount   mount = {"/mount", "/", 0};
    Options o     = {};
    o.mounts  = &mount;
    o.nmounts = 1;
    for (i32 i = 0; i < 3; i++) {
        Inode *node     = t->os->stdio[i];
        t->os->stdio[i] = 0;
        restart(t, &o);
        t->os->stdio[i] = node;
        for (i32 k = 0; k < 3; k++) {
            Fd *f = getfd(t->w, (u32)k);
            expect(f ? f->h : -1, k==i ? -1 : k);
        }
        expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &a), 0);
        expect(a, i);
    }
}

static i32 simplefd(Fixture *t, Impl fn, u32 fd, u64 a, u64 b, u64 c)
{
    u64 args[] = {fd, a, b, c, OUT};
    return call(t, fn, args);
}

// A standard stream is to read and write. What else could be done to what
// is behind it takes a mount.
static void teststreams(Fixture *t)
{
    Options o = {};
    filestreams(t, &o);
    Inode **nodes = t->os->stdio;

    // A directory: its attributes alone
    u32 fd;
    expect(getrights(t, 0), R_FD_FILESTAT_GET|R_FD_SYNC|R_FD_DATASYNC);
    expect(simplefd(t, fdfilestatget, 0, BUF, 0, 0), 0);
    expect(t->m.base[BUF+16], FT_DIR);
    expect(simplefd(t, fdreaddir, 0, BUF, 100, 0), E_NOTCAPABLE);
    expect(simplefd(t, fdfilestatsettimes, 0, 1, 1, FST_MTIM), E_NOTCAPABLE);
    expect(ptype(t, 0, "file", 0), 0x100+E_NOTCAPABLE);
    expect(tryopen(t, 0, "file", 0), E_NOTCAPABLE);
    expect(wopen(t, 0, "new", 0, OF_CREAT, 0, 0, &fd), E_NOTCAPABLE);
    expect(wopen(t, 0, "file", 0, OF_TRUNC, 0, 0, &fd), E_NOTCAPABLE);
    expect(simple(t, pathcreatedirectory, 0, "new"), E_NOTCAPABLE);
    expect(simple(t, pathunlinkfile, 0, "file"), E_NOTCAPABLE);
    expect(simple(t, pathremovedirectory, 0, "dir"), E_NOTCAPABLE);
    expect(twopath(t, pathrename, 0, "file", 0, "new"), E_NOTCAPABLE);

    // Files: as a program with any other gets them, at any place but for
    // the one opened to append
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, putstr(t, BUF, "W"));
    expect(simplefd(t, fdpwrite, 1, IOV, 1, 0), 0);
    expect(Str(nodes[1]->data, nodes[1]->len)==Str("Written"), 1);
    expect(simplefd(t, fdpwrite, 2, IOV, 1, 0), E_SPIPE);
    u64 write[] = {2, IOV, 1, OUT};
    expect(call(t, fdwrite, write), 0);
    expect(Str(nodes[2]->data, nodes[2]->len)==Str("logged\nW"), 1);

    // Not their size or times, under another number either
    u64 more       = R_FD_ALLOCATE | R_FD_FILESTAT_SET_SIZE |
                     R_FD_FILESTAT_SET_TIMES;
    u64 renumber[] = {1, 0};
    for (i32 i = 0; i < 2; i++) {
        for (u32 k = 1; k < 3; k++) {
            fd = k==1 && i ? 0 : k;
            expect(getrights(t, fd) & more, 0);
            expect(simplefd(t, fdfilestatsetsize, fd, 0, 0, 0), E_NOTCAPABLE);
            expect(simplefd(t, fdallocate, fd, 0, 99, 0), E_NOTCAPABLE);
            expect(simplefd(t, fdfilestatsettimes, fd, 1, 1, FST_MTIM),
                   E_NOTCAPABLE);
            expect(nodes[k]->mtim != 1, 1);
        }
        expect(call(t, fdrenumber, renumber), i ? E_BADF : 0);
    }
}

// Text to be typed so many milliseconds from now. The time now, for since.
static u64 typein(Term *term, Str s, i64 ms)
{
    u64 now = term->os->clock;
    term->in      = s;
    term->typedat = now + (u64)(ms*MS);
    term->waits   = 0;
    return now;
}

// Whole milliseconds since then: each look at the clock takes it further.
static i64 since(Os *os, u64 then)
{
    return (i64)(os->clock-then) / MS;
}

// What a stream was given since the last time.
static Str typedout(Term *term, i32 stream)
{
    Str r = {term->out[stream], term->len[stream]};
    term->len[stream] = 0;
    return r;
}

// Whether a read of up to len bytes gives this text, or the errno below 0.
static i32 reads(Fixture *t, u32 fd, u32 len, Str want)
{
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, len);
    i32 e = simplefd(t, fdread, fd, IOV, 1, OUT);
    return e ? -e : Str(t->m.base+BUF, (iz)ld32(t->m.base+OUT)) == want;
}

// Make poll_oneoff's subscription i one to an fd, or to the clock so many
// milliseconds from now.
static void subscribe(Fixture *t, u32 i, u8 type, i64 arg)
{
    u8 *s = t->m.base + BUF + 48*i;
    __builtin_memset(s, 0, 48);
    st64(s, i);
    s[8] = type;
    if (type == EVT_CLOCK) {
        st32(s+16, CLK_MONOTONIC);
        st64(s+24, (u64)(arg*MS));
    } else {
        st32(s+16, (u32)arg);
    }
}

// Poll the first n: a bit for each with an event, or the errno below 0.
static i32 polled(Fixture *t, u32 n)
{
    i32 e = simplefd(t, polloneoff, BUF, BUF+0x200, n, OUT);
    i32 r = -e;
    for (u32 i = 0; !e && i<ld32(t->m.base+OUT); i++) {
        u8 *p = t->m.base + BUF + 0x200 + 32*i;
        expect(ld16(p+8), 0);
        r |= 1 << ld64(p);
    }
    return r;
}

// Set a program up to run with the terminal, and start it: its status.
static i64 startprogram(Program *p, Term *term, Options *o, Fixture *t,
                        Str wasm)
{
    pooluse    = 0;
    o->fuel    = 1 << 20;
    o->region  = (iz)8 << 20;
    o->path    = "a.wasm";
    Arena a    = t->w->perm;
    Buf  *err  = newbuf(&a, t->os, 256);
    *p   = {};
    p->w = newwasi(t->os, a, o, t->w->scratch, err, {termio, term});
    expect(setup(p, o, wasm, 0, err), -1);
    return start(p, o, err);
}

// Go on from where it was stopped: its status, as start gives it.
static i64 resumeprogram(Program *p)
{
    swashm_Result r = swashm_resume(p->exec);
    return r.status==SWASHM_INTERRUPTED && r.resumable
         ? (i64)STATUS_INTERRUPT
         : p->w->exited ? (i64)p->w->exitcode : -1;
}

// Call the host's sched_yield on another exec: its status.
static i32 sideyield(Program *p)
{
    swashm_ExecConfig config = {1<<12, 16, 0};
    swashm_Exec      *x      = swashm_newexec(p->store, &config);
    Bind             *b      = p->w->binds;
    swashm_Val        r;
    for (; b->imp->fn != schedyield; b++) {}
    return swashm_call(x, b->func, 0, 0, &r, 1).status;
}

// A program that includes this one has the guest's streams.
static void teststdio(Fixture *t)
{
    Os     *os    = t->os;
    Mount   mount = {"/mount", "/", 0};
    Options o     = {};
    Term    term  = {};
    o.mounts  = &mount;
    o.nmounts = 1;
    term.os   = os;

    // Without a Stdio they are the host's, for the next guest as well
    closewasi(newwasi(os, t->w->perm, &o, t->w->scratch, 0, {}));
    for (i32 fd = 0; fd < 3; fd++) {
        expect(os->opens[fd].ended, 0);
    }

    t->w->stdio = {termio, &term};
    restart(t, &o);

    // They are terminals, one to read and two to write
    for (u32 fd = 0; fd < 3; fd++) {
        expect(getrights(t, fd), R_VIRT | (fd ? R_FD_WRITE : R_FD_READ));
        expect(t->m.base[OUT], FT_CHAR);
        expect(simplefd(t, fdseek, fd, 0, WH_CUR, OUT), E_SPIPE);
    }
    expect(reads(t, 1, 4, ""), -E_NOTCAPABLE);
    expect(simplefd(t, fdwrite, 0, IOV, 1, OUT), E_NOTCAPABLE);

    // A read waits for input, then takes what there is, up to its end
    u64 then = typein(&term, "a line\n", 5);
    expect(reads(t, 0, 0, ""), 1);  // one of no bytes doesn't
    expect(term.calls, 0);
    expect(reads(t, 0, 4, "a li"), 1);
    expect(term.timeout, -1);
    expect(since(os, then), 5);
    expect(reads(t, 0, 64, "ne\n"), 1);
    expect(reads(t, 0, 64, ""), 1);

    // Or it doesn't, with NONBLOCK, which goes with the stream to another
    // number
    u32 fd;
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ, 0, &fd), 0);
    u64 renumber[] = {0, fd};
    expect(setflags(t, 0, FDF_NONBLOCK), 0);
    expect(call(t, fdrenumber, renumber), 0);
    typein(&term, "more", 5);
    expect(reads(t, fd, 64, ""), -E_AGAIN);
    expect(term.timeout, 0);
    advance(os, 5*MS);
    expect(reads(t, fd, 64, "more"), 1);
    expect(reads(t, 0, 64, ""), -E_BADF);
    restart(t, &o);

    // A write is one call, for its stream
    st32(t->m.base+IOV+0,  BUF);
    st32(t->m.base+IOV+4,  putstr(t, BUF, "out"));
    st32(t->m.base+IOV+8,  BUF+8);
    st32(t->m.base+IOV+12, putstr(t, BUF+8, "put"));
    term.calls = 0;
    expect(simplefd(t, fdwrite, 1, IOV, 2, OUT), 0);
    expect(term.calls, 1);
    expect(ld32(t->m.base+OUT), 6);
    expect(simplefd(t, fdwrite, 2, IOV, 1, OUT), 0);
    expect(typedout(&term, 1)==Str("output"), 1);
    expect(typedout(&term, 2)==Str("out"), 1);

    // Of as much as there is room for. It waits while there is none, or
    // doesn't, with NONBLOCK
    st32(t->m.base+IOV+4, 50);
    st32(t->m.base+IOV+12, 50);
    term.waits = 0;
    expect(simplefd(t, fdwrite, 1, IOV, 2, OUT), 0);
    expect(ld32(t->m.base+OUT), 64);
    expect(term.waits, 0);
    then        = os->clock;
    term.readat = then + 5*MS;
    expect(setflags(t, 1, FDF_NONBLOCK), 0);
    expect(simplefd(t, fdwrite, 1, IOV, 1, OUT), E_AGAIN);
    expect(term.timeout, 0);
    expect(setflags(t, 1, 0), 0);
    expect(simplefd(t, fdwrite, 1, IOV, 1, OUT), 0);
    expect(ld32(t->m.base+OUT), 50);
    expect(term.timeout, -1);
    expect(since(os, then), 5);
    typedout(&term, 1);

    // Input or a time, whichever comes first. A poll for output as well
    // doesn't wait, but does see what is there
    subscribe(t, 0, EVT_FD_READ, 0);
    subscribe(t, 1, EVT_CLOCK, 7);
    subscribe(t, 2, EVT_FD_WRITE, 1);
    then = typein(&term, "x", 5);
    expect(polled(t, 3), 4);
    expect(since(os, then), 0);
    expect(polled(t, 2), 1);
    expect(since(os, then), 5);
    expect(polled(t, 3), 1|4);
    then = typein(&term, "x", 9);
    expect(polled(t, 2), 2);
    expect(since(os, then), 7);
    expect(polled(t, 1), 1);
    expect(term.timeout, -1);
    expect(reads(t, 0, 64, "x"), 1);
    subscribe(t, 0, EVT_FD_READ, 0);
    expect(polled(t, 1), 1);        // the end is an event too,
    term.err = E_IO;                //   and so is a failure
    expect(polled(t, 1), 1);
    expect(reads(t, 0, 64, ""), -E_IO);
    term.err = 0;

    // And a file, by turns: it's an event at once, input within a step
    expect(wopen(t, 3, "file", 0, 0, R_FILE, 0, &fd), 0);
    subscribe(t, 1, EVT_FD_READ, fd);
    subscribe(t, 2, EVT_CLOCK, 90);
    then = typein(&term, "x", 50);
    os->readyat = then + 35*MS;
    expect(polled(t, 3), 2);
    expect(since(os, then), 35);
    expect(term.waits, 4);
    os->readyat = (u64)-1;
    expect(polled(t, 3), 1);
    expect(os->clock-term.typedat <= POLLSTEP, 1);
    then = typein(&term, "x", 99);
    expect(polled(t, 3), 4);
    expect(since(os, then), 90);
    typein(&term, "x", 0);
    os->readyat = 0;
    expect(polled(t, 3), 1|2);      // or both, if both are there

    // It does the sleeps as well, which input doesn't end, and takes turns
    // even if the poll is for a file alone
    subscribe(t, 0, EVT_CLOCK, 7);
    then = typein(&term, "x", 5);
    expect(polled(t, 1), 1);
    expect(since(os, then), 7);
    expect(term.waits, 1);
    then = typein(&term, "x", 5);
    os->readyat = then + 35*MS;
    subscribe(t, 0, EVT_FD_READ, fd);
    expect(polled(t, 1), 1);
    expect(since(os, then), 35);
    expect(term.waits, 4);

    // Waits that are stopped
    term.stops  = 5;
    os->readyat = (u64)-1;
    expect(polled(t, 1), -E_INTR);
    os->readyat = 0;
    subscribe(t, 0, EVT_CLOCK, 7);
    expect(polled(t, 1), -E_INTR);
    expect(reads(t, 0, 64, ""), -E_INTR);
    expect(simplefd(t, fdwrite, 1, IOV, 1, OUT), 0);    // all the room
    expect(simplefd(t, fdwrite, 1, IOV, 1, OUT), E_INTR);
    expect(typedout(&term, 1).len, 64);
    subscribe(t, 0, EVT_FD_READ, 0);
    expect(polled(t, 1), -E_INTR);
    expect(term.stops, 0);

    // A sleep for good, whose time can still be added to any clock
    term.stops = 1;
    subscribe(t, 0, EVT_CLOCK, 0);
    st64(t->m.base+BUF+24, (u64)-1);
    expect(polled(t, 1), -E_INTR);
    expect(term.timeout, (i64)((u64)-1>>2));

    // There a program can be looked at. Resumed, it makes its call again
    for (i32 stops = 0; stops < 3; stops++) {
        typein(&term, "input", 5);
        term.stops  = stops;
        Program p   = {};
        Str     mod = {dap_echo, countof(dap_echo)};
        i64  status = startprogram(&p, &term, &o, t, mod);
        for (i32 i = 0; i < stops; i++) {
            swashm_DebugFrame f[4];
            expect(status, STATUS_INTERRUPT);
            expect(swashm_debugframes(p.exec, f, countof(f)), 2);
            expect(f[0].frame.funcidx, -1);     // fd_read, for _start
            expect(f[1].frame.funcidx, 4);
            expect(term.len[1], 0);
            status = resumeprogram(&p);
        }
        expect(status, 3);
        expect(term.waits, stops+1);
        expect(typedout(&term, 1)==Str("caf\xc3\xa9 \xff\ninput"), 1);
        expect(typedout(&term, 2)==Str(" \xff\n"), 1);
        closewasi(p.w);
    }

    // A sleep of 50 ms, stopped for 20 each time, ends when it was to, or
    // at once if that has passed, whatever other execs do meanwhile. Each
    // time its call is paid for again
    advance(os, (u64)1<<40);        // a host that has been up for a while
    i64 once = 0;
    for (i32 stops = 0; stops < 4; stops++) {
        then = typein(&term, "", 0);
        term.stops  = stops;
        Program p   = {};
        Str     mod = {dap_nap, countof(dap_nap)};
        i64  status = startprogram(&p, &term, &o, t, mod);
        for (i32 i = 0; i < stops; i++) {
            expect(status, STATUS_INTERRUPT);
            advance(os, 20*MS);
            expect(sideyield(&p), SWASHM_OK);
            status = resumeprogram(&p);
        }
        expect(status, 1);
        expect(since(os, then), stops<3 ? 50 : 60);
        i64 fuel = o.fuel - swashm_fuel(p.exec);
        once     = stops ? once : fuel;
        expect(fuel-once, 3*stops);
        closewasi(p.w);
    }

    // One that is given up doesn't count for the next, even if that is
    // stopped before it begins
    term.stops = 1;
    Program p = {};
    expect(startprogram(&p, &term, &o, t, {dap_nap, countof(dap_nap)}),
           STATUS_INTERRUPT);
    swashm_abandon(p.exec);
    advance(os, 20*MS);
    p.w->slicecalls = 1;
    swashm_Extern f = swashm_export(p.instance, swashm_str("_start"));
    swashm_Result r = swashm_call(p.exec, f.as.func, 0, 0, 0, 0);
    expect(r.status, SWASHM_OUTOFFUEL);
    then = os->clock;
    expect(resumeprogram(&p), 1);
    expect(since(os, then), 50);
    closewasi(p.w);
}

// Writes with the flags SYNC and DSYNC are on the disk when they return,
// or fail. A pipe has no disk, nor has a file in /proc.
static void testsync(Fixture *t)
{
    Os *os = t->os;
    u32 fd;
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, putstr(t, BUF, "text"));
    u32 flags[] = {0, FDF_SYNC, FDF_DSYNC, FDF_SYNC|FDF_DSYNC, FDF_RSYNC};
    for (iz i = 0; i < countof(flags); i++) {
        b32 sync = !!(flags[i] & (FDF_SYNC|FDF_DSYNC));
        expect(wopen(t, 3, "file", 0, 0, R_FD_WRITE|R_FD_SEEK, flags[i], &fd),
               0);
        u64 write[]  = {fd, IOV, 1, OUT};
        u64 pwrite[] = {fd, IOV, 1, 0, OUT};
        os->nsyncs   = 0;
        expect(call(t, fdwrite, write), 0);
        expect(os->nsyncs, sync);
        expect(!sync || os->dataonly==!(flags[i]&FDF_SYNC), 1);
        os->syncerr = E_IO;
        expect(call(t, fdwrite, write), sync ? E_IO : 0);
        expect(call(t, fdpwrite, pwrite), sync ? E_IO : 0);
        os->syncerr = E_INVAL;
        expect(call(t, fdwrite, write), 0);
        expect(call(t, fdpwrite, pwrite), 0);
        os->syncerr = 0;
        expect(wclose(t, fd), 0);

        expect(setflags(t, 1, flags[i]), 0);
        u64 out[] = {1, IOV, 1, OUT};
        expect(call(t, fdwrite, out), 0);
    }

    // What a program reads from a read-only mount isn't surely on the disk
    // either, as others may have written it
    expect(wopen(t, 4, "file", 0, 0, R_FD_SYNC|R_FD_DATASYNC, 0, &fd), 0);
    os->syncerr = E_IO;
    expect(simplefd(t, fdsync, fd, 0, 0, 0), E_IO);
    expect(os->dataonly, 0);
    expect(simplefd(t, fddatasync, fd, 0, 0, 0), E_IO);
    expect(os->dataonly, 1);
    os->syncerr = 0;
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

    // An error is one, and no short buffer, which would mean the end: with
    // some entries read, and with none but "." and ".."
    t->os->readfail = 10;
    expect(call(t, fdreaddir, args), E_IO);
    t->os->readfail = 0;
    i32 more = openall(t);
    expect(call(t, fdreaddir, args), E_MFILE);
    for (i32 i = 1; i <= more; i++) {
        expect(wclose(t, dir+(u32)i), 0);
    }
    expect(call(t, fdreaddir, args), 0);
    expect(ld32(t->m.base+OUT), 1<<14);
    expect(wclose(t, dir), 0);
}

// Make many files whose names are len bytes long.
static void mkmany(Fixture *t, Str dir, i32 n, iz len)
{
    static u8 path[1<<12];
    copybytes(path, dir.data, dir.len);
    __builtin_memset(path+dir.len, 'x', (uz)len);
    for (i32 i = 0; i < n; i++) {
        i32 v = i;
        for (iz j = 3; j >= 0; j--, v /= 10) {
            path[dir.len+j] = (u8)('0' + v%10);
        }
        mknode(t->os, {path, dir.len+len}, FT_REG, {});
    }
}

// The cookie after the entry at one, 0 if there is no entry, or the errno
// below 0.
static i64 nextcookie(Fixture *t, u32 dir, u64 cookie)
{
    i32 e = simplefd(t, fdreaddir, dir, BUF, 24, cookie);
    return e ? -e : ld32(t->m.base+OUT) ? (i64)ld64(t->m.base+BUF) : 0;
}

// Remove a directory's files as a listing gives them, n bytes at a time,
// from the last whole entry on. How many there were.
static i32 removeall(Fixture *t, u32 dir, u32 n)
{
    i32 count = 0;
    u32 used  = n;
    for (u64 cookie = 0; used == n;) {
        expect(simplefd(t, fdreaddir, dir, BUF, n, cookie), 0);
        used = ld32(t->m.base+OUT);
        for (u32 off = 0; used-off >= 24;) {
            u8 *e   = t->m.base + BUF + off;
            u32 len = ld32(e+16);
            if (len > used-off-24) {
                break;
            }
            if (e[20] != FT_DIR) {
                expect(simple(t, pathunlinkfile, dir, {e+24, (iz)len}), 0);
                count++;
            }
            cookie = ld64(e);
            off   += 24 + len;
        }
    }
    return count;
}

static b32 startswith(Str s, Str prefix)
{
    return s.len>=prefix.len && takehead(s, prefix.len)==prefix;
}

struct Run {
    i64 fuel;                       // what the program took
    i32 stops;                      // how often it was out of it
};

// Run a program on /mount/many, begun with this much fuel, and then at each
// stop given what the next step needs, no more. What it had left counts, and
// so does the refund of a call that runs again.
static Run runfuel(Fixture *t, Str wasm, i64 fuel)
{
    Run     run   = {};
    Mount   mount = {"/mount/many", "/", 0};
    Options o     = {};
    o.mounts  = &mount;
    o.nmounts = 1;
    o.fuel    = fuel;
    o.region  = (iz)8 << 20;
    o.path    = "prog.wasm";
    pooluse   = 0;
    Arena a   = t->w->perm;
    Buf  *err = newbuf(&a, t->os, 256);
    Wasi *w   = newwasi(t->os, a, &o, t->w->scratch, err, {});
    Program p = {};
    p.w = w;
    expect(setup(&p, &o, wasm, 0, err), -1);

    swashm_Extern externs[8];
    iz            n = swashm_importcount(p.module);
    assert(n <= countof(externs));
    swashm_Result r = swashm_resolve(p.linker, p.module, externs, n);
    r = swashm_instantiate(p.exec, p.module, externs, n);
    swashm_Extern mem   = swashm_export(r.instance, swashm_str("memory"));
    swashm_Extern start = swashm_export(r.instance, swashm_str("_start"));
    w->memory = mem.as.memory;
    run.fuel  = o.fuel;
    r = runslices(&p, swashm_call(p.exec, start.as.func, 0, 0, 0, 0));
    while (r.status==SWASHM_OUTOFFUEL && r.resumable && run.stops<10000) {
        run.fuel += r.need - swashm_fuel(p.exec);
        run.stops++;
        swashm_setfuel(p.exec, r.need);
        r = runslices(&p, swashm_resume(p.exec));
    }
    expect(r.status, SWASHM_OK);
    run.fuel -= swashm_fuel(p.exec);
    closefd(w, 3);                  // not the streams, which it shares
    return run;
}

// A listing read from any cookie. Each entry on the way there costs a unit
// of fuel.
static void testcookies(Fixture *t)
{
    u32 dir;
    i32 n = 3000;
    mkmany(t, "mount/far/", n, 2000);
    expect(wopen(t, 3, "far", 0, OF_DIRECTORY, R_DIR, 0, &dir), 0);
    struct {
        u64 cookie;
        i64 next;
        i64 fuel;
    } seeks[] = {
        {2,    3,    16},           // to open it
        {3,    4,    0},
        {3001, 3002, 2997},
        {3002, 0,    0},            // the end
        {900,  901,  16+898},
        {9999, 0,    3002-901+1},   // the end too, the last one paid for
        {9999, 0,    1},            //   finding it
        {2999, 3000, 16+2997},
        {1,    2,    0},
        {0,    1,    0},            // starts over
        {5,    6,    16+3},
    };
    for (iz i = 0; i < countof(seeks); i++) {
        i64 spent = t->w->spent;
        expect(nextcookie(t, dir, seeks[i].cookie), seeks[i].next);
        expect(t->w->spent - spent, seeks[i].fuel);
    }
    expect(wclose(t, dir), 0);

    // Nearly every buffer ends within an entry, which is read again. If
    // that took a new count, the files gone since would shift it.
    iz lens[] = {4, 255, 256, 257, 765, 1023};
    for (iz i = 0; i < countof(lens); i++) {
        mkmany(t, "mount/dir/empty/", 200, lens[i]);
        expect(wopen(t, 3, "dir/empty", 0, OF_DIRECTORY, R_DIR, 0, &dir), 0);
        expect(removeall(t, dir, 4096), 200);
        expect(wclose(t, dir), 0);
        expect(simple(t, pathremovedirectory, 3, "dir/empty"), 0);
        expect(simple(t, pathcreatedirectory, 3, "dir/empty"), 0);
    }

    // The same total, whether or not the fuel runs out on the way: 2,395
    // entries, 4 times 16 to open it, and 9 calls, besides what Wasm takes
    mkmany(t, "mount/many/", 1000, 4);
    Str seek = {dap_seek, countof(dap_seek)};
    i64 fuel = runfuel(t, seek, 1<<20).fuel;
    expect(fuel > 2395+64+9, 1);
    expect(runfuel(t, seek, 0).fuel, fuel);
}

// Each iovec is paid for, whatever is in it: all of them up to 1,024, and
// of more as many as it takes to fill that many buffers, in steps.
static void testiovs(Fixture *t)
{
    u32 fd;
    expect(wopen(t, 3, "file", 0, 0, R_FD_READ|R_FD_SEEK, 0, &fd), 0);
    struct {
        u32 n;
        u32 empty;                  // the first ones. The rest have a byte
        i64 fuel;
    } reads[] = {
        {0,    0,    0},
        {1,    1,    1},
        {1000, 1000, 1000},
        {3000, 3000, 3000},
        {6000, 6000, 6000},
        {3000, 0,    1024+32},
        {3000, 100,  1024*2+32},
        {6000, 2000, 1024*4+32},
    };
    for (iz i = 0; i < countof(reads); i++) {
        for (u32 k = 0; k < reads[i].n; k++) {
            st32(t->m.base+IOV+8*k+0, BUF);
            st32(t->m.base+IOV+8*k+4, k>=reads[i].empty);
        }
        i64 spent = t->w->spent;
        expect(simplefd(t, fdpread, fd, IOV, reads[i].n, 0), 0);
        expect(t->w->spent - spent, reads[i].fuel);
    }

    // None is read before it's paid for: the first is out of bounds here,
    // which a call that can't pay for it doesn't get to see
    Arena       a      = t->w->scratch;
    swashm_Call nofuel = {};        // any charge to it fails
    st32(t->m.base+IOV+4, 0xffffffff);
    expect(getiovs(t->w, t->m, &a, IOV, 1).err, E_FAULT);
    t->w->call = &nofuel;
    expect(getiovs(t->w, t->m, &a, IOV, 1).err, STOP_FUEL);
    t->w->call      = 0;
    t->w->outoffuel = 0;

    // But they aren't paid for so few at a time that a long array takes a
    // run for each few
    mkmount(t->os, "mount/many");
    Str iovs = {dap_iovs, countof(dap_iovs)};
    Run once = runfuel(t, iovs, 1<<20);
    Run many = runfuel(t, iovs, 0);
    expect(once.fuel > 1<<17, 1);
    expect(many.fuel, once.fuel);
    expect(many.stops>8 && many.stops<20, 1);
}

// A unit pays for 32 bytes that a call goes through or copies: paths,
// links' targets, arguments and variables. 16 more pay for each name that
// is looked up, here a directory that there isn't.
static void testbytes(Fixture *t)
{
    enum : u32 { LEN = 3200, ONE = 0x4000, TWO = 0x8000 };
    static u8 path[LEN];
    __builtin_memset(path, 'x', LEN);
    putstr(t, ONE, {path, LEN});
    putstr(t, ONE, "none/");
    putstr(t, TWO, {t->m.base+ONE, LEN});
    struct {
        Impl fn;
        u64  args[9];
        i64  fuel;
    } calls[] = {
        {pathcreatedirectory,  {3, ONE, LEN},                      116},
        {pathfilestatget,      {3, 0, ONE, LEN, BUF},              116},
        {pathfilestatsettimes, {3, 0, ONE, LEN},                   116},
        {pathopen,             {3, 0, ONE, LEN, 0, 0, 0, 0, OUT},  116},
        {pathreadlink,         {3, ONE, LEN, BUF, 100, OUT},       116},
        {pathremovedirectory,  {3, ONE, LEN},                      116},
        {pathunlinkfile,       {3, ONE, LEN},                      116},
        {pathlink,             {3, 0, ONE, LEN, 3, TWO, LEN},      116*2},
        {pathrename,           {3, ONE, LEN, 3, TWO, LEN},         116*2},
        {pathsymlink,          {ONE, LEN, 3, TWO, LEN},  100 + 116*2},
    };                              // its target is looked up as well
    i32 npaths = 0;
    for (iz i = 0; i < countof(wasifuncs); i++) {
        npaths += startswith(wasifuncs[i].name, "path_");
    }
    expect(countof(calls), npaths);
    for (iz i = 0; i < countof(calls); i++) {
        i64 spent = t->w->spent;
        expect(call(t, calls[i].fn, calls[i].args), E_NOENT);
        expect(t->w->spent - spent, calls[i].fuel);
    }

    mknode(t->os, "mount/long", FT_SYMLINK, {path, 1000});
    u64 link[] = {3, PATH, putstr(t, PATH, "long"), BUF, 0, OUT};
    for (u32 n = 0; n <= 1200; n += 400) {
        i64 spent = t->w->spent;
        link[4]   = n;
        expect(call(t, pathreadlink, link), 0);
        expect(t->w->spent - spent, 16 + (n<1000 ? n : 1000)/32);
    }

    Str strs[100];
    for (iz i = 0; i < countof(strs); i++) {
        strs[i] = {path, 31};
    }
    t->w->args   = newstrs(strs, countof(strs));
    t->w->env    = newstrs(strs, 50);
    u64 sizes[]  = {OUT, OUT+4};
    u64 copies[] = {ONE, TWO};
    i64 spent    = t->w->spent;
    expect(call(t, argssizesget, sizes), 0);
    expect(ld32(t->m.base+OUT), 100);
    expect(ld32(t->m.base+OUT+4), 3200);
    expect(call(t, environsizesget, sizes), 0);
    expect(ld32(t->m.base+OUT), 50);
    expect(ld32(t->m.base+OUT+4), 1600);
    expect(t->w->spent - spent, 0);
    expect(call(t, argsget, copies), 0);
    expect(t->w->spent - spent, (3200+400)/32);
    expect(call(t, environget, copies), 0);
    expect(t->w->spent - spent, (3200+400)/32 + (1600+200)/32);

    t->w->fds[3].preopen = {path, LEN};
    u64 name[] = {3, TWO, LEN};
    spent      = t->w->spent;
    expect(call(t, fdprestatdirname, name), 0);
    expect(t->w->spent - spent, 100);

    // A new link pays for a second path, its target's from the directory
    // that gets the link. Here both have three names
    spent = t->w->spent;
    expect(psymlink(t, "x", "dir/sub/new"), 0);
    expect(t->w->spent - spent, 2 * 3*16);

    // Wherever the fuel runs out, the call has changed nothing yet, and what
    // the program takes is the same
    mkmount(t->os, "mount/many");
    Str paths = {dap_paths, countof(dap_paths)};
    i64 fuel  = runfuel(t, paths, 1<<20).fuel;
    expect(fuel > 62*5+16*7, 1);
    for (i64 first = 0; first < fuel; first += 23) {
        expect(runfuel(t, paths, first).fuel, fuel);
    }
}

// The fuel for a call that succeeds.
static i64 price(Fixture *t, Impl fn, u32 fd, u64 a, u64 b, u64 c)
{
    i64 spent = t->w->spent;
    expect(simplefd(t, fn, fd, a, b, c), 0);
    return t->w->spent - spent;
}

static u32 roll(u64 *rng, u32 n)
{
    *rng = *rng*0x3243f6a8885a308d + 1;
    return (u32)((*rng>>32) % n);
}

// Bytes that a file gets and nobody writes are paid for like any others,
// whatever call makes it grow, and once.
static void testgrowth(Fixture *t)
{
    Os *os = t->os;
    u32 a, b;
    expect(wopen(t, 3, "grow", 0, OF_CREAT, R_FILE, 0, &a), 0);
    expect(wopen(t, 3, "grow", 0, 0, R_FILE, 0, &b), 0);
    Inode *f = mknode(os, "mount/grow", FT_REG, {});
    st32(t->m.base+IOV+0, BUF);     // for each write: a byte, and a unit
    st32(t->m.base+IOV+4, 1);       //   of fuel for the iovec
    struct {
        Impl fn;
        u32  fd;
        u64  args[3];
        i64  fuel;
        iz   size;                  // the file's, then
    } calls[] = {
        {fdfilestatsetsize, a, {3200},              100, 3200},
        {fdfilestatsetsize, a, {3200},              0,   3200},
        {fdallocate,        a, {3200, 3200},        100, 6400},
        {fdallocate,        a, {0, 6400},           0,   6400},
        {fdpwrite,          a, {IOV, 1, 9600},      101, 9601},
        {fdpwrite,          a, {IOV, 1, 9601},      1,   9602},
        {fdpwrite,          a, {IOV, 1, 9602+31},   1,   9634},
        {fdpwrite,          b, {IOV, 1, 9634},      1,   9635},
        {fdwrite,           b, {IOV, 1, OUT},       1,   9635},
        {fdseek,            b, {3200, WH_END, OUT}, 0,   9635},
        {fdpwrite,          b, {IOV, 0, 60000},     0,   9635},     // none
        {fdread,            b, {IOV, 1, OUT},       1,   9635},
        {fdwrite,           b, {IOV, 1, OUT},       101, 12836},
        {fdwrite,           b, {IOV, 1, OUT},       1,   12837},
        // Emptied by one descriptor, it grows again by the other
        {fdfilestatsetsize, a, {0},                 0,   0},
        {fdwrite,           b, {IOV, 1, OUT},       402, 12838},
        {fdfilestatsetsize, b, {6},                 0,   6},
        {fdpwrite,          a, {IOV, 1, 9606},      301, 9607},
    };
    for (iz i = 0; i < countof(calls); i++) {
        u64 *args = calls[i].args;
        expect(price(t, calls[i].fn, calls[i].fd, args[0], args[1], args[2]),
               calls[i].fuel);
        expect(f->len, calls[i].size);
    }

    // Devices don't grow
    u32 null;
    mknode(os, "mount/null", FT_CHAR, {});
    expect(wopen(t, 3, "null", 0, 0, R_FILE, 0, &null), 0);
    i64 paid = t->w->spent;
    simplefd(t, fdfilestatsetsize, null, 1<<30, 0, 0);
    simplefd(t, fdallocate, null, 0, 1<<30, 0);
    simplefd(t, fdpwrite, null, IOV, 1, 1<<30);
    expect(t->w->spent - paid, 1);

    // A call that fails has paid, however much
    u64 max   = (u64)-1>>1;
    i64 most  = (i64)((max - (u64)f->len) >> 5);
    i64 spent = t->w->spent;
    expect(simplefd(t, fdfilestatsetsize, b, max, 0, 0), E_FBIG);
    expect(t->w->spent - spent, most);
    expect(simplefd(t, fdallocate, b, 1, max-1, 0), E_FBIG);
    expect(t->w->spent - spent, 2*most);
    expect(simplefd(t, fdpwrite, b, IOV, 1, max), E_FBIG);
    expect(t->w->spent - spent, 3*most + 1);

    // Any calls in any order, through both: the same as if each asked for
    // the file's size and its own position. Half the time a debugger has
    // made the fuel unlimited
    u64 rng = 1;
    for (i32 i = 0; i < 100000; i++) {
        Fd   *d      = t->w->fds + (roll(&rng, 2) ? a : b);
        Open *h      = gethandle(os, d->h);
        u32   fd     = (u32)(d - t->w->fds);
        u32   off    = roll(&rng, 20000);
        i64   to     = 0;           // the least size, but for its bytes
        i64   iovecs = 0;
        Impl  fn     = 0;
        u64   x[3]   = {IOV, 1, OUT};
        switch (roll(&rng, 12)) {
        case 0: case 1:
            fn     = fdfilestatsetsize;
            x[0]   = off;
            to     = off;
            break;
        case 2:
            fn     = fdallocate;
            x[0]   = off;
            x[1]   = 100;
            to     = off + 100;
            break;
        case 3: case 4:
            fn     = fdpwrite;
            x[2]   = off;
            to     = d->flags&FDF_APPEND ? 0 : off;
            iovecs = 1;
            break;
        case 5: case 6: case 7:
            fn     = fdwrite;
            to     = d->flags&FDF_APPEND ? 0 : h->pos;
            iovecs = 1;
            break;
        case 8:
            fn     = fdread;
            iovecs = 1;
            break;
        case 9:
            fn     = fdseek;
            x[0]   = off;
            x[1]   = f->len<30000 ? roll(&rng, 2)*WH_END : (u32)WH_SET;
            break;
        case 10:
            fn     = fdfdstatsetflags;
            x[0]   = roll(&rng, 2) * FDF_APPEND;
            break;
        case 11:
            t->w->unlimited = roll(&rng, 2);
            if (off%4 == 0) {
                u64 renumber[] = {a, b};
                u32 oflags     = off%8 ? 0 : (u32)OF_TRUNC;
                expect(call(t, fdrenumber, renumber), 0);
                expect(wopen(t, 3, "grow", 0, oflags, R_FILE, 0, &a), 0);
            }
            continue;
        }
        i64 gap  = to>f->len && !t->w->unlimited ? to-f->len : 0;
        i64 fuel = price(t, fn, fd, x[0], x[1], x[2]);
        if (fuel != gap/32 + iovecs) {
            expect(fuel, gap/32 + iovecs);
            break;
        }
    }
    t->w->unlimited = 0;

    // But a descriptor remembers where the end was, to ask no more than it
    // must: here once, as it writes at the start, at the end, and then all
    // over the file. One write in ten seeks first, which counts as well
    expect(simplefd(t, fdfilestatsetsize, a, 5000, 0, 0), 0);
    expect(wclose(t, a), 0);
    expect(wopen(t, 3, "grow", 0, 0, R_FILE, 0, &a), 0);
    i32 asked = os->nasked;
    price(t, fdwrite, a, IOV, 1, OUT);
    for (u32 i = 0; i < 100; i++) {
        price(t, fdpwrite, a, IOV, 1, (u64)f->len);
    }
    expect(os->nasked - asked, 1);
    for (u32 i = 0; i < 100; i++) {
        if (i%10 == 0) {
            price(t, fdseek, a, i*50, WH_SET, OUT);
        }
        price(t, fdwrite, a, IOV, 1, OUT);
        price(t, fdpwrite, a, IOV, 1, i*77%5000);
    }
    expect(os->nasked - asked, 1+10);
    t->w->unlimited = 1;            // no more at all
    for (u32 i = 0; i < 100; i++) {
        price(t, fdpwrite, a, IOV, 1, i*600);
        price(t, fdfilestatsetsize, a, i*300, 0, 0);
    }
    expect(os->nasked - asked, 1+10);
    t->w->unlimited = 0;

    // A call that runs out of fuel has changed nothing, and pays once
    mkmount(os, "mount/many");
    Str grow = {dap_grow, countof(dap_grow)};
    i64 fuel = runfuel(t, grow, 1<<20).fuel;
    i64 free = runfuel(t, grow, SWASHM_FUELMAX).fuel;
    expect(fuel - free, 100+200+300+400+1000);
    for (i64 first = 0; first < fuel; first += 7) {
        expect(runfuel(t, grow, first).fuel, fuel);
    }

    // A stream may begin past its file's end. Two may be the same, as after
    // > out 2>&1, where one moves the other's position
    Options o = {};
    filestreams(t, &o);
    Open *s = os->opens;
    s[1].pos     = 3207;
    s[2]         = s[1];
    os->stdio[2] = os->stdio[1];
    t->w->epoch  = 0;               // as in a new Wasi
    restart(t, &o);
    expect(os->stdio[1]->len, 7);
    expect(price(t, fdwrite, 1, IOV, 1, OUT), 101);
    s[2].pos = s[1].pos;
    expect(price(t, fdwrite, 2, IOV, 1, OUT), 1);
    expect(price(t, fdseek, 1, 3200, WH_END, OUT), 0);
    s[2].pos = s[1].pos;
    expect(price(t, fdwrite, 2, IOV, 1, OUT), 101);
    expect(os->stdio[1]->len, 3207+2+3200+1);
}

// With APPEND, a write at an offset goes to the end too and leaves the
// position as it was. It leaves no gap, so pays for none.
static void testappend(Fixture *t)
{
    Mount   mounts[] = {{"/mount", "/", 0}};
    Options o        = {};
    o.mounts  = mounts;
    o.nmounts = countof(mounts);
    filestreams(t, &o);
    st32(t->m.base+IOV+0, BUF);
    st32(t->m.base+IOV+4, putstr(t, BUF, "text"));
    u32 fds[] = {1, 0};
    expect(wopen(t, 3, "file", 0, 0, R_FILE, 0, fds+1), 0);
    for (iz i = 0; i < countof(fds); i++) {
        u32   fd = fds[i];
        Open *h  = gethandle(t->os, t->w->fds[fd].h);
        expect(simplefd(t, fdfilestatsetsize, fds[1], 0, 0, 0), 0);
        h->node->len = 0;
        h->pos       = 1;
        expect(setflags(t, fd, FDF_APPEND), 0);
        expect(price(t, fdpwrite, fd, IOV, 1, 0), 1);
        expect(price(t, fdpwrite, fd, IOV, 1, 2), 1);
        expect(price(t, fdpwrite, fd, IOV, 1, 8+320), 1);
        expect(h->node->len, 12);
        expect(h->pos, 1);
        expect(setflags(t, fd, 0), 0);
        expect(price(t, fdpwrite, fd, IOV, 1, 0), 1);
        expect(h->node->len, 12);
        expect(price(t, fdpwrite, fd, IOV, 1, 12+320), 1+10);
        expect(h->node->len, 12+320+4);
    }

    // Not so a device, where the system decides
    u32 null;
    mknode(t->os, "mount/null", FT_CHAR, {});
    expect(wopen(t, 3, "null", 0, 0, R_FILE, FDF_APPEND, &null), 0);
    expect(price(t, fdpwrite, null, IOV, 1, 320), 1);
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
    poll[0] = BUF;                  // it keeps its beginning there
    poll[1] = BUF + 0x200;
    poll[2] = 2;
    expect(call(t, polloneoff, poll), 0);
    expect(ld32(t->m.base+OUT), 1);
    expect(ld64(t->m.base+BUF+0x200), 8);
    expect(ld16(t->m.base+BUF+0x208), E_INVAL);
    poll[2] = 0;
    expect(call(t, polloneoff, poll), E_INVAL);

    // Each subscription is paid for
    poll[2]     = 40;
    i64 charged = t->w->spent;
    expect(call(t, polloneoff, poll), 0);
    expect(t->w->spent - charged, 2*40);

    u64 code[] = {42};
    expect(call(t, procexit, code), 0);
    expect(t->w->exited, 1);
    expect(t->w->exitcode, 42);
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
        {{"swashm-wasi", "-s", "0", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-p", "x", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
        {{"swashm-wasi", "-p", "0", "x.wasm"}, 4, STATUS_FAIL, "usage:"},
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


static b32 jsonmatch(Json *want, Json *got)
{
    if (!got) {
        return 0;
    }
    switch (want->type) {
    case JSON_OBJECT:
        if (got->type != JSON_OBJECT) {
            return 0;
        }
        for (Json *m = want->child; m; m = m->next) {
            if (!jsonmatch(m, jsonget(got, m->key))) {
                return 0;
            }
        }
        return 1;
    case JSON_ARRAY: {
        if (got->type!=JSON_ARRAY || got->len!=want->len) {
            return 0;
        }
        Json *g = got->child;
        for (Json *w = want->child; w; w = w->next, g = g->next) {
            if (!jsonmatch(w, g)) {
                return 0;
            }
        }
        return 1;
    }
    case JSON_STRING: {
        Str w = want->str;
        if (got->type != JSON_STRING) {
            return 0;
        } else if (w.len && w[w.len-1]=='*') {
            w.len--;
            return got->str.len>=w.len && takehead(got->str, w.len)==w;
        }
        return got->str == w;
    }
    case JSON_NUMBER:
        return got->type==JSON_NUMBER && got->str==want->str;
    }
    return got->type == want->type;
}

static Str nextline(Str *s)
{
    iz  i = findbyte(*s, '\n');
    Str r = i<0 ? *s : takehead(*s, i);
    *s    = cuthead(*s, i<0 ? s->len : i+1);
    return r;
}

// The script's requests, framed.
static Str framescript(Arena *a, Str script)
{
    Out *o   = newout(a, 1<<12);
    i64  seq = 0;
    while (script.len) {
        Str line = nextline(&script);
        if (!line.len) {
            continue;
        }
        Out *body = newout(a, 256);
        put(body, "{\"seq\":");
        puti64(body, ++seq);
        put(body, ",\"type\":\"request\",");
        put(body, cuthead(line, 1));
        put(o, "Content-Length: ");
        puti64(o, body->len);
        put(o, "\r\n\r\n");
        put(o, outstr(body));
    }
    return outstr(o);
}

static void dapexpect(Fixture *t, Arena a, DapRun *r, Str name, Str want,
                      i32 line)
{
    i32 at = 0;
    while (want.len) {
        Str w = nextline(&want);
        if (!w.len) {
            continue;
        }
        b32 none = w[0] == '!';     // no message after the last match
        w = cuthead(w, none);
        Json *wj = jsonparse(&a, w);
        if (!wj) {
            fprintf(stderr, "main_test.cpp:%d: bad expectation: %.*s\n",
                    line, (int)w.len, w.cdata);
            failures++;
            return;
        }
        if (none) {
            for (i32 i = at; i < r->nmsgs; i++) {
                if (jsonmatch(wj, r->msgs[i])) {
                    fprintf(stderr, "main_test.cpp:%d: %.*s: unwanted "
                            "message %.*s\n", line, (int)name.len,
                            name.cdata, (int)w.len, w.cdata);
                    failures++;
                    return;
                }
            }
            continue;
        }
        for (; at<r->nmsgs && !jsonmatch(wj, r->msgs[at]); at++) {}
        if (at == r->nmsgs) {
            Str out = {t->os->output, t->os->outlen};
            fprintf(stderr, "main_test.cpp:%d: %.*s: no message %.*s "
                    "after the last match in:\n%.*s\n", line,
                    (int)name.len, name.cdata, (int)w.len, w.cdata,
                    (int)out.len, out.cdata);
            failures++;
            return;
        }
        at++;
    }
}

static void dapcheck(Fixture *t, Str name, Str opts, Str script, Str want,
                     i64 status, i32 line)
{
    Arena   a = t->w->scratch;
    DapRun *r = rundap(t, &a, opts, framescript(&a, script));
    check(r->status, status, line, "status");
    check(r->bad, 0, line, "framing");
    dapexpect(t, a, r, name, want, line);
}

#define dap(name, opts, script, want) \
    dapcheck(t, name, opts, script, want, 0, __LINE__)

// A program that traps with 65,535 operands, which fill the frame:
//   (func $many (result i32 ... x255) i32.const 0 ... i32.const 254)
//   (func (export "_start") call $many ... x257 unreachable)
// but that each constant is less the 64s in it, for a byte each.
static Str fullwasm(Arena *a)
{
    Out *o = newout(a, 1<<11);
    put(o, "\0asm\1\0\0\0" "\x01\x87\x02\x02" "\x60\0\xff\x01");
    for (i32 i = 0; i < 255; i++) {
        putbyte(o, 0x7f);
    }
    put(o, "\x60\0\0" "\x03\x03\x02\0\x01" "\x07\x0a\x01\x06_start\0\x01");
    put(o, "\x0a\x8a\x08\x02" "\x80\x04\0");
    for (i32 i = 0; i < 255; i++) {
        putbyte(o, 0x41);
        putbyte(o, (u8)(i%64));
    }
    put(o, "\x0b" "\x85\x04\0");
    for (i32 i = 0; i < 257; i++) {
        put(o, "\x10\0");
    }
    put(o, "\0\x0b");
    return outstr(o);
}

static void testdap(Fixture *t)
{
    dap("initialize", "",
        R"J({"command":"initialize","arguments":{"adapterID":"x"}})J",
        R"J({"seq":1,"type":"response","request_seq":1,"success":true,"command":"initialize","body":{"supportsConfigurationDoneRequest":true,"exceptionBreakpointFilters":[{"filter":"trap","default":true},{"filter":"throw","default":false},{"filter":"uncaught","default":true},{"filter":"fuel","default":true}]}})J");

    dap("launch errors", "", R"J(
{"command":"launch","arguments":{}}
{"command":"launch","arguments":{"program":"prog/none.wasm"}}
{"command":"launch","arguments":{"program":"prog/in.txt"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","args":[1]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":["/nonesuch"]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","env":{"A":1}}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","fuel":-1}}
{"command":"launch","arguments":{"program":"prog/calc.wasm\u0000.txt"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","stdin":"prog/in.txt\u0000x"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","args":["a","b\u0000"]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":["prog","pr\u0000og::x"]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":[{"host":"prog","guest":"\u0000"}]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","env":{"A":"\u0000"}}}
{"command":"launch","arguments":{"program":["prog/calc.wasm"]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","stdin":["prog/in.txt"]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","args":"a b"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":"prog"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","env":"A=1"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","noDebug":"false"}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","stopOnEntry":1}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":[{"host":"prog","readOnly":"true"}]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":[{"host":"prog","readOnly":1}]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":[{"host":"prog","readonly":true}]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm","mounts":[{"host":["prog"]}]}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"bogus"}
{"command":"launch","arguments":{"program":"prog/calc.wasm","args":null,"mounts":[{"host":"prog","guest":null,"readOnly":null},{"host":"prog","readOnly":true}],"env":null,"stdin":null,"stopOnEntry":false}}
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
)J", R"J(
{"request_seq":1,"success":false,"message":"launch: no program"}
{"request_seq":2,"success":false,"message":"launch: cannot read prog/none.wasm"}
{"request_seq":3,"success":false,"message":"launch: prog/in.txt: *"}
{"request_seq":4,"success":false,"message":"launch: args holds a non-string"}
{"request_seq":5,"success":false,"message":"launch: cannot mount /nonesuch"}
{"request_seq":6,"success":false,"message":"launch: env values are strings or null"}
{"request_seq":7,"success":false,"message":"launch: fuel is a non-negative integer"}
{"request_seq":8,"success":false,"message":"launch: a path or an argument holds a NUL"}
{"request_seq":9,"success":false,"message":"launch: a path or an argument holds a NUL"}
{"request_seq":10,"success":false,"message":"launch: a path or an argument holds a NUL"}
{"request_seq":11,"success":false,"message":"launch: a path or an argument holds a NUL"}
{"request_seq":12,"success":false,"message":"launch: a path or an argument holds a NUL"}
{"request_seq":13,"success":false,"message":"launch: env holds an invalid variable"}
{"request_seq":14,"success":false,"message":"launch: program is not a string"}
{"request_seq":15,"success":false,"message":"launch: stdin is not a string"}
{"request_seq":16,"success":false,"message":"launch: args is not an array"}
{"request_seq":17,"success":false,"message":"launch: mounts is not an array"}
{"request_seq":18,"success":false,"message":"launch: env is not an object"}
{"request_seq":19,"success":false,"message":"launch: noDebug is not true or false"}
{"request_seq":20,"success":false,"message":"launch: stopOnEntry is not true or false"}
{"request_seq":21,"success":false,"message":"launch: a mount takes host and guest, *"}
{"request_seq":22,"success":false,"message":"launch: a mount takes host and guest, *"}
{"request_seq":23,"success":false,"message":"launch: a mount takes host and guest, *"}
{"request_seq":24,"success":false,"message":"launch: a mount takes host and guest, *"}
{"request_seq":25,"success":false,"command":"configurationDone"}
{"request_seq":26,"success":false,"message":"not stopped"}
{"request_seq":27,"success":false,"message":"unsupported request"}
{"request_seq":28,"success":true}
{"type":"event","event":"initialized"}
{"request_seq":29,"success":false,"message":"launch: already launched"}
)J");

    dap("run", "", R"J(
{"command":"initialize","arguments":{}}
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"configurationDone"}
{"command":"threads"}
)J", R"J(
{"command":"launch","success":true}
{"event":"initialized"}
{"command":"configurationDone","success":true}
{"command":"threads","body":{"threads":[{"id":1,"name":"main"}]}}
{"event":"output","body":{"category":"stdout","output":"hello\n"}}
{"event":"exited","body":{"exitCode":0}}
{"event":"terminated"}
)J");

    dap("command line", "-f 1000000 --dap prog/calc.wasm a b", R"J(
{"command":"launch","arguments":{"stopOnEntry":true}}
{"command":"configurationDone"}
{"command":"variables","arguments":{"variablesReference":4}}
{"command":"evaluate","arguments":{"expression":"fuel"}}
{"command":"disconnect"}
)J", R"J(
{"event":"stopped","body":{"reason":"entry","threadId":1}}
{"command":"variables","body":{"variables":[{"name":"fuel","value":"99998*"}]}}
{"command":"evaluate","body":{"result":"99998*"}}
{"command":"disconnect","success":true}
)J");

    dap("arguments, the command line's", "--dap prog/args.wasm a b", R"J(
{"command":"launch","arguments":{}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"output":"prog/args.wasm\u0000a\u0000b\u0000"}}
)J");

    dap("arguments, launch's", "--dap prog/args.wasm a b", R"J(
{"command":"launch","arguments":{"args":["x"]}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"output":"prog/args.wasm\u0000x\u0000"}}
)J");

    dap("arguments, another program's", "--dap prog/calc.wasm a b", R"J(
{"command":"launch","arguments":{"program":"prog/args.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"output":"prog/args.wasm\u0000"}}
)J");

    dap("entry", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","stopOnEntry":true}}
{"command":"configurationDone"}
{"command":"threads"}
{"command":"stackTrace","arguments":{"threadId":1}}
{"command":"continue","arguments":{"threadId":1}}
)J", R"J(
{"event":"stopped","body":{"reason":"entry","threadId":1,"allThreadsStopped":true}}
{"command":"threads","success":true}
{"command":"stackTrace","body":{"stackFrames":[{"id":1,"name":"$_start","source":{"name":"calc.wasm.wat","sourceReference":1},"line":33,"column":1,"instructionPointerReference":"0xa3"}],"totalFrames":1}}
{"command":"continue","body":{"allThreadsContinued":true}}
{"event":"output","body":{"output":"hello\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("function breakpoints", "", R"J(
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"square"}]}}
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"square"},{"name":"$sum"},{"name":"func[3]"},{"name":"fd_write"},{"name":"nope"},{"name":"_start"},{"name":"2"},{"name":"func[9]"},{"name":"sum","condition":"1"}]}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"square"}]}}
{"command":"continue"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"continue"}
{"command":"continue"}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[]}}
{"command":"continue"}
)J", R"J(
{"command":"setFunctionBreakpoints","body":{"breakpoints":[{"id":1,"verified":false,"message":"no program yet"}]}}
{"command":"setFunctionBreakpoints","body":{"breakpoints":[{"id":2,"verified":true,"line":5,"instructionReference":"0x75"},{"id":3,"verified":true,"line":11,"instructionReference":"0x7f"},{"id":4,"verified":true,"line":33},{"id":5,"verified":false,"message":"an import, not in Wasm"},{"id":6,"verified":false,"message":"no such function"},{"id":7,"verified":true,"line":33},{"id":8,"verified":true,"line":11},{"id":9,"verified":false,"message":"no such function"},{"id":10,"verified":false,"message":"no conditions"}]}}
{"event":"stopped","body":{"reason":"breakpoint","hitBreakpointIds":[4,7]}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$_start"}]}}
{"event":"stopped","body":{"reason":"breakpoint","hitBreakpointIds":[11]}}
{"command":"stackTrace","body":{"stackFrames":[{"id":1,"name":"$square","line":5}],"totalFrames":3}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"setFunctionBreakpoints","body":{"breakpoints":[]}}
{"event":"exited","body":{"exitCode":0}}
{"command":"continue","success":false,"message":"not stopped"}
)J");

    dap("line breakpoints", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":1},{"line":9},{"line":20},{"line":999},{"line":5,"logMessage":"x"}]}}
{"command":"setBreakpoints","arguments":{"source":{"path":"/src/calc.c"},"breakpoints":[{"line":3}]}}
{"command":"setBreakpoints","arguments":{"source":{"name":"calc.wasm.wat"},"breakpoints":[{"line":20}]}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"continue"}
{"command":"continue"}
{"command":"continue"}
{"command":"continue"}
)J", R"J(
{"command":"setBreakpoints","body":{"breakpoints":[{"verified":true,"line":5,"instructionReference":"0x75"},{"verified":true,"line":11,"instructionReference":"0x7f"},{"verified":true,"line":20,"instructionReference":"0x90"},{"verified":false,"message":"no instruction there runs"},{"verified":false,"message":"no conditions or log points"}]}}
{"command":"setBreakpoints","body":{"breakpoints":[{"verified":false,"message":"not swashm-wasi's listing"}]}}
{"command":"setBreakpoints","body":{"breakpoints":[{"verified":true,"line":20}]}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$sum","line":20,"instructionPointerReference":"0x90"},{"name":"$_start"}],"totalFrames":2}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("instruction breakpoints", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setInstructionBreakpoints","arguments":{"breakpoints":[{"instructionReference":"0x76"},{"instructionReference":"0x70","offset":32},{"instructionReference":"x"},{"instructionReference":"0x100000"}]}}
{"command":"configurationDone"}
{"command":"stackTrace","arguments":{"levels":1}}
)J", R"J(
{"command":"setInstructionBreakpoints","body":{"breakpoints":[{"verified":true,"instructionReference":"0x77","line":6},{"verified":true,"instructionReference":"0x90"},{"verified":false},{"verified":false}]}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$square","instructionPointerReference":"0x77"}]}}
)J");

    dap("next", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":19}]}}
{"command":"configurationDone"}
{"command":"next","arguments":{"threadId":1,"granularity":"instruction"}}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[]}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"next","success":true}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$sum","line":20}],"totalFrames":2}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("stepIn and stepOut", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":19}]}}
{"command":"configurationDone"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[]}}
{"command":"stepIn"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"stepIn"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"stepOut"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"stepOut"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"stepOut"}
)J", R"J(
{"event":"stopped","body":{"reason":"breakpoint"}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$square","line":5}],"totalFrames":3}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$square","line":6}],"totalFrames":3}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$sum","line":20}],"totalFrames":2}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$_start","line":47}],"totalFrames":1}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("views", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":20}]}}
{"command":"configurationDone"}
{"command":"continue"}
{"command":"scopes","arguments":{"frameId":1}}
{"command":"variables","arguments":{"variablesReference":1}}
{"command":"variables","arguments":{"variablesReference":2}}
{"command":"variables","arguments":{"variablesReference":3}}
{"command":"variables","arguments":{"variablesReference":1,"start":1,"count":1}}
{"command":"scopes","arguments":{"frameId":2}}
{"command":"variables","arguments":{"variablesReference":6}}
{"command":"scopes","arguments":{"frameId":3}}
{"command":"variables","arguments":{"variablesReference":99}}
{"command":"readMemory","arguments":{"memoryReference":"mem0","offset":16,"count":6}}
{"command":"readMemory","arguments":{"memoryReference":"mem0","offset":65534,"count":4}}
{"command":"readMemory","arguments":{"memoryReference":"mem1","count":4}}
{"command":"evaluate","arguments":{"expression":"1+1"}}
{"command":"exceptionInfo","arguments":{"threadId":1}}
{"command":"disconnect"}
)J", R"J(
{"command":"scopes","body":{"scopes":[{"name":"Locals","variablesReference":1,"namedVariables":3},{"name":"Stack","variablesReference":2},{"name":"Globals","variablesReference":3},{"name":"Fuel","variablesReference":4}]}}
{"command":"variables","body":{"variables":[{"name":"$n","value":"4 (0x00000004)","type":"i32"},{"name":"$i","value":"1 (0x00000001)"},{"name":"$acc","value":"0 (0x00000000)"}]}}
{"command":"variables","body":{"variables":[{"name":"0","value":"0 (0x00000000)"},{"name":"1","value":"1 (0x00000001)"}]}}
{"command":"variables","body":{"variables":[{"name":"$total \"total\"","value":"0 (0x00000000)","type":"i32"},{"name":"memory 0","value":"1 pages","memoryReference":"mem0"}]}}
{"command":"variables","body":{"variables":[{"name":"$i"}]}}
{"command":"scopes","body":{"scopes":[{"variablesReference":5},{"variablesReference":6},{"variablesReference":7},{"variablesReference":8}]}}
{"command":"variables","body":{"variables":[]}}
{"command":"scopes","success":false,"message":"no such frame"}
{"command":"variables","success":false}
{"command":"readMemory","body":{"address":"0x10","unreadableBytes":0,"data":"aGVsbG8K"}}
{"command":"readMemory","body":{"unreadableBytes":2,"data":"AAA="}}
{"command":"readMemory","success":false}
{"command":"evaluate","success":false}
{"command":"exceptionInfo","success":false,"message":"not stopped at an exception"}
{"command":"disconnect","success":true}
)J");

    dap("listing", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"source","arguments":{"source":{"sourceReference":1}}}
{"command":"source","arguments":{"sourceReference":2}}
{"command":"disassemble","arguments":{"memoryReference":"0x75","instructionOffset":-1,"instructionCount":3}}
{"command":"disassemble","arguments":{"memoryReference":"0x7f","offset":0,"instructionCount":2}}
)J", R"J(
{"command":"source","body":{"content":";; calc.wasm: its code, an instruction a line (swashm-wasi --dap)\n(import \"wasi_snapshot_preview1\" \"fd_write\" (func $fd_write (;0;) (param i32 i32 i32 i32) (result i32)))\n\n(func $square (;1;) (param i32) (result i32)\n  local.get $x\n  local.get $x\n  i32.mul\nend)\n\n(func $sum (;2;) (param i32) (result i32)\n  block\n    loop\n      local.get $i\n*"}}
{"command":"source","success":true}
{"command":"source","success":false}
{"command":"disassemble","body":{"instructions":[{"address":"0x74","presentationHint":"invalid"},{"address":"0x75","instructionBytes":"20 00","instruction":"local.get $x","symbol":"$square","line":5},{"address":"0x77","instruction":"local.get $x"}]}}
{"command":"disassemble","body":{"instructions":[{"address":"0x7f","instruction":"block","symbol":"$sum"},{"address":"0x81","instruction":"loop"}]}}
)J");

    dap("casts", "", R"J(
{"command":"launch","arguments":{"program":"prog/casts.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"disassemble","arguments":{"memoryReference":"0x33","instructionCount":1}}
)J", R"J(
{"command":"source","body":{"content":";; casts.wasm: its code, an instruction a line (swashm-wasi --dap)\n\n(func $casts (;0;) (param anyref) (result anyref)\n  local.get $x\n  ref.test (ref 0)\n  drop\n  local.get $x\n  ref.test (ref null 0)\n  drop\n  local.get $x\n  ref.cast (ref null eq)\n  drop\n  local.get $x\n  br_on_cast 0 (ref null any) (ref null 0)\n  br_on_cast 0 (ref any) (ref eq)\n  drop\n  local.get $x\n  br_on_cast_fail 0 (ref null any) (ref i31)\n  drop\n  local.get $x\n  ref.cast (ref struct)\nend)\n*"}}
{"command":"disassemble","body":{"instructions":[{"instructionBytes":"fb 15 00","instruction":"ref.test (ref null 0)"}]}}
)J");

    dap("values", "", R"J(
{"command":"launch","arguments":{"program":"prog/values.wasm"}}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"show"}]}}
{"command":"configurationDone"}
{"command":"variables","arguments":{"variablesReference":1}}
{"command":"variables","arguments":{"variablesReference":3}}
{"command":"stepOut"}
{"command":"next"}
{"command":"next"}
{"command":"next"}
{"command":"next"}
{"command":"variables","arguments":{"variablesReference":2}}
)J", R"J(
{"command":"variables","body":{"variables":[{"name":"$a","value":"-5 (0xfffffffb)","type":"i32"},{"name":"$b","value":"4886718345 (0x0000000123456789)","type":"i64"},{"name":"$c","value":"0.100000001 (0x3dcccccd)","type":"f32"},{"name":"$d","value":"-1e+300 (0xfe37e43c8800759c)","type":"f64"},{"name":"$e","value":"i32x4 0x00000001 0x00000002 0x00000003 0xffffffff","type":"v128"},{"name":"$f","value":"$show","type":"funcref"},{"name":"$g","value":"null","type":"externref"}]}}
{"command":"variables","body":{"variables":[{"name":"$pi","value":"3.14159265358979 (0x400921fb54442d18)","type":"f64"},{"name":"$big","value":"-1 (0xffffffffffffffff)","type":"i64"},{"name":"memory 0"}]}}
{"command":"variables","body":{"variables":[{"value":"nan (0x7fc00000)"},{"value":"inf (0x7ff0000000000000)"},{"value":"1e-7 (0x3e7ad7f29abcaf48)"},{"value":"123456.5 (0x40fe240800000000)"}]}}
)J");

    dap("immediates", "", R"J(
{"command":"launch","arguments":{"program":"prog/ops.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
)J", R"J(
{"command":"source","body":{"content":";; ops.wasm: its code, an instruction a line (swashm-wasi --dap)\n\n(func $g (;0;) (param i32) (result i64 f32)\n  unreachable\nend)\n\n(func $_start (;1;)\nend)\n\n(func $ops (;2;)\n  block (type 5)\n    unreachable\n  end\n  loop (result v128)\n    unreachable\n  end\n  unreachable\n  if (result (ref null 1))\n    unreachable\n  else\n    unreachable\n  end\n  block (result i32)\n    try_table (result (ref struct)) (catch 0 0) (catch_all 1)\n      unreachable\n    end\n    unreachable\n  end\n  block (result exnref)\n    try_table (catch_all_ref 0)\n    end\n    unreachable\n  end\n  unreachable\n  br_table 0 0 0\n  select (result exnref)\n  unreachable\n  global.set 0\n  ref.null extern\n  table.set 1\n  table.copy 0 0\n  i32.load\n  i32.load 1 offset=4 align=1\n  unreachable\n  v128.load64_lane 1 offset=16 1\n  i16x8.extract_lane_u 7\n  unreachable\n  i8x16.shuffle 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 31\n  v128.const i32x4 0x00000001 0x00000002 0x00000003 0xffffffff\n  i64.const -9223372036854775808\n  unreachable\n  call_ref 0\n  unreachable\n  return_call $_start\nend)\n\n(func $more (;3;) (result f64)\n  unreachable\n  memory.copy 1 0\n  memory.fill 1\n  data.drop 0\n  elem.drop 0\n  struct.set 1 1\n  array.new_fixed 2 2\n  unreachable\n  array.new_data 2 0\n  unreachable\n  array.copy 2 2\n  br_on_null 0\n  unreachable\n  throw 0\n  f32.const 0.100000001\n  f32.const 3.40282347e+38\n  f64.const 0.1\n  f64.const -1e+22\n  f64.const 0.3 (;0x3fd3333333333334;)\n  f64.const 1.79769313486232e+308 (;0x7fefffffffffffff;)\n  f64.const 4.94065645841247e-324 (;0x0000000000000001;)\n  unreachable\nend)"}}
)J");

    dap("operand order", "", R"J(
{"command":"launch","arguments":{"program":"prog/order.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
)J", R"J(
{"command":"source","body":{"content":";; order.wasm: its code, an instruction a line (swashm-wasi --dap)\n\n(func $_start (;0;)\n  i32.const 0\n  i32.const 0\n  i32.const 3\n  memory.init 1 2\n  i32.const 0\n  i32.const 0\n  i32.const 0\n  table.init 1 2\n  i32.const 0\n  call_indirect 1 (type 1)\n  drop\n  i32.const 0\n  return_call_indirect 1 (type 0)\nend)"}}
)J");

    dap("long signatures", "", R"J(
{"command":"launch","arguments":{"program":"prog/sigs.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
)J", R"J(
{"command":"source","body":{"content":";; sigs.wasm: its code, an instruction a line (swashm-wasi --dap)\n(import \"\" \"\" (func (;0;) (param i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32) (result i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 ...)))\n\n(func $g (;1;) (param i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32) (result i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 ...)\n  unreachable\nend)\n\n(func (;2;)\nend)"}}
)J");

    dap("NaN payloads", "", R"J(
{"command":"launch","arguments":{"program":"prog/nans.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"configurationDone"}
{"command":"variables","arguments":{"variablesReference":1}}
{"command":"variables","arguments":{"variablesReference":2}}
)J", R"J(
{"command":"source","body":{"content":";; nans.wasm: its code, an instruction a line (swashm-wasi --dap)\n\n(func $show (;0;) (param f32 f32 f64 f64)\n  local.get $b\n  local.get $d\n  throw 0\nend)\n\n(func $_start (;1;)\n  f32.const nan\n  f32.const -nan:0x200001\n  f64.const -nan\n  f64.const nan:0xfffffffffffff\n  call $show\nend)"}}
{"event":"stopped","body":{"description":"exception thrown, uncaught: -nan:0x200001 (0xffa00001), nan:0xfffffffffffff (0x7fffffffffffffff)"}}
{"command":"variables","body":{"variables":[{"name":"$a","value":"nan (0x7fc00000)"},{"name":"$b","value":"-nan:0x200001 (0xffa00001)"},{"name":"$c","value":"-nan (0xfff8000000000000)"},{"name":"$d","value":"nan:0xfffffffffffff (0x7fffffffffffffff)"}]}}
{"command":"variables","body":{"variables":[{"value":"-nan:0x200001 (0xffa00001)"},{"value":"nan:0xfffffffffffff (0x7fffffffffffffff)"}]}}
)J");

    dap("references", "", R"J(
{"command":"launch","arguments":{"program":"prog/refs.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"configurationDone"}
{"command":"variables","arguments":{"variablesReference":1}}
{"command":"variables","arguments":{"variablesReference":3}}
)J", R"J(
{"command":"source","body":{"content":";; refs.wasm: its code, an instruction a line (swashm-wasi --dap)\n(import \"wasi_snapshot_preview1\" \"sched_yield\" (func $sched_yield (;0;) (result i32)))\n\n(func $f (;1;) (param f64) (result f32)\n  f32.const 0\nend)\n\n(func (;2;) (param f64) (result f32)\n  f32.const 0\nend)\n\n(func $init (;3;)\n  ref.func $f\n  local.set $a\n  ref.func 2\n  local.set $b\n  ref.func 2\n  global.set $g\n  i32.const 7\n  struct.new 1\n  local.set $d\n  local.get $d\n  local.set $e\n  i32.const -3\n  ref.i31\n  local.set $h\n  local.get $e\n  extern.convert_any\n  local.set $i\n  local.get $h\n  extern.convert_any\n  local.set $j\n  ref.func $sched_yield\n  local.tee $k\n  call_ref 19\n  drop\n  block (result exnref)\n    try_table (catch_all_ref 0)\n      throw 1\n    end\n    unreachable\n  end\n  local.set $l\n  ref.func $f\n  i32.const 5\n  ref.i31\n  local.get $d\n  ref.as_non_null\n  throw 0\nend)\n\n(func (;4;)\nend)\n\n(func (;5;) (param nullref nullfuncref nullexternref nullexnref (ref none))\n  block (result nullexternref)\n    local.get 2\n  end\n  drop\nend)"}}
{"event":"stopped","body":{"description":"exception thrown, uncaught: $f, i31 5, ref 0x*"}}
{"command":"variables","body":{"variables":[{"name":"$a","value":"$f","type":"(ref null 0)"},{"name":"$b","value":"func[2]","type":"funcref"},{"name":"$c","value":"null","type":"(ref null 0)"},{"name":"$d","value":"ref 0x*","type":"(ref null 1)"},{"name":"$e","value":"ref 0x*","type":"anyref"},{"name":"$h","value":"i31 -3","type":"i31ref"},{"name":"$i","value":"ref 0x*","type":"externref"},{"name":"$j","value":"i31 -3","type":"externref"},{"name":"$k","value":"$sched_yield (host)","type":"(ref null 19)"},{"name":"$l","value":"ref 0x*","type":"exnref"}]}}
{"command":"variables","body":{"variables":[{"name":"$g","value":"func[2]","type":"(ref null 0)"}]}}
)J");

    // The same past a fuel stop before the first instruction, and one in the
    // WASI function. The input comes in chunks, as it does for "the entry
    // stop after a fuel stop", below
    t->os->inchunk = 1;
    dap("references after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/refs.wasm","fuel":0}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 27"}}
{"command":"continue"}
{"command":"stackTrace"}
{"command":"evaluate","arguments":{"expression":"fuel = 100"}}
{"command":"continue"}
{"command":"variables","arguments":{"variablesReference":1,"count":4}}
)J", R"J(
{"event":"stopped","body":{"description":"out of fuel: the next step needs 27"}}
{"event":"stopped","body":{"description":"out of fuel: the next step needs 1"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$sched_yield (host)"},{"name":"$init"}]}}
{"event":"stopped","body":{"description":"exception thrown, uncaught: $f, i31 5, ref 0x*"}}
{"command":"variables","body":{"variables":[{"value":"$f","type":"(ref null 0)"},{"value":"func[2]"},{"value":"null"},{"value":"ref 0x*","type":"(ref null 1)"}]}}
)J");
    t->os->inchunk = 0;

    dap("trap", "", R"J(
{"command":"launch","arguments":{"program":"prog/trap.wasm"}}
{"command":"configurationDone"}
{"command":"exceptionInfo","arguments":{"threadId":1}}
{"command":"stackTrace"}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"integer divide by zero"}}
{"command":"exceptionInfo","body":{"exceptionId":"trap","description":"integer divide by zero","breakMode":"always"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$inner"},{"name":"$outer"},{"name":"func[2]"}],"totalFrames":3}}
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: trap: integer divide by zero\n  #0 func 0 \"inner\" at offset 0x40\n*"}}
{"event":"exited","body":{"exitCode":134}}
{"event":"terminated"}
)J");

    dap("a deep stack", "", R"J(
{"command":"launch","arguments":{"program":"prog/deep.wasm"}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"stackTrace","arguments":{"startFrame":16382,"levels":9}}
{"command":"scopes","arguments":{"frameId":16383}}
{"command":"variables","arguments":{"variablesReference":65529}}
{"command":"variables","arguments":{"variablesReference":65530}}
{"command":"scopes","arguments":{"frameId":16384}}
{"command":"scopes","arguments":{"frameId":16385}}
{"command":"variables","arguments":{"variablesReference":65537}}
{"command":"scopes","arguments":{"frameId":4611686018427387904}}
{"command":"variables","arguments":{"variablesReference":9223372036854775807}}
)J", R"J(
{"event":"stopped","body":{"description":"call stack exhausted"}}
{"command":"stackTrace","body":{"totalFrames":16384}}
{"command":"stackTrace","body":{"stackFrames":[{"id":16383,"name":"$down"},{"id":16384,"name":"$_start"}],"totalFrames":16384}}
{"command":"scopes","body":{"scopes":[{"name":"Locals","variablesReference":65529},{"name":"Stack"},{"name":"Globals"},{"name":"Fuel"}]}}
{"command":"variables","body":{"variables":[{"name":"$n","value":"0 (0x00000000)"}]}}
{"command":"variables","body":{"variables":[]}}
{"command":"scopes","success":true}
{"command":"scopes","success":false,"message":"no such frame"}
{"command":"variables","success":false,"message":"no such variables"}
{"command":"scopes","success":false,"message":"no such frame"}
{"command":"variables","success":false,"message":"no such variables"}
)J");

    // Each view of a stack validates the function again, so one is enough
    Arena keep = t->w->scratch;
    mkmount(t->os, "prog");
    mknode(t->os, "prog/full.wasm", FT_REG, fullwasm(&t->w->scratch));
    nstackviews = 0;
    dap("a full operand stack", "", R"J(
{"command":"launch","arguments":{"program":"prog/full.wasm"}}
{"command":"configurationDone"}
{"command":"variables","arguments":{"variablesReference":2,"count":2}}
{"command":"variables","arguments":{"variablesReference":2,"start":65533,"count":9}}
{"command":"variables","arguments":{"variablesReference":2,"start":65535}}
{"command":"variables","arguments":{"variablesReference":2,"start":9223372036854775807,"count":9223372036854775807}}
{"command":"variables","arguments":{"variablesReference":1}}
)J", R"J(
{"event":"stopped","body":{"description":"unreachable"}}
{"command":"variables","body":{"variables":[{"name":"0","value":"0 (0x00000000)"},{"name":"1","value":"1 (0x00000001)"}]}}
{"command":"variables","body":{"variables":[{"name":"65533","value":"61 (0x0000003d)"},{"name":"65534","value":"62 (0x0000003e)","type":"i32"}]}}
{"command":"variables","body":{"variables":[]}}
{"command":"variables","body":{"variables":[]}}
{"command":"variables","body":{"variables":[]}}
)J");
    expect(nstackviews, 4);
    t->w->scratch = keep;

    dap("trap unfiltered", "", R"J(
{"command":"launch","arguments":{"program":"prog/trap.wasm"}}
{"command":"setExceptionBreakpoints","arguments":{"filters":[]}}
{"command":"configurationDone"}
)J", R"J(
{"command":"setExceptionBreakpoints","body":{"breakpoints":[]}}
{"event":"output","body":{"category":"stderr"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("exceptions", "", R"J(
{"command":"launch","arguments":{"program":"prog/throw.wasm"}}
{"command":"setExceptionBreakpoints","arguments":{"filters":["throw"],"filterOptions":[{"filterId":"uncaught"}]}}
{"command":"configurationDone"}
{"command":"exceptionInfo"}
{"command":"stackTrace"}
{"command":"continue"}
{"command":"exceptionInfo"}
{"command":"continue"}
)J", R"J(
{"command":"setExceptionBreakpoints","body":{"breakpoints":[{"verified":true},{"verified":true}]}}
{"event":"stopped","body":{"reason":"exception","description":"exception thrown: 7 (0x00000007)"}}
{"command":"exceptionInfo","body":{"exceptionId":"throw","breakMode":"always"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$thrower"},{"name":"$catcher"},{"name":"$_start"}]}}
{"event":"stopped","body":{"reason":"exception","description":"exception thrown, uncaught: 7 (0x00000007)"}}
{"command":"exceptionInfo","body":{"exceptionId":"uncaught","breakMode":"unhandled"}}
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: uncaught exception\n*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("uncaught only", "", R"J(
{"command":"launch","arguments":{"program":"prog/throw.wasm"}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"exception thrown, uncaught*"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$thrower"},{"name":"$_start"}]}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("fuel", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm","fuel":100}}
{"command":"configurationDone"}
{"command":"exceptionInfo"}
{"command":"variables","arguments":{"variablesReference":4}}
{"command":"evaluate","arguments":{"expression":"fuel = x"}}
{"command":"evaluate","arguments":{"expression":"fuel += 50"}}
{"command":"continue"}
{"command":"exceptionInfo"}
{"command":"setExceptionBreakpoints","arguments":{"filters":[]}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs *"}}
{"command":"exceptionInfo","body":{"exceptionId":"fuel"}}
{"command":"variables","body":{"variables":[{"name":"fuel"},{"name":"need"}]}}
{"command":"evaluate","success":false,"message":"fuel = N, fuel += N or fuel = unlimited"}
{"command":"evaluate","success":true}
{"event":"stopped","body":{"reason":"exception","description":"out of fuel*"}}
{"command":"exceptionInfo","body":{"exceptionId":"fuel"}}
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: out of fuel*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("refuel", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","fuel":10}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = unlimited"}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
{"command":"evaluate","body":{"result":"unlimited"}}
{"event":"output","body":{"output":"hello\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("refuel, a file that grows", "", R"J(
{"command":"launch","arguments":{"program":"prog/grow.wasm","mounts":["prog"],"stopOnEntry":true}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 500"}}
{"command":"continue"}
{"command":"exceptionInfo"}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"continue"}
{"command":"exceptionInfo"}
{"command":"evaluate","arguments":{"expression":"fuel = unlimited"}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"entry"}}
{"command":"evaluate","body":{"result":"500"}}
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs 302"}}
{"command":"exceptionInfo","body":{"exceptionId":"fuel"}}
{"command":"evaluate","body":{"result":"1000"}}
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs 1002"}}
{"command":"exceptionInfo","body":{"exceptionId":"fuel"}}
{"command":"evaluate","body":{"result":"unlimited"}}
!{"event":"stopped"}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, a file that grows", "", R"J(
{"command":"launch","arguments":{"program":"prog/grow.wasm","mounts":["prog"],"noDebug":true,"fuel":1000}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"output":"swashm-wasi: out of fuel (the next step needs 402)\n*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("pause", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm"}}
{"command":"configurationDone"}
{"command":"pause","arguments":{"threadId":1}}
{"command":"stackTrace"}
{"command":"pause","arguments":{"threadId":1}}
{"command":"next"}
{"command":"terminate"}
)J", R"J(
{"command":"configurationDone","success":true}
{"command":"pause","success":true}
{"event":"stopped","body":{"reason":"pause"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"func[0]"}]}}
{"command":"pause","success":true}
{"event":"stopped","body":{"reason":"step"}}
{"command":"terminate","success":true}
{"event":"exited","body":{"exitCode":130}}
{"event":"terminated"}
)J");

    dap("pause before running", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm"}}
{"command":"pause"}
{"command":"configurationDone"}
{"command":"disconnect"}
)J", R"J(
{"command":"pause","success":true}
{"event":"stopped","body":{"reason":"pause"}}
{"command":"disconnect","success":true}
)J");

    dap("disconnect while running", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm"}}
{"command":"configurationDone"}
{"command":"disconnect"}
{"command":"threads"}
)J", R"J(
{"command":"configurationDone","success":true}
{"command":"disconnect","success":true}
)J");

    dap("input ends at a stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","stopOnEntry":true}}
{"command":"configurationDone"}
)J", R"J(
{"event":"stopped","body":{"reason":"entry"}}
)J");

    dap("stdio", "", R"J(
{"command":"launch","arguments":{"program":"prog/echo.wasm","stdin":"prog/in.txt"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stdout","output":"caf"}}
{"event":"output","body":{"category":"stdout","output":"\u00e9 \ufffd\n"}}
{"event":"output","body":{"category":"stdout","output":"in"}}
{"event":"output","body":{"category":"stderr","output":" \ufffd\n"}}
{"event":"output","body":{"category":"stdout","output":"\ufffd\ufffd"}}
{"event":"exited","body":{"exitCode":3}}
)J");

    dap("other calls on stdio", "", R"J(
{"command":"launch","arguments":{"program":"prog/stdio.wasm","stdin":"prog/in.txt"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":0}}
)J");

    // The same without a stdin, which is at its end then, so ready
    dap("other calls on no stdin", "", R"J(
{"command":"launch","arguments":{"program":"prog/stdio.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":0}}
)J");

    t->os->npolls = 0;
    u64 then      = t->os->clock;
    dap("a sleep", "", R"J(
{"command":"launch","arguments":{"program":"prog/nap.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":1}}
)J");
    expect(since(t->os, then), 50);
    expect(t->os->npolls, 1);       // in one wait

    dap("no stdin", "", R"J(
{"command":"launch","arguments":{"program":"prog/echo.wasm","stdin":"prog/none"}}
{"command":"launch","arguments":{"program":"prog/echo.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"command":"launch","success":false,"message":"launch: cannot read stdin prog/none"}
{"event":"output","body":{"output":"caf"}}
{"event":"exited","body":{"exitCode":3}}
)J");

    dap("start function", "", R"J(
{"command":"launch","arguments":{"program":"prog/start.wasm","stopOnEntry":true}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"entry"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$init"}],"totalFrames":1}}
{"event":"output","body":{"output":"start\n"}}
{"event":"exited","body":{"exitCode":9}}
)J");

    // Out of fuel before the first instruction: what was to stop there or
    // after it still does. In chunks, or the requests behind a continue
    // would pause the program at its first site, whatever is armed
    t->os->inchunk = 1;
    dap("the entry stop after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/start.wasm","fuel":0,"stopOnEntry":true}}
{"command":"configurationDone"}
{"command":"scopes","arguments":{"frameId":1}}
{"command":"readMemory","arguments":{"memoryReference":"mem0","offset":8,"count":6}}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"continue"}
{"command":"stackTrace"}
{"command":"continue"}
{"command":"threads"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"out of fuel*"}}
{"command":"scopes","body":{"scopes":[{"name":"Globals"},{"name":"Fuel"}]}}
{"command":"readMemory","body":{"data":"c3RhcnQK"}}
{"event":"stopped","body":{"reason":"entry"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$init","line":6}],"totalFrames":1}}
!{"event":"stopped"}
{"event":"output","body":{"output":"start\n"}}
{"event":"exited","body":{"exitCode":9}}
)J");

    dap("a breakpoint after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/start.wasm","fuel":0}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":11}]}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"continue"}
{"command":"stackTrace"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$init","line":11}]}}
)J");

    dap("next after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/start.wasm","fuel":0}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"next"}
{"command":"stackTrace"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$init","line":6}]}}
)J");

    dap("stepIn after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","fuel":0}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"stepIn"}
{"command":"stackTrace"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$_start","line":33}]}}
)J");

    dap("stepOut after a fuel stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","fuel":0}}
{"command":"configurationDone"}
{"command":"evaluate","arguments":{"expression":"fuel = 1000"}}
{"command":"stepOut"}
{"command":"threads"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
!{"event":"stopped"}
{"event":"output","body":{"output":"hello\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");
    t->os->inchunk = 0;

    dap("noDebug", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","noDebug":true,"stopOnEntry":true}}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"square"}]}}
{"command":"configurationDone"}
)J", R"J(
{"command":"setFunctionBreakpoints","body":{"breakpoints":[{"verified":false}]}}
{"event":"output","body":{"output":"hello\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("renumbered stdio", "", R"J(
{"command":"launch","arguments":{"program":"prog/renum.wasm","mounts":["prog"]}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stdout","output":"x\n"}}
{"event":"output","body":{"category":"stderr","output":"e\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    mkmount(t->os, "win\\dir");
    dap("mounts", "-d win\\dir --dap", R"J(
{"command":"launch","arguments":{"program":"prog/mounts.wasm","mounts":["::a"]}}
{"command":"launch","arguments":{"program":"prog/mounts.wasm","mounts":[{"guest":"a"}]}}
{"command":"launch","arguments":{"program":"prog/mounts.wasm","mounts":["win\\dir","win\\dir::a\\b",{"host":"win\\dir"},{"host":"win\\dir","guest":"c\\d"}]}}
{"command":"configurationDone"}
)J", R"J(
{"command":"launch","success":false,"message":"launch: a mount needs a host directory"}
{"command":"launch","success":false,"message":"launch: a mount needs a host directory"}
{"command":"launch","success":true}
{"event":"output","body":{"output":"win/dir\n"}}
{"event":"output","body":{"output":"win/dir\n"}}
{"event":"output","body":{"output":"a\\b\n"}}
{"event":"output","body":{"output":"win/dir\n"}}
{"event":"output","body":{"output":"c\\d\n"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("a read-only mount", "", R"J(
{"command":"launch","arguments":{"program":"prog/create.wasm","mounts":[{"host":"prog","readOnly":true}]}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":69}}
)J");

    dap("a read-write mount", "", R"J(
{"command":"launch","arguments":{"program":"prog/create.wasm","mounts":[{"host":"prog","readOnly":false}]}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("a sequence across an event", "", R"J(
{"command":"launch","arguments":{"program":"prog/split.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stdout","output":"aaaa*"}}
{"event":"output","body":{"category":"stdout","output":"\u20ac"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("names shown", "", R"J(
{"command":"launch","arguments":{"program":"prog/names.wasm"}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":6},{"line":8},{"line":4}]}}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"},{"name":"bad\nname"},{"name":""}]}}
{"command":"configurationDone"}
{"command":"continue"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"continue"}
)J", R"J(
{"command":"source","body":{"content":";; names.wasm: its code, an instruction a line (swashm-wasi --dap)\n\n(func $bad?name (;0;) (result i32)\n  i32.const 1\n  return\n*"}}
{"command":"setBreakpoints","body":{"breakpoints":[{"verified":false,"message":"no instruction there runs"},{"verified":false},{"verified":true,"line":4}]}}
{"command":"setFunctionBreakpoints","body":{"breakpoints":[{"verified":true,"line":12},{"verified":true,"line":4},{"verified":true,"line":12}]}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx..."}]}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, stopped by requests", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm","noDebug":true}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"pause"}
{"command":"threads"}
{"command":"disconnect"}
)J", R"J(
{"command":"configurationDone","success":true}
{"command":"stackTrace","success":false,"message":"not stopped"}
{"command":"pause","success":false,"message":"pause: running without debugging"}
{"command":"threads","success":true}
{"command":"disconnect","success":true}
)J");

    dap("noDebug, terminated", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm","noDebug":true,"fuel":100000000}}
{"command":"configurationDone"}
{"command":"terminate"}
)J", R"J(
{"command":"terminate","success":true}
{"event":"exited","body":{"exitCode":130}}
{"event":"terminated"}
)J");

    dap("noDebug, out of fuel across slices", "", R"J(
{"command":"launch","arguments":{"program":"prog/spin.wasm","noDebug":true,"fuel":10000000}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: out of fuel*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("noDebug, fuel exact across slices", "", R"J(
{"command":"launch","arguments":{"program":"prog/reads.wasm","noDebug":true,"fuel":6556806}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, a unit short", "", R"J(
{"command":"launch","arguments":{"program":"prog/reads.wasm","noDebug":true,"fuel":6556805}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: out of fuel (the next step needs 32770)*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    // A slice that ends on the way to a cookie: the entries counted by then
    // aren't paid for again, so what the call needs is without them
    mkmany(t, "mount/many/", 1000, 4);
    dap("noDebug, a slice ends in a walk, fuel exact", "", R"J(
{"command":"launch","arguments":{"program":"prog/walk.wasm","mounts":["/mount/many"],"noDebug":true,"fuel":4194754}}
{"command":"configurationDone"}
)J", R"J(
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, out of fuel in a walk", "", R"J(
{"command":"launch","arguments":{"program":"prog/walk.wasm","mounts":["/mount/many"],"noDebug":true,"fuel":4194554}}
{"command":"configurationDone"}
)J", R"J(
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: out of fuel (the next step needs 4)*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("fuel in a host call", "", R"J(
{"command":"launch","arguments":{"program":"prog/split.wasm","fuel":2080}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"scopes","arguments":{"frameId":1}}
{"command":"scopes","arguments":{"frameId":2}}
{"command":"evaluate","arguments":{"expression":"fuel += 5000"}}
{"command":"next"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"scopes","arguments":{"frameId":1}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs 2050"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$fd_write (host)"},{"line":28}]}}
{"command":"scopes","body":{"scopes":[{"name":"Globals"},{"name":"Fuel"}]}}
{"command":"scopes","body":{"scopes":[{"name":"Locals"},{"name":"Stack"},{"name":"Globals"},{"name":"Fuel"}]}}
{"command":"evaluate","success":true}
{"event":"output","body":{"output":"aaaa*"}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"stackTrace","body":{"stackFrames":[{"line":29}]}}
{"command":"scopes","body":{"scopes":[{"name":"Locals"},{"name":"Stack"},{"name":"Globals"},{"name":"Fuel"}]}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("fuel in a host call, its caller", "", R"J(
{"command":"launch","arguments":{"program":"prog/mounts.wasm","mounts":["prog"],"fuel":37}}
{"command":"configurationDone"}
{"command":"stackTrace"}
{"command":"variables","arguments":{"variablesReference":1}}
{"command":"variables","arguments":{"variablesReference":5}}
{"command":"variables","arguments":{"variablesReference":6}}
{"command":"evaluate","arguments":{"expression":"fuel = 100"}}
{"command":"stepOut"}
{"command":"variables","arguments":{"variablesReference":2}}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs 1"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"$fd_write (host)"},{"name":"$_start","line":37}]}}
{"command":"variables","body":{"variables":[]}}
{"command":"variables","body":{"variables":[{"name":"$fd","value":"3 (0x00000003)"},{"name":"$len","value":"4 (0x00000004)"}]}}
{"command":"variables","body":{"variables":[]}}
{"command":"evaluate","success":true}
{"command":"stepOut","success":true}
{"event":"output","body":{"output":"prog\n"}}
{"event":"stopped","body":{"reason":"step"}}
{"command":"variables","body":{"variables":[{"value":"0 (0x00000000)"}]}}
)J");

    dap("fuel in a host call, declined", "", R"J(
{"command":"launch","arguments":{"program":"prog/split.wasm","fuel":2080}}
{"command":"configurationDone"}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception","description":"out of fuel: the next step needs 2050"}}
{"command":"continue","success":true}
!{"event":"stopped"}
{"event":"output","body":{"category":"stderr","output":"swashm-wasi: out of fuel (the next step needs 2050)*"}}
{"event":"exited","body":{"exitCode":134}}
)J");

    dap("a pause before the entry stop", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","stopOnEntry":true}}
{"command":"pause"}
{"command":"configurationDone"}
{"command":"continue"}
{"command":"threads"}
)J", R"J(
{"event":"stopped","body":{"reason":"entry"}}
!{"event":"stopped","body":{"reason":"pause"}}
{"command":"threads","success":true}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, pause before it runs", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","noDebug":true}}
{"command":"pause"}
{"command":"configurationDone"}
)J", R"J(
{"command":"pause","success":false,"message":"pause: running without debugging"}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("stdin of a failed launch", "", R"J(
{"command":"launch","arguments":{"program":"prog/none.wasm","stdin":"prog/in.txt"}}
{"command":"launch","arguments":{"program":"prog/echo.wasm"}}
{"command":"configurationDone"}
)J", R"J(
{"command":"launch","success":false,"message":"launch: cannot read prog/none.wasm"}
{"event":"output","body":{"output":"caf"}}
!{"event":"output","body":{"output":"in"}}
{"event":"exited","body":{"exitCode":3}}
)J");

    dap("fuel in a host call, refueled", "", R"J(
{"command":"launch","arguments":{"program":"prog/split.wasm","fuel":2080}}
{"command":"configurationDone"}
{"command":"exceptionInfo"}
{"command":"evaluate","arguments":{"expression":"fuel += 5000"}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"exception"}}
{"command":"continue","success":true}
!{"event":"stopped"}
{"event":"output","body":{"output":"aaaa*"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("a pause for after a continue", "", R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[{"line":20}]}}
{"command":"configurationDone"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"threads"}
{"command":"setBreakpoints","arguments":{"source":{"sourceReference":1},"breakpoints":[]}}
{"command":"continue"}
{"command":"pause"}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"continue"}
)J", R"J(
{"event":"stopped","body":{"reason":"breakpoint"}}
{"command":"stackTrace","body":{"stackFrames":[{"line":20}]}}
{"command":"continue","success":true}
{"command":"pause","success":true}
{"event":"stopped","body":{"reason":"pause"}}
{"event":"exited","body":{"exitCode":0}}
)J");

    // Input that arrives as the program runs, a little at each send
    t->os->midrun  = 1;
    t->os->inchunk = 16;
    dap("requests as it runs", "", R"J(
{"command":"launch","arguments":{"program":"prog/loud.wasm"}}
{"command":"configurationDone"}
{"command":"threads"}
{"command":"evaluate","arguments":{"expression":"fuel"}}
{"command":"stackTrace","arguments":{"levels":1}}
{"command":"threads"}
{"command":"pause"}
{"command":"continue"}
)J", R"J(
{"command":"configurationDone","success":true}
{"event":"output","body":{"output":"x\n"}}
{"command":"threads","success":true}
{"command":"evaluate","body":{"result":"unlimited"}}
{"event":"output","body":{"output":"x\n"}}
{"event":"stopped","body":{"reason":"pause"}}
{"command":"stackTrace","body":{"stackFrames":[{"name":"func[1]"}]}}
{"command":"threads","success":true}
{"command":"pause","success":true}
{"command":"continue","success":true}
!{"event":"stopped"}
{"event":"exited","body":{"exitCode":0}}
)J");

    dap("noDebug, requests as it runs", "", R"J(
{"command":"launch","arguments":{"program":"prog/loud.wasm","noDebug":true}}
{"command":"configurationDone"}
{"command":"threads"}
{"command":"stackTrace"}
{"command":"disconnect"}
)J", R"J(
{"command":"threads","success":true}
{"command":"stackTrace","success":false,"message":"not stopped"}
{"command":"disconnect","success":true}
!{"event":"output"}
)J");
    t->os->midrun  = 0;
    t->os->inchunk = 0;

    // Framing: a byte at a time, headers in any case among others, and
    // then a header without a length, which ends the session
    Os   *os = t->os;
    Arena a  = t->w->scratch;
    Str   in = framescript(&a, R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm"}}
{"command":"threads"}
)J");
    Out *o = newout(&a, 1<<10);
    put(o, "X-Other: 1\r\ncontent-LENGTH:  ");
    Str body = R"J({"seq":9,"type":"request","command":"threads"})J";
    puti64(o, body.len);
    put(o, "\r\n\r\n");
    put(o, body);
    put(o, in);
    put(o, "Nothing: here\r\n\r\n{}");
    put(o, in);
    os->inchunk = 1;
    DapRun *r = rundap(t, &a, "", outstr(o));
    os->inchunk = 0;
    expect(r->status, 0);
    expect(r->nmsgs, 4);
    dapexpect(t, a, r, "framing", R"J(
{"request_seq":9,"command":"threads","success":true}
{"request_seq":1,"command":"launch","success":true}
{"event":"initialized"}
{"request_seq":2,"command":"threads","success":true}
)J", __LINE__);

    // A message too large ends it too, at any length past MSGMAX
    Str toolarge[] = {"99999999", "2621449", "65537"};
    for (iz i = 0; i < countof(toolarge); i++) {
        o->len = 0;
        put(o, "Content-Length: ");
        put(o, toolarge[i]);
        put(o, "\r\n\r\n");
        put(o, in);
        r = rundap(t, &a, "", outstr(o));
        expect(r->status, 0);
        expect(r->nmsgs, 0);
    }

    // The largest, every byte of it a node to parse
    o->len    = 0;
    Out *big  = newout(&a, MSGMAX);
    put(big, "{\"seq\":1,\"type\":\"request\",\"command\":\"threads\",");
    put(big, "\"arguments\":[0");
    while (big->len < MSGMAX-2) {
        put(big, ",0");
    }
    put(big, "]}");
    expect(big->len<=MSGMAX && big->len>MSGMAX-4, 1);
    put(o, "Content-Length: ");
    puti64(o, big->len);
    put(o, "\r\n\r\n");
    put(o, outstr(big));
    r = rundap(t, &a, "", outstr(o));
    expect(r->status, 0);
    expect(r->nmsgs, 1);
    expect(jsonmatch(jsonparse(&a, "{\"command\":\"threads\",\"success\":true}"),
                     r->msgs[0]), 1);

    // A client gone, and no thread
    os->sendfail = 1;
    r = rundap(t, &a, "", in);
    os->sendfail = 0;
    expect(r->status, 0);

    // Framing lost after requests: they're answered first, at the stop
    {
        Str s = framescript(&a, "{\"command\":\"launch\",\"arguments\":"
                                "{\"program\":\"prog/calc.wasm\","
                                "\"stopOnEntry\":true}}\n"
                                "{\"command\":\"configurationDone\"}\n"
                                "{\"command\":\"threads\"}\n");
        Out *raw = newout(&a, 1<<10);
        put(raw, s);
        put(raw, "Content-Length: 99999999\r\n\r\n");
        os->errout = {};
        r = rundap(t, &a, "", outstr(raw));
        expect(r->status, 0);
        dapexpect(t, a, r, "framing lost after requests", R"J(
{"event":"stopped","body":{"reason":"entry"}}
{"command":"threads","success":true}
!{"event":"exited"}
)J", __LINE__);
    }

    // Framing lost as the program runs: it's aborted, debugged or not,
    // at its next site, or under noDebug at its slice's end
    Str nodebug[] = {"false", "true"};
    for (iz i = 0; i < countof(nodebug); i++) {
        o->len = 0;
        put(o, "{\"command\":\"launch\",\"arguments\":"
               "{\"program\":\"prog/louder.wasm\",\"noDebug\":");
        put(o, nodebug[i]);
        put(o, "}}\n{\"command\":\"configurationDone\"}\n");
        Out *raw = newout(&a, 1<<10);
        put(raw, framescript(&a, outstr(o)));
        put(raw, "Content-Length: 99999999\r\n\r\n");
        os->midrun  = 1;
        os->inchunk = 16;
        os->errout  = {};
        r = rundap(t, &a, "", outstr(raw));
        os->midrun  = 0;
        os->inchunk = 0;
        expect(r->status, 0);
        expect(r->nmsgs < (i ? 1100 : 100), 1);    // of 3000 outputs
        b32 exited = 0;
        for (i32 k = 0; k < r->nmsgs; k++) {
            exited |= jsonstr(r->msgs[k], "event") == Str("exited");
        }
        expect(exited, 0);
        expect(startswith(os->errout, "swashm-wasi: --dap: a message "
                                      "header without"), 1);
    }

    // Each allocation failing in turn: a launch fails, and leaves nothing
    // that the next, of a program without exports, would trip on
    i32 failed = 0;
    for (allocfail = 1;; allocfail++) {
        r = rundap(t, &a, "", framescript(&a, R"J(
{"command":"launch","arguments":{"program":"prog/calc.wasm","stdin":"prog/in.txt","mounts":["prog"]}}
{"command":"launch","arguments":{"program":"prog/empty.wasm"}}
{"command":"setFunctionBreakpoints","arguments":{"breakpoints":[{"name":"total"}]}}
{"command":"source","arguments":{"sourceReference":1}}
{"command":"configurationDone"}
)J"));
        if (r->status) {            // the adapter's own, before any request
            expect(r->status, STATUS_FAIL);
            expect(r->nmsgs, 0);
            continue;
        } else if (jsonbool(r->msgs[0], "success", 0)) {
            break;
        }
        failed++;
        dapexpect(t, a, r, "a failed allocation", R"J(
{"request_seq":1,"success":false}
{"request_seq":2,"success":true}
{"event":"initialized"}
{"request_seq":3,"body":{"breakpoints":[{"verified":false,"message":"no such function"}]}}
{"request_seq":4,"body":{"content":";; empty.wasm: its code, an instruction a line (swashm-wasi --dap)"}}
{"event":"exited","body":{"exitCode":125}}
)J", __LINE__);
    }
    allocfail = 0;
    expect(failed, 10);
    dapexpect(t, a, r, "a failed source", R"J(
{"request_seq":4,"success":false,"message":"out of memory for the listing"}
{"event":"exited","body":{"exitCode":0}}
)J", __LINE__);

    // A client gone as the program runs: it's aborted, debugged or not
    for (iz i = 0; i < countof(nodebug); i++) {
        o->len = 0;
        put(o, "{\"command\":\"launch\",\"arguments\":"
               "{\"program\":\"prog/loud.wasm\",\"noDebug\":");
        put(o, nodebug[i]);
        put(o, "}}\n{\"command\":\"configurationDone\"}\n");
        os->failafter = 20;
        os->nsends    = 0;
        r = rundap(t, &a, "", framescript(&a, outstr(o)));
        os->failafter = 0;
        expect(r->status, 0);
        expect(r->nmsgs, 10);       // a send for a header, one for a body
        expect(os->nsends, 20);
    }
    os->nothread = 1;
    r = rundap(t, &a, "", in);
    os->nothread = 0;
    expect(r->status, STATUS_FAIL);
    expect(startswith(os->errout, "swashm-wasi: cannot start"), 1);
}

// The slots from name's first to the one that holds want, as indexslot
// looks at them.
static i32 indexsteps(FuncIndex *x, Str name, i32 want)
{
    u64 h    = hashname(name);
    u32 mask = ((u32)1 << x->exp) - 1;
    u32 step = (u32)(h >> (64 - x->exp)) | 1;
    i32 n    = 1;
    for (u32 i = (u32)h + step; x->slots[i&mask] != want; i += step) {
        n++;
    }
    return n;
}

// A listing that isn't --dap's: a first line of its caller's, and a block
// for it to free.
static void testlisting(Fixture *t)
{
    Str     wasm = {dap_calc, countof(dap_calc)};
    Options o    = {};
    Program p    = {};
    pooluse  = 0;
    o.region = (iz)8 << 20;
    o.path   = "calc.wasm";
    p.w      = t->w;
    Buf *err = newbuf(&t->w->perm, t->os, 256);
    expect(setup(&p, &o, wasm, SWASHM_LOAD_DEBUG, err), -1);

    Arena    a   = t->w->scratch;
    OpMap   *map = newopmap(&a);
    Names   *nm  = newnames(&a, p.module, wasm);
    byte    *beg = pool + pooluse;
    Listing *l   = newlisting(p.module, map, wasm, "title", nm);
    byte    *end = (byte *)(l->text.data + l->text.len);
    expect(l->lines[0]==Str(";; title"), 1);
    expect((byte *)l==beg && end<=beg+l->size, 1);
    expect((l->size+4095) & -4096, pool+pooluse-beg);
    os_free(beg, l->size);
}

// The index of functions by name, on export names that 0.5.0's hash, with
// the step (h ^ byte) * 1111111111111111111, gave one value: each takes a
// block of every pair. A search of 4,096 names in twice as many slots
// passes a dozen. The hashes are a separate implementation's.
static void testindex(Fixture *t)
{
    expect(hashname(""),           0xe87d366924c95f40u);
    expect(hashname("square"),     0x11d7302c2af51996u);
    expect(hashname("0123456789"), 0xa99e80e6d8a51030u);

    static char const blocks[12][2][11] = {
        {"TMC#M1@nY-", "$4.$UsVj9x"}, {"Qr,,37gq3.", "s='8$`'%6;"},
        {"FE7)s-SP:x", "7om*>;'stT"}, {"g$D:/*i&;s", "P-jV79:Smh"},
        {"1a96!G%kdS", "5}CZJu>z2X"}, {"Oi%s.71+wd", "G0L0rc#TdY"},
        {"C3ge~7-@ZS", "z,EMVTf5N*"}, {"VI(_H;A8lL", "^0AZ(wsq]g"},
        {"r%T8&)*qXv", ";.RP.Z}D@_"}, {"FK,)b#TJ*>", "v2M(X}6NhM"},
        {"L*)V#&BJ$v", "n_4*puBR-c"}, {"L4gI5;N'4S", "u#Eqa,!:Lj"},
    };
    Arena   a    = t->w->scratch;
    iz      n    = (iz)1 << countof(blocks);
    Names   nm   = {};
    Export *exps = alloc<Export>(&a, n);
    u64     old0 = 0;
    b32     old  = 1;
    for (iz i = 0; i < n; i++) {
        Str name = {alloc<u8>(&a, 120), 120};
        u64 h    = 0x100;
        for (iz k = 0; k < name.len; k++) {
            name[k] = (u8)blocks[k/10][i>>(k/10) & 1][k%10];
            h       = (h ^ name[k]) * 1111111111111111111u;
        }
        exps[i].name = name;
        old0 = i ? old0 : h;
        old &= h == old0;
    }
    expect(old, 1);

    FuncIndex x    = newfuncindex(&a, &nm, exps, n);
    i32       most = 0;
    b32       all  = 1;
    for (iz i = 0; i < n; i++) {
        i32 want  = (i32)(-1 - i);
        all      &= *indexslot(&x, &nm, exps, exps[i].name) == want;
        i32 steps = all ? indexsteps(&x, exps[i].name, want) : 0;
        most      = steps>most ? steps : most;
    }
    expect(all, 1);
    expect(most <= 32, 1);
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
        {"streams",  teststreams},
        {"stdio",    teststdio},
        {"sync",     testsync},
        {"readdir",  testreaddir},
        {"cookies",  testcookies},
        {"iovs",     testiovs},
        {"bytes",    testbytes},
        {"growth",   testgrowth},
        {"append",   testappend},
        {"misc",     testmisc},
        {"options",  testoptions},
        {"dap",      testdap},
        {"listing",  testlisting},
        {"index",    testindex},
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

/* LHARK v0.4d compatible DOS archiver reconstruction in C89 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <io.h>
#include <fcntl.h>
#include <direct.h>

#ifdef _WIN32
#include <windows.h>
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFFUL)
#endif
#else
#include <unistd.h>
#include <dirent.h>
#endif

#include "codec.h"
#include "crypt.h"
#include "sfx_stub.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

/* options/flags, mirroring the original program's globals */
static int g_mode_b = 0;
static int opt_paths = 0;       /* -p */
static int opt_encrypt = 0;     /* -e */
static int opt_keep = 0;        /* -k */
static int opt_move = 0;        /* -m */
static int opt_overwrite = 0;   /* -o */
static int opt_recurse = 0;     /* -r */
static int opt_stamp = 0;       /* -s */
static int opt_verify = 0;      /* -v */
static int opt_anyattr = 0;     /* -a */
static int opt_dirs = 0;        /* -d */
static int opt_case = 0;        /* -i */
static int opt_dash = 0;        /* - (as -- toggles) */
static int opt_lfn = 0;         /* -l */
static int opt_work = 0;        /* -w (accepted; warning-fatal in original) */
static char opt_method = '7';   /* -c0/-c5/-c7 */
static char opt_ctype = '2';    /* -tt/-ta1/-ta2/-toa/-tob etc. */
static char password[64];
static int opt_zero_comp = 0;   /* mode B -z */
static int opt_old_method = 0;  /* mode B -o */
static int opt_skip_time = 0;   /* mode B -c */
static int opt_force = 0;       /* mode B -f */
static int opt_noind = 0;       /* mode B -n */
static int opt_extnames = 0;    /* mode B -x */
static int opt_longname_ind = 0; /* mode B -l */

static const char *g_prog_path = "LHARK";
static char g_prog_base[260];
static char g_mode_file[1024];
static char g_archive_path[1024];
static char g_temp_name[1024];
static FILE *g_active_temp_fp = NULL;
static char g_dest_dir[1024];
static u32 g_crc_table[256];
static int g_crc_ready = 0;
static unsigned long g_max_name_len = 8;

static const char *msg_table[] = {
    "invalid command: ",
    "command requires a specific target file",
    "invalid option: ",
    "cannot continue",
    "aborted",
    "out of memory",
    "no encryption password given",
    "encryption password mismatch",
    "system error in file i/o",
    "no files to process",
    "no archive files to process",
    "crc error in file",
    "cannot open archive file",
    "cannot read archive file",
    "cannot remove old archive file",
    "unknown method",
    "bad table",
    "cannot create temporary archive file",
    "cannot read from temporary archive file",
    "cannot write to temporary archive file",
    "cannot execute 'tell' in temporary archive file",
    "cannot seek to temporary archive file",
    "cannot close temporary archive file",
    "cannot rename temporary file to archive name",
    "cannot remove temporary archive file",
    "no files to process",
    "no files in archive to process",
    "no archive file to process",
    "cannot open file",
    "cannot read file",
    "cannot close file",
    "cannot create",
    "cannot create directory",
    "cannot write to",
    "cannot close file",
    "cannot set mode of file",
    "cannot set time of file",
    "crc error in file",
    "cannot open archive file",
    "cannot read archive file (reading comment)",
    "cannot read archive file (reading fixed header portion)",
    "cannot read archive file (reading header file name)",
    "cannot read archive file (reading password)",
    "cannot read archive file",
    "unexpected end of archive file (reading header)",
    "corrupted archive file (bad header CRC)",
    "corrupted archive file (bad header signature)",
    "corrupted data: bad table",
    "cannot seek to archive file",
    "cannot seek to archive file (doing skip)",
    "cannot execute 'tell' in input archive file",
    "cannot close archive file",
    "cannot remove old archive file",
    "cannot create temporary archive file",
    "cannot read archive file (reading comment)",
    "cannot read archive file (reading fixed header portion)",
    "cannot read archive file (reading header file name)",
    "cannot read archive file (reading password)",
    "cannot read archive file",
    "unexpected end of archive file (reading header)",
    "corrupted archive file (bad header CRC)",
    "corrupted archive file (bad header signature)",
    "cannot seek to archive file",
    "cannot execute 'tell' in output archive file",
    "cannot close temporary archive file",
    "cannot rename temporary file to archive name"
};
#define NUM_MSGS ((int)(sizeof(msg_table)/sizeof(msg_table[0])))

static const char help_a[] =
"FASTER! Higher-Performance File-Compression Program\n"
"Usage: %s command archive[.lzh] [-options...] [dir] [@][files...]\n"
"<Commands>\n"
"  a: Add       u: Update   f: Freshen   c: Check\n"
"  e: Extract   l: List     t: Test      o: mOde change\n"
"  d: Delete    s: Sfx      p: Print\n"
"<Options>\n"
"  m: Move files                    v: Verify result\n"
"  p: save/expand Paths             k: keep Temp file on abort\n"
"  r: Recurse subdirectories        s: archive time Stamp\n"
"  e: Encrypt with password         o: Overwrite without asking\n"
"  i: do not Ignore file name case  a: any Attribute\n"
"  d: archive Directories also      l: use Long file names\n"
"  -: treat '@' and '-' as filename chracters\n"
"  c[0|5|7]: Compression method (0=store; 5=lh5; 7=new/lh7/default)\n"
"  t[t|a1|a2|oa|ob]: compression Type (t=Turbo/fast; a1=Acceptable-1;\n"
"                     a2=Acceptable-2/default; oa=Optimal-A; ob=Optimal-B)\n"
"Run \"%s o\" to use a different set of commands and options.\n"
"kerwin@infoserve.net";

static const char help_b[] =
"FASTER! Higher-Performance File-Compression Program\n"
"Usage: %s command archive[.lzh] [-options...] [dir] [@][files...]\n"
"<Commands>\n"
"  a: Add       u: Update   m: Move      s: SFX         x: eXtract (paths)\n"
"  f: Freshen   d: Delete   p: disPlay   t: Test        o: mOde change\n"
"  e: Extract   l: List     c: Check     v: View (List)\n"
"<Options> (those in parenthesis \"(...)\" are accepted but has no effect)\n"
"  r: Recursively collect files       w: (assign Work directory)\n"
"  x: allow eXtended file names       m: no Message for query\n"
"  p: distinguish full Path names     c: skip time-stamp Check\n"
"  a: allow any Attributes of files   z: Zero compression (only store)\n"
"  t: archive's Time-stamp option     h: (select Header level(default=1))\n"
"  o: use Old method (-lh5-)          n: (display No indicator/pathname)\n"
"  i: not Ignore lower case           l: (display Long name with indicator)\n"
"  s: (Skip by time is not reported)  -: '@' and/or '-' as usual letters\n"
"  d: pack Directory name also        f: (Force to write without check)\n"
"  e: Encrypt with password           k: Keep temp file on abort\n"
"  v: Verify result                   u: Use long file names.\n"
"  y: compression tYpe (0=turbo/fast; 1=defualt/acceptable; 2=optimal)\n"
"Run \"%s o\" to use a different set of commands and options.\n"
"kerwin@infoserve.net";

/* ---------------- basic utilities ---------------- */

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void init_crc_table(void)
{
    unsigned int i;
    int j;
    if (g_crc_ready) return;
    for (i = 0; i < 256; i++) {
        u32 c = i;
        for (j = 0; j < 8; j++) {
            if (c & 1) c = (c >> 1) ^ 0xA001UL;
            else c >>= 1;
        }
        g_crc_table[i] = c & 0xFFFFUL;
    }
    g_crc_ready = 1;
}

static u16 crc16_update(u16 crc, const unsigned char *data, u32 len)
{
    u32 i;
    u32 c = crc;
    init_crc_table();
    for (i = 0; i < len; i++) {
        c = ((c >> 8) ^ g_crc_table[(c ^ data[i]) & 0xFF]) & 0xFFFFUL;
    }
    return (u16)c;
}

static u32 calc_ratio(u32 orig, u32 packed)
{
    /* returns floor(packed*100/orig), clamped to 100, as original */
    if (orig == 0) return 100;
    if (packed >= orig) return 100;
    if (packed > 0x28F5C28UL) {
        /* avoid 32-bit overflow in a manner consistent with the original */
        return (u32)((double)packed * 100.0 / (double)orig);
    }
    return (u32)((packed * 100UL) / orig);
}

static void prog_name_init(const char *argv0)
{
    const char *p;
    size_t i;
    g_prog_path = argv0 ? argv0 : "LHARK";
    p = g_prog_path;
    for (i = 0; g_prog_path[i]; i++) {
        if (g_prog_path[i] == '\\' || g_prog_path[i] == '/' || g_prog_path[i] == ':')
            p = g_prog_path + i + 1;
    }
    strncpy(g_prog_base, p, sizeof(g_prog_base) - 1);
    g_prog_base[sizeof(g_prog_base) - 1] = 0;
    {
        char *dot = strrchr(g_prog_base, '.');
        if (dot) *dot = 0;
    }
}

static void init_mode_file(void)
{
    if (strlen(g_prog_path) + 8 < sizeof(g_mode_file)) {
        strcpy(g_mode_file, g_prog_path);
        strcat(g_mode_file, ".mod");
    } else {
        g_mode_file[0] = 0;
    }
}

static void detect_mode(void)
{
    FILE *fp;
    init_mode_file();
    g_mode_b = 0;
    if (!g_mode_file[0]) return;
    fp = fopen(g_mode_file, "rb");
    if (fp) {
        int ch = fgetc(fp);
        fclose(fp);
        if (ch == 'B' || ch == 'b') g_mode_b = 1;
    }
}

static void print_banner(void)
{
    printf("\nLHARK-%c v0.4d Copyright (c) 1995,1996 Kerwin F. Medina. Dec 1996\n",
           g_mode_b ? 'B' : 'A');
}

static void print_help(void)
{
    const char *h = g_mode_b ? help_b : help_a;
    printf(h, g_prog_base, g_prog_base);
    exit(0);
}

static void fatal_error(int idx, const char *arg)
{
    const char *m = (idx >= 0 && idx < NUM_MSGS) ? msg_table[idx] : "";
    if (g_active_temp_fp) {
        fclose(g_active_temp_fp);
        g_active_temp_fp = NULL;
    }
    if (g_temp_name[0] && !opt_keep) {
        remove(g_temp_name);
        g_temp_name[0] = 0;
    }
    fprintf(stderr, "\r\n%s: error: %s", g_prog_base, m);
    if (arg) fprintf(stderr, "%s", arg);
    exit(1);
}

static void warning_msg(int idx, const char *arg)
{
    const char *m = (idx >= 0 && idx < NUM_MSGS) ? msg_table[idx] : "";
    printf("\nhuf: warning: %s %s", m, arg ? arg : "");
    if (opt_work) exit(1);
}

static const char *basename_ptr(const char *s)
{
    const char *p = s;
    const char *r = s;
    while (*p) {
        if (*p == ':' || *p == '\\' || *p == '/') r = p + 1;
        p++;
    }
    return r;
}

static const char *strip_drive_root_ptr(const char *s)
{
    const char *p = s;
    if (p[0] && p[1] == ':') p += 2;
    if (*p == '\\' || *p == '/') p++;
    return p;
}

static char *ext_ptr(char *s)
{
    char *p = s + strlen(s);
    char *base = (char *)basename_ptr(s);
    while (p > base) {
        p--;
        if (*p == '.') return p;
    }
    return s + strlen(s);
}

static int str_upper_cmp(const char *a, const char *b)
{
    int ca, cb;
    do {
        ca = toupper((unsigned char)*a++);
        cb = toupper((unsigned char)*b++);
    } while (ca && ca == cb);
    return ca - cb;
}

static int name_cmp(const char *a, const char *b)
{
    if (opt_case) return strcmp(a, b);
    return str_upper_cmp(a, b);
}

static void upper_inplace(char *s)
{
    while (*s) {
        *s = (char)toupper((unsigned char)*s);
        s++;
    }
}

static void dosify_slashes(char *s)
{
    while (*s) {
        if (*s == '/') *s = '\\';
        s++;
    }
}

static void canonicalize_archive_name(const char *in, char *out, size_t outsz)
{
    char tmp[1024];
    char *dot;
#ifdef _WIN32
    DWORD n = GetFullPathNameA(in, (DWORD)sizeof(tmp), tmp, NULL);
    if (n == 0 || n >= sizeof(tmp)) {
        strncpy(tmp, in, sizeof(tmp) - 1);
        tmp[sizeof(tmp) - 1] = 0;
    }
#else
    strncpy(tmp, in, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
#endif
    dot = ext_ptr(tmp);
    if (*dot != '.') {
        strcat(tmp, ".lzh");
    }
    upper_inplace(tmp);
    strncpy(out, tmp, outsz - 1);
    out[outsz - 1] = 0;
}

static int file_exists(const char *path)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    return (a != INVALID_FILE_ATTRIBUTES);
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

#ifndef _WIN32
static int get_file_info(const char *path, u32 *size, u16 *date, u16 *time, u8 *attr)
{
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    FindClose(h);
    if (size) *size = (u32)fd.nFileSizeLow;
    if (attr) {
        u8 a = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) a |= 0x01;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) a |= 0x02;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) a |= 0x04;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) a |= 0x10;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) a |= 0x20;
        if (a == 0 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) a |= 0x20;
        *attr = a;
    }
    if (date || time) {
        FILETIME local;
        WORD d = 0, t = 0;
        if (FileTimeToLocalFileTime(&fd.ftLastWriteTime, &local) &&
            FileTimeToDosDateTime(&local, &d, &t)) {
            if (date) *date = (u16)d;
            if (time) *time = (u16)t;
        } else {
            if (date) *date = 0;
            if (time) *time = 0;
        }
    }
    return 0;
#else
    struct stat st;
    struct tm *tm;
    if (stat(path, &st) != 0) return -1;
    if (size) *size = (u32)st.st_size;
    if (attr) {
        u8 a = 0x20;
        if (!(st.st_mode & 0200)) a |= 1;
        if (S_ISDIR(st.st_mode)) a |= 0x10;
        *attr = a;
    }
    if (date || time) {
        tm = localtime(&st.st_mtime);
        if (tm) {
            if (date) *date = (u16)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday);
            if (time) *time = (u16)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec >> 1));
        }
    }
    return 0;
#endif
}
#endif

static int set_file_dos_time(const char *path, u16 date, u16 time)
{
#ifdef _WIN32
    FILETIME local, utc;
    HANDLE h;
    if (!DosDateTimeToFileTime(date, time, &local)) return -1;
    if (!LocalFileTimeToFileTime(&local, &utc)) return -1;
    h = CreateFileA(path, FILE_WRITE_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    {
        BOOL ok = SetFileTime(h, NULL, NULL, &utc);
        CloseHandle(h);
        return ok ? 0 : -1;
    }
#else
    (void)path; (void)date; (void)time;
    return 0;
#endif
}

static int set_file_dos_attr(const char *path, u8 attr)
{
#ifdef _WIN32
    DWORD a = 0;
    if (attr & 0x01) a |= FILE_ATTRIBUTE_READONLY;
    if (attr & 0x02) a |= FILE_ATTRIBUTE_HIDDEN;
    if (attr & 0x04) a |= FILE_ATTRIBUTE_SYSTEM;
    if (attr & 0x10) a |= FILE_ATTRIBUTE_DIRECTORY;
    if (attr & 0x20) a |= FILE_ATTRIBUTE_ARCHIVE;
    if (a == 0) a = FILE_ATTRIBUTE_NORMAL;
    return SetFileAttributesA(path, a) ? 0 : -1;
#else
    (void)path; (void)attr; return 0;
#endif
}

static int make_one_dir(const char *path)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    if (a != INVALID_FILE_ATTRIBUTES) {
        return (a & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1;
    }
    return CreateDirectoryA(path, NULL) ? 0 : -1;
#else
    struct stat st;
    if (stat(path, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -1;
    return mkdir(path, 0777) == 0 ? 0 : -1;
#endif
}

static int make_parent_dirs(const char *path)
{
    char tmp[1024];
    int i;
    size_t n = strlen(path);
    if (n >= sizeof(tmp)) return -1;
    strcpy(tmp, path);
    for (i = 0; i < (int)n; i++) {
        if (tmp[i] == '\\' || tmp[i] == '/') {
            if (i == 0) continue;
            if (i == 2 && tmp[1] == ':') continue;
            tmp[i] = 0;
            if (tmp[0]) {
                if (make_one_dir(tmp) != 0) return -1;
            }
            tmp[i] = path[i];
        }
    }
    return 0;
}

static int make_full_directory(const char *path)
{
    char tmp[1024];
    int i;
    size_t n = strlen(path);
    if (n >= sizeof(tmp)) return -1;
    strcpy(tmp, path);
    while (n > 1 && (tmp[n - 1] == '\\' || tmp[n - 1] == '/')) {
        tmp[--n] = 0;
    }
    for (i = 0; i <= (int)n; i++) {
        if (tmp[i] == '\\' || tmp[i] == '/' || tmp[i] == 0) {
            if (i == 0) continue;
            if (i == 2 && tmp[1] == ':') continue;
            {
                char save = tmp[i];
                tmp[i] = 0;
                if (tmp[0]) {
                    if (make_one_dir(tmp) != 0) return -1;
                }
                tmp[i] = save;
            }
        }
    }
    return 0;
}

static int remove_file_quiet(const char *path)
{
#ifdef _WIN32
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
#endif
    return remove(path) == 0 ? 0 : -1;
}

static int create_temp_archive(char *out, size_t outsz, FILE **fpp)
{
    static unsigned long counter = 0;
    int tries;
    for (tries = 0; tries < 1000; tries++) {
        char name[64];
        FILE *fp;
        counter++;
        sprintf(name, "HUFTMP%06lX", (counter + (unsigned long)time(NULL)) & 0xFFFFFFUL);
        if (file_exists(name)) continue;
        fp = fopen(name, "w+b");
        if (!fp) continue;
        strncpy(out, name, outsz - 1);
        out[outsz - 1] = 0;
        *fpp = fp;
        g_active_temp_fp = fp;
        return 0;
    }
    return -1;
}

/* Windows wildcard matching (DOS-like); fallback uses simple cases */
static int wild_match(const char *pat, const char *str, int case_sens)
{
    const char *p = pat;
    const char *s = str;
    const char *star = NULL;
    const char *ss = NULL;
    while (*s) {
        int pc = (unsigned char)*p;
        int sc = (unsigned char)*s;
        if (!case_sens) { pc = toupper(pc); sc = toupper(sc); }
        if (*p == '?') {
            p++;
            s++;
        } else if (*p == '*') {
            star = p++;
            ss = s;
        } else if (*p && pc == sc) {
            p++;
            s++;
        } else if (star) {
            p = star + 1;
            s = ++ss;
        } else {
            return 0;
        }
    }
    while (*p == '*') p++;
    return *p == 0;
}

/* ---------------- linked list of files/patterns ---------------- */

typedef struct Node {
    struct Node *next;
    u32 size;
    u16 time;
    u16 date;
    u8 attr;
    u8 flag;
    char *name;
} Node;

typedef struct {
    Node *head;
    Node *tail;
} NodeList;

static void list_init(NodeList *l)
{
    l->head = l->tail = NULL;
}

static Node *node_new(const char *name)
{
    Node *n = (Node *)malloc(sizeof(Node));
    if (!n) return NULL;
    memset(n, 0, sizeof(Node));
    n->name = xstrdup(name);
    if (!n->name) { free(n); return NULL; }
    return n;
}

static void list_append(NodeList *l, Node *n)
{
    if (!n) return;
    n->next = NULL;
    if (l->tail) l->tail->next = n;
    else l->head = n;
    l->tail = n;
}

static void list_free(NodeList *l)
{
    Node *p = l->head;
    while (p) {
        Node *q = p->next;
        free(p->name);
        free(p);
        p = q;
    }
    l->head = l->tail = NULL;
}

static void list_append_copy(NodeList *l, const char *name)
{
    Node *n = node_new(name);
    list_append(l, n);
}

/* ---------------- file collection ---------------- */

static void collect_pattern(NodeList *list, const char *pattern,
                            int recurse, int anyattr, int dirs,
                            int preserve_case, int update_maxlen)
{
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    const char *base_part = basename_ptr(pattern);
    size_t prefix_len = (size_t)(base_part - pattern);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const char *fname = fd.cFileName;
        u8 attr = 0;
        int isdir;
        char full[1024];
        if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) attr |= 0x01;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) attr |= 0x02;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) attr |= 0x04;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) attr |= 0x10;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) attr |= 0x20;
        if (attr & 0x08) continue;
        isdir = (attr & 0x10) != 0;
        if (isdir) {
            if (!dirs) continue;
        } else {
            if (attr == 0) attr |= 0x20;
            if (!anyattr && (attr & (0x02 | 0x04))) continue;
        }
        if (prefix_len + strlen(fname) + 1 >= sizeof(full)) continue;
        memcpy(full, pattern, prefix_len);
        full[prefix_len] = 0;
        strcat(full, fname);
        if (preserve_case && opt_case && str_upper_cmp(pattern, full) == 0) {
            /* preserve the case from the argument pattern */
            strncpy(full, pattern, sizeof(full) - 1);
            full[sizeof(full) - 1] = 0;
        } else {
            upper_inplace(full);
        }
        {
            Node *n = node_new(full);
            if (n) {
                FILETIME local;
                WORD d = 0, t = 0;
                n->attr = attr;
                n->size = isdir ? 0 : (u32)fd.nFileSizeLow;
                if (FileTimeToLocalFileTime(&fd.ftLastWriteTime, &local) &&
                    FileTimeToDosDateTime(&local, &d, &t)) {
                    n->date = (u16)d;
                    n->time = (u16)t;
                }
                n->flag = 0;
                list_append(list, n);
                if (update_maxlen && strlen(n->name) > g_max_name_len)
                    g_max_name_len = (unsigned long)strlen(n->name);
            }
        }
        if (isdir && dirs && recurse) {
            char sub[1024];
            const char *patbase = basename_ptr(pattern);
            if (strlen(full) + 1 + strlen(patbase) + 1 < sizeof(sub)) {
                strcpy(sub, full);
                strcat(sub, "\\");
                strcat(sub, patbase);
                collect_pattern(list, sub, recurse, anyattr, dirs,
                                preserve_case, update_maxlen);
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    /* Simple fallback for non-Windows builds */
    struct stat st;
    (void)recurse; (void)anyattr; (void)dirs; (void)preserve_case;
    if (strchr(pattern, '*') || strchr(pattern, '?')) return;
    if (stat(pattern, &st) != 0) return;
    {
        Node *n = node_new(pattern);
        if (n) {
            u32 sz = 0; u16 dt = 0, tm = 0; u8 at = 0;
            if (get_file_info(pattern, &sz, &dt, &tm, &at) == 0) {
                n->size = sz; n->date = dt; n->time = tm; n->attr = at;
            }
            list_append(list, n);
            if (update_maxlen && strlen(n->name) > g_max_name_len)
                g_max_name_len = (unsigned long)strlen(n->name);
        }
    }
#endif
}

/* ---------------- archive record I/O ---------------- */

typedef struct {
    char method;
    u32 packed_size;
    u32 orig_size;
    u16 time;
    u16 date;
    u8 attr;
    u8 level;
    u16 crc;
    char name[512];
    long data_pos;
} Rec;

static u16 rd_le16(const unsigned char *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 rd_le32(const unsigned char *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr_le16(unsigned char *p, u16 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
}

static void wr_le32(unsigned char *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static int find_first_header(FILE *fp, long *off)
{
    unsigned char buf[0x4010];
    long sz;
    size_t n;
    size_t i;
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) return -1;
    n = (size_t)((sz < 0x4000L) ? sz : 0x4000L);
    if (fread(buf, 1, n, fp) != n) return -1;
    for (i = 2; i + 5 <= n; i++) {
        if (buf[i] == '-' && buf[i + 1] == 'l' && buf[i + 2] == 'h' &&
            buf[i + 4] == '-') {
            *off = (long)(i - 2);
            fseek(fp, *off, SEEK_SET);
            return 0;
        }
    }
    return -1;
}

/* returns 1 record, 0 EOF, -1 error */
static int read_record(FILE *fp, Rec *r)
{
    unsigned char h[520];
    char dirbuf[512];
    int total;
    int nlen;
    size_t got;
    unsigned int sum;
    int i;
    int level;
    dirbuf[0] = 0;
    memset(r, 0, sizeof(*r));
    got = fread(h, 1, 21, fp);
    if (got < 21) return 0;
    if (h[0] == 0) return 0;
    level = h[20];
    if (level == 2) {
        /* level 2 base header is 26 bytes */
        if (fread(h + 21, 1, 5, fp) != 5) return -1;
        if (memcmp(h + 2, "-lh", 3) != 0 || h[6] != '-') return -1;
        r->method = (char)h[5];
        r->packed_size = rd_le32(h + 7);
        r->orig_size = rd_le32(h + 11);
        {
            u32 ut = rd_le32(h + 15);
            time_t tt = (time_t)ut;
            struct tm *tm = localtime(&tt);
            if (tm) {
                r->date = (u16)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday);
                r->time = (u16)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec >> 1));
            }
        }
        r->attr = h[19];
        r->level = (u8)level;
        r->crc = rd_le16(h + 21);
        r->name[0] = 0;
        {
            int ext_size = rd_le16(h + 24);
            while (ext_size > 0) {
                unsigned char *eb;
                int dtype;
                int edata;
                int next_size;
                if (ext_size < 3) return -1;
                eb = (unsigned char *)malloc((size_t)ext_size);
                if (!eb) return -1;
                if (fread(eb, 1, (size_t)ext_size, fp) != (size_t)ext_size) {
                    free(eb);
                    return -1;
                }
                dtype = eb[0];
                edata = ext_size - 3;
                next_size = rd_le16(eb + ext_size - 2);
                if (dtype == 1) {
                    int cp = edata;
                    if (cp > (int)sizeof(r->name) - 1) cp = (int)sizeof(r->name) - 1;
                    memcpy(r->name, eb + 1, (size_t)cp);
                    r->name[cp] = 0;
                } else if (dtype == 2) {
                    int cp = edata;
                    int k;
                    if (cp > (int)sizeof(dirbuf) - 1) cp = (int)sizeof(dirbuf) - 1;
                    for (k = 0; k < cp; k++) {
                        unsigned char ch = eb[1 + k];
                        dirbuf[k] = (ch == 0xFF) ? '\\' : ch;
                    }
                    dirbuf[cp] = 0;
                } else if (dtype == 0x40 && edata >= 2) {
                    r->attr = eb[1];
                }
                free(eb);
                ext_size = next_size;
            }
            if (dirbuf[0]) {
                char tmp[1024];
                size_t dl = strlen(dirbuf);
                if (dl > 0 && dirbuf[dl - 1] != '\\' && dirbuf[dl - 1] != '/') {
                    dirbuf[dl++] = '\\';
                    dirbuf[dl] = 0;
                }
                if (dl + strlen(r->name) + 1 < sizeof(tmp)) {
                    strcpy(tmp, dirbuf);
                    strcat(tmp, r->name);
                    if (strlen(tmp) < sizeof(r->name)) strcpy(r->name, tmp);
                }
            }
        }
        dosify_slashes(r->name);
        r->data_pos = ftell(fp);
        return 1;
    }
    total = (int)h[0] + 2;
    if (total < 22 || total > (int)sizeof(h)) return -1;
    if (total > 21) {
        if (fread(h + 21, 1, (size_t)(total - 21), fp) != (size_t)(total - 21))
            return -1;
    }
    if (memcmp(h + 2, "-lh", 3) != 0 || h[6] != '-') return -1;
    sum = 0;
    for (i = 2; i < total; i++) sum += h[i];
    if ((sum & 0xFF) != h[1]) return -1;
    r->method = (char)h[5];
    r->packed_size = rd_le32(h + 7);
    r->orig_size = rd_le32(h + 11);
    r->time = rd_le16(h + 15);
    r->date = rd_le16(h + 17);
    r->attr = h[19];
    r->level = h[20];
    nlen = h[21];
    if (22 + nlen > total) return -1;
    memcpy(r->name, h + 22, (size_t)nlen);
    r->name[nlen] = 0;
    r->crc = 0;
    if (22 + nlen + 2 <= total) r->crc = rd_le16(h + 22 + nlen);
    if (level == 1 && 25 + nlen + 2 <= total) {
        int ext_size = rd_le16(h + 25 + nlen);
        u32 skip = r->packed_size;
        u32 sum_ext = 0;
        while (ext_size > 0) {
            unsigned char *eb;
            int dtype;
            int edata;
            int next_size;
            if (ext_size < 3) return -1;
            eb = (unsigned char *)malloc((size_t)ext_size);
            if (!eb) return -1;
            if (fread(eb, 1, (size_t)ext_size, fp) != (size_t)ext_size) {
                free(eb);
                return -1;
            }
            dtype = eb[0];
            edata = ext_size - 3;
            next_size = rd_le16(eb + ext_size - 2);
            if (dtype == 1) {
                int cp = edata;
                if (cp > (int)sizeof(r->name) - 1) cp = (int)sizeof(r->name) - 1;
                memcpy(r->name, eb + 1, (size_t)cp);
                r->name[cp] = 0;
            } else if (dtype == 2) {
                int cp = edata;
                int k;
                if (cp > (int)sizeof(dirbuf) - 1) cp = (int)sizeof(dirbuf) - 1;
                for (k = 0; k < cp; k++) {
                    unsigned char ch = eb[1 + k];
                    dirbuf[k] = (ch == 0xFF) ? '\\' : ch;
                }
                dirbuf[cp] = 0;
            } else if (dtype == 0x40 && edata >= 2) {
                r->attr = eb[1];
            }
            sum_ext += (u32)ext_size;
            free(eb);
            ext_size = next_size;
        }
        if (dirbuf[0]) {
            char tmp[1024];
            size_t dl = strlen(dirbuf);
            if (dl > 0 && dirbuf[dl - 1] != '\\' && dirbuf[dl - 1] != '/') {
                dirbuf[dl++] = '\\';
                dirbuf[dl] = 0;
            }
            if (dl + strlen(r->name) + 1 < sizeof(tmp)) {
                strcpy(tmp, dirbuf);
                strcat(tmp, r->name);
                if (strlen(tmp) < sizeof(r->name)) strcpy(r->name, tmp);
            }
        }
        if (sum_ext <= skip) r->packed_size = skip - sum_ext;
    }
    dosify_slashes(r->name);
    r->data_pos = ftell(fp);
    return 1;
}

static int write_record_header(FILE *out, const Rec *r, int pathflag)
{
    unsigned char h[520];
    const char *nm;
    int nlen, total, i;
    unsigned int sum;
    if (pathflag) nm = strip_drive_root_ptr(r->name);
    else nm = basename_ptr(r->name);
    nlen = (int)strlen(nm);
    if (nlen > 255) nlen = 255;
    total = 27 + nlen;
    memset(h, 0, (size_t)total);
    h[0] = (u8)(nlen + 25);
    memcpy(h + 2, "-lh -", 5);
    h[5] = (u8)r->method;
    wr_le32(h + 7, r->packed_size);
    wr_le32(h + 11, r->orig_size);
    wr_le16(h + 15, r->time);
    wr_le16(h + 17, r->date);
    h[19] = r->attr;
    h[20] = 1;
    h[21] = (u8)nlen;
    memcpy(h + 22, nm, (size_t)nlen);
    wr_le16(h + 22 + nlen, r->crc);
    h[24 + nlen] = 0x20;
    h[25 + nlen] = 0;
    h[26 + nlen] = 0;
    sum = 0;
    for (i = 2; i < total; i++) sum += h[i];
    h[1] = (u8)(sum & 0xFF);
    if (fwrite(h, 1, (size_t)total, out) != (size_t)total) return -1;
    return 0;
}

static int copy_data(FILE *in, FILE *out, u32 len)
{
    unsigned char buf[0xC000];
    u32 left = len;
    while (left > 0) {
        u32 chunk = left > sizeof(buf) ? (u32)sizeof(buf) : left;
        if (fread(buf, 1, chunk, in) != chunk) return -1;
        if (fwrite(buf, 1, chunk, out) != chunk) return -1;
        left -= chunk;
    }
    return 0;
}

static int read_data_decrypt(FILE *in, long pos, u32 len, unsigned char **out)
{
    unsigned char *buf;
    if (len == 0) {
        *out = (unsigned char *)malloc(1);
        return *out ? 0 : -1;
    }
    buf = (unsigned char *)malloc(len);
    if (!buf) return -1;
    if (fseek(in, pos, SEEK_SET) != 0) { free(buf); return -1; }
    if (fread(buf, 1, len, in) != len) { free(buf); return -1; }
    if (opt_encrypt) crypt_decrypt_buf(buf, len);
    *out = buf;
    return 0;
}

/* ---------------- decompression sink ---------------- */

typedef struct {
    FILE *fp;
    int mode;       /* 0=file, 1=stdout, 2=test, 3=verify */
    u16 crc;
} SinkCtx;

static int sink_write(void *ctx, const unsigned char *data, unsigned long len)
{
    SinkCtx *s = (SinkCtx *)ctx;
    s->crc = crc16_update(s->crc, data, (u32)len);
    if (s->mode == 0 && s->fp) {
        if (fwrite(data, 1, (size_t)len, s->fp) != (size_t)len) return -1;
    } else if (s->mode == 1) {
        if (fwrite(data, 1, (size_t)len, stdout) != (size_t)len) return -1;
    }
    return 0;
}

static int is_supported_method(char m)
{
    return (m == '0' || m == '4' || m == '5' || m == '6' || m == '7' || m == 'd');
}

/* mode: 0 extract to file, 1 print stdout, 2 test, 3 verify temp archive */
static int process_record_data(FILE *arc, Rec *rec, int mode)
{
    FILE *outfp = NULL;
    char dest[1024];
    SinkCtx ctx;
    int rc = 0;
    u16 crc = 0;
    u32 produced = rec->orig_size;

    if (mode == 0 && rec->method != 'd') {
        strncpy(dest, g_dest_dir, sizeof(dest) - 1);
        dest[sizeof(dest) - 1] = 0;
        if (strlen(dest) + strlen(rec->name) + 1 >= sizeof(dest)) return -1;
        strcat(dest, rec->name);
        if (!opt_overwrite && file_exists(dest)) {
            int ch;
            printf("File exists. Overwrite ? (y/n) ");
            fflush(stdout);
            do {
                ch = getchar();
                if (ch == EOF) { ch = 'N'; break; }
                ch = toupper((unsigned char)ch);
            } while (ch != 'Y' && ch != 'N');
            if (ch == 'N') {
                fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
                return 0;
            }
        }
        if (make_parent_dirs(dest) != 0) {
            warning_msg(32, dest);
            fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
            return 0;
        }
        outfp = fopen(dest, "wb");
        if (!outfp) {
            warning_msg(31, dest);
            fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
            return 0;
        }
    } else if (mode == 0 && rec->method == 'd') {
        strncpy(dest, g_dest_dir, sizeof(dest) - 1);
        dest[sizeof(dest) - 1] = 0;
        if (strlen(dest) + strlen(rec->name) + 1 >= sizeof(dest)) return -1;
        strcat(dest, rec->name);
        if (make_full_directory(dest) != 0) {
            warning_msg(32, dest);
            fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
            return 0;
        }
        set_file_dos_time(dest, rec->date, rec->time);
        set_file_dos_attr(dest, rec->attr);
        fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
        return 0;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.fp = outfp;
    ctx.mode = mode;
    ctx.crc = 0;

    if (rec->method == 'd') {
        fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
        if (outfp) fclose(outfp);
        return 0;
    }
    if (rec->method == '0') {
        u32 left = rec->packed_size;
        long pos = rec->data_pos;
        unsigned char *buf;
        if (read_data_decrypt(arc, pos, left, &buf) != 0) {
            if (outfp) fclose(outfp);
            return -1;
        }
        crc = crc16_update(0, buf, left);
        if (mode == 0 && outfp) {
            if (fwrite(buf, 1, left, outfp) != left) rc = -1;
        } else if (mode == 1) {
            if (fwrite(buf, 1, left, stdout) != left) rc = -1;
        }
        free(buf);
        produced = left;
    } else if (rec->method == '4' || rec->method == '5' ||
               rec->method == '6' || rec->method == '7') {
        unsigned char *inbuf = NULL;
        int meth = rec->method - '0';
        if (read_data_decrypt(arc, rec->data_pos, rec->packed_size, &inbuf) != 0) {
            if (outfp) fclose(outfp);
            return -1;
        }
        rc = lh_decompress(meth, inbuf, rec->packed_size, rec->orig_size,
                           sink_write, &ctx);
        free(inbuf);
        crc = ctx.crc;
    } else {
        if (outfp) fclose(outfp);
        return -1;
    }

    if (mode == 0 && outfp) {
        fclose(outfp);
        outfp = NULL;
        if (rc == 0 && rec->method != 'd') {
            strncpy(dest, g_dest_dir, sizeof(dest) - 1);
            dest[sizeof(dest) - 1] = 0;
            if (strlen(dest) + strlen(rec->name) + 1 < sizeof(dest)) {
                strcat(dest, rec->name);
                if (set_file_dos_time(dest, rec->date, rec->time) != 0)
                    warning_msg(36, dest);
                if (set_file_dos_attr(dest, rec->attr) != 0)
                    warning_msg(35, dest);
            }
        }
    }
    fseek(arc, rec->data_pos + (long)rec->packed_size, SEEK_SET);
    if (rc != 0) {
        warning_msg(47, rec->name);
        return -1;
    }
    if (rec->method != '0') {
        if (produced != rec->orig_size) return -1;
    }
    if (crc != rec->crc) {
        if (mode == 3) return -1;
        fatal_error(37, rec->name);
    }
    return 0;
}

/* ---------------- selection matching ---------------- */

static int selection_match(NodeList *patterns, const char *archive_name)
{
    Node *p;
    int file_pat_count = 0;
    if (!patterns->head) return 1;
    for (p = patterns->head; p; p = p->next) {
        size_t len = strlen(p->name);
        char last = len ? p->name[len - 1] : 0;
        if (last == '/' || last == '\\' || last == ':') {
            strncpy(g_dest_dir, p->name, sizeof(g_dest_dir) - 1);
            g_dest_dir[sizeof(g_dest_dir) - 1] = 0;
            continue;
        }
        file_pat_count++;
        {
            const char *pat = p->name;
            char tmp[1024];
            if (strcmp(pat, "*.*") == 0) pat = "*";
            if (strlen(pat) >= sizeof(tmp)) continue;
            strcpy(tmp, pat);
            if (wild_match(tmp, archive_name, opt_case)) return 1;
        }
    }
    if (file_pat_count == 0) return 1;
    return 0;
}

/* ---------------- archive update (add/update/freshen) ---------------- */

static int add_file_to_archive(FILE *out_arc, Node *node,
                               u16 *best_date, u16 *best_time,
                               u32 *newest_date_val, u32 *newest_time_val)
{
    FILE *src = NULL;
    unsigned char *raw = NULL;
    unsigned char *enc = NULL;
    u32 rawlen = 0;
    u32 packed_len = 0;
    u16 crc = 0;
    Rec rec;
    char method;
    int tabcnt;
    int i;
    u32 actual_size = 0;

    if (node->attr & 0x10) {
        method = 'd';
        memset(&rec, 0, sizeof(rec));
        rec.method = 'd';
        rec.orig_size = node->size;
        rec.packed_size = 0;
        rec.time = node->time;
        rec.date = node->date;
        rec.attr = node->attr;
        rec.crc = 0;
        strncpy(rec.name, node->name, sizeof(rec.name) - 1);
        rec.name[sizeof(rec.name) - 1] = 0;
    } else {
        long fsz;
        src = fopen(node->name, "rb");
        if (!src) {
            warning_msg(28, node->name);
            return -1;
        }
        fseek(src, 0, SEEK_END);
        fsz = ftell(src);
        fseek(src, 0, SEEK_SET);
        if (fsz < 0) { fclose(src); return -1; }
        actual_size = (u32)fsz;
        rawlen = actual_size;
        raw = (unsigned char *)malloc(rawlen ? rawlen : 1);
        if (!raw) { fclose(src); fatal_error(5, ""); }
        if (rawlen > 0 && fread(raw, 1, rawlen, src) != rawlen) {
            free(raw); fclose(src);
            warning_msg(29, node->name);
            return -1;
        }
        fclose(src);
        src = NULL;
        crc = crc16_update(0, raw, rawlen);

        method = opt_method;
        if (opt_zero_comp) method = '0';
        if (opt_old_method) method = '5';
        if (method != '0' && rawlen > 0) {
            unsigned long clen = 0;
            unsigned long clen1 = 0;
            unsigned char *comp;
            unsigned char *comp1;
            int lhm = (method == '5') ? 5 : 7;
            int aborted = 0;
            int aborted1 = 0;
            int level = 1;
            if (opt_ctype == 't') level = 0;
            else if (opt_ctype == '1' || opt_ctype == '2' || opt_ctype == 'e') level = 1;
            else if (opt_ctype == 'a') level = 2;
            else if (opt_ctype == 'b') level = 3;
            comp = lh_compress_limited_level(lhm, raw, rawlen, &clen, &aborted, level);
            if (level >= 2) {
                comp1 = lh_compress_limited_level(lhm, raw, rawlen, &clen1, &aborted1, 1);
                if (comp1) {
                    if (!comp || clen1 < clen) {
                        free(comp);
                        comp = comp1;
                        clen = clen1;
                        aborted = 0;
                    } else {
                        free(comp1);
                    }
                }
            }
            if (!comp) {
                if (!aborted) {
                    free(raw);
                    fatal_error(5, "");
                }
                method = '0';
                packed_len = rawlen;
            } else if (clen < rawlen) {
                packed_len = (u32)clen;
                enc = comp;
            } else {
                free(comp);
                method = '0';
                packed_len = rawlen;
            }
        } else if (method == '0') {
            packed_len = rawlen;
        } else {
            packed_len = 0;
        }

        if (method == '0') {
            if (enc) { free(enc); enc = NULL; }
            if (rawlen > 0) {
                enc = (unsigned char *)malloc(rawlen);
                if (!enc) { free(raw); fatal_error(5, ""); }
                memcpy(enc, raw, rawlen);
            }
        }
        if (opt_encrypt && enc && packed_len > 0) {
            crypt_encrypt_buf(enc, packed_len);
        }
        memset(&rec, 0, sizeof(rec));
        rec.method = method;
        rec.orig_size = (node->size != 0) ? node->size : rawlen;
        rec.packed_size = packed_len;
        rec.time = node->time;
        rec.date = node->date;
        rec.attr = node->attr;
        rec.crc = crc;
        strncpy(rec.name, node->name, sizeof(rec.name) - 1);
        rec.name[sizeof(rec.name) - 1] = 0;
    }

    /* print filename with tab padding similar to the original */
    {
        unsigned long var8 = (g_max_name_len + 4) / 8 + 1;
        size_t namelen = strlen(rec.name);
        unsigned long used = (namelen + 2) / 8;
        tabcnt = (var8 > used) ? (int)(var8 - used) : 0;
        if (tabcnt > 16) tabcnt = 16;
    }
    printf("\n  %s", rec.name);
    for (i = 0; i < tabcnt; i++) putchar('\t');
    fflush(stdout);

    if (write_record_header(out_arc, &rec, opt_paths) != 0) {
        if (raw) free(raw);
        if (enc) free(enc);
        fatal_error(19, g_archive_path);
    }
    if (rec.method != 'd' && packed_len > 0) {
        unsigned char *wbuf = (rec.method == '0' && !enc) ? raw : enc;
        if (!wbuf) wbuf = raw;
        if (fwrite(wbuf, 1, packed_len, out_arc) != packed_len) {
            if (raw) free(raw);
            if (enc) free(enc);
            fatal_error(19, g_archive_path);
        }
    }
    if (rec.method != 'd' && rec.date != 0) {
        if ((u32)rec.date > *newest_date_val ||
            ((u32)rec.date == *newest_date_val && (u32)rec.time > *newest_time_val)) {
            *newest_date_val = rec.date;
            *newest_time_val = rec.time;
        }
        *best_date = (u16)*newest_date_val;
        *best_time = (u16)*newest_time_val;
    }
    printf("(%3lu%%)", (unsigned long)calc_ratio(rec.orig_size, rec.packed_size));
    fflush(stdout);
    if (raw) free(raw);
    if (enc) free(enc);
    return 0;
}

static int verify_temp_archive(FILE *tempfp, int print_msgs)
{
    long endpos;
    int count = 0;
    Rec rec;
    if (print_msgs) printf("\n  Testing resulting archive:");
    fflush(tempfp);
    endpos = ftell(tempfp);
    fseek(tempfp, 0, SEEK_SET);
    while (1) {
        int rv = read_record(tempfp, &rec);
        if (rv == 0) break;
        if (rv < 0) return -1;
        if (print_msgs) {
            printf("\n    %s \t", rec.name);
            fflush(stdout);
        }
        if (process_record_data(tempfp, &rec, 3) != 0) return -1;
        count++;
    }
    fseek(tempfp, endpos, SEEK_SET);
    if (print_msgs) printf("\n  %i file(s).\n", count);
    return count;
}

/* BUGFIX: process_record_data writes to stdout only in mode1; for verify we must not print data */
/* (will be handled by mode=3 branch; see definition above) */

static void normalize_node_for_match(const char *node_name, char *out, size_t outsz)
{
    const char *p = opt_paths ? strip_drive_root_ptr(node_name) : basename_ptr(node_name);
    strncpy(out, p, outsz - 1);
    out[outsz - 1] = 0;
}

static int node_matches_record(Node *node, const char *recname)
{
    char tmp[1024];
    normalize_node_for_match(node->name, tmp, sizeof(tmp));
    return name_cmp(tmp, recname) == 0;
}

static void run_add_update_fresh(char cmd, NodeList *files, NodeList *archives,
                                 int archive_exists)
{
    FILE *in_arc = NULL;
    FILE *out_arc = NULL;
    long first_off = 0;
    int has_old = 0;
    Node *n;
    int added = 0;
    u16 best_date = 0, best_time = 0;
    u32 newest_date = 0, newest_time = 0;
    int deleted_count = 0;

    (void)archives;
    upper_inplace(g_archive_path);
    if (archive_exists) {
        in_arc = fopen(g_archive_path, "rb");
        if (!in_arc) fatal_error(12, g_archive_path);
        if (find_first_header(in_arc, &first_off) == 0) has_old = 1;
        else {
            /* existing file but no header; still preserve/overwrite */
            has_old = 1;
            first_off = 0;
        }
    }
    if (has_old) {
        printf("\nUpdating Archive File: %s", g_archive_path);
    } else {
        printf("\nCreating Archive File: %s", g_archive_path);
        cmd = 'a';
    }
    if (create_temp_archive(g_temp_name, sizeof(g_temp_name), &out_arc) != 0)
        fatal_error(17, g_archive_path);

    /* For update/freshen scan the old archive and adjust node flags */
    if (has_old && (cmd == 'u' || cmd == 'f')) {
        Rec rec;
        if (cmd == 'f') {
            for (n = files->head; n; n = n->next) n->flag = 1;
        }
        if (find_first_header(in_arc, &first_off) == 0) {
            fseek(in_arc, first_off, SEEK_SET);
            while (1) {
                int rv = read_record(in_arc, &rec);
                if (rv == 0) break;
                if (rv < 0) break;
                for (n = files->head; n; n = n->next) {
                    if (node_matches_record(n, rec.name)) {
                        if (cmd == 'u') {
                            if (!opt_skip_time) {
                                if ((u32)n->date < (u32)rec.date ||
                                    ((u32)n->date == (u32)rec.date &&
                                     (u32)n->time <= (u32)rec.time)) {
                                    n->flag = 1;
                                }
                            }
                        } else {
                            if (!opt_skip_time) {
                                if ((u32)n->date > (u32)rec.date ||
                                    ((u32)n->date == (u32)rec.date &&
                                     (u32)n->time > (u32)rec.time)) {
                                    n->flag = 0;
                                }
                            } else {
                                n->flag = 1;
                            }
                        }
                        break;
                    }
                }
                fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
            }
        }
    }

    /* add new/changed files */
    for (n = files->head; n; n = n->next) {
        char full[1024];
        if (n->flag == 1) continue;
        canonicalize_archive_name(n->name, full, sizeof(full));
        if (str_upper_cmp(full, g_archive_path) == 0 ||
            (g_temp_name[0] && str_upper_cmp(full, g_temp_name) == 0)) {
            continue;
        }
        if (add_file_to_archive(out_arc, n, &best_date, &best_time,
                                &newest_date, &newest_time) == 0) {
            added++;
        } else {
            n->flag = 1;
        }
    }

    if (added == 0) {
        warning_msg(26, "");
        if (g_active_temp_fp == out_arc) g_active_temp_fp = NULL;
        fclose(out_arc);
        remove_file_quiet(g_temp_name);
        g_temp_name[0] = 0;
        if (in_arc) fclose(in_arc);
        return;
    }

    printf("\n%i file(s).\n", added);

    /* copy old records that were not replaced/deleted */
    if (has_old) {
        Rec rec;
        if (find_first_header(in_arc, &first_off) == 0) {
            fseek(in_arc, first_off, SEEK_SET);
            while (1) {
                int rv = read_record(in_arc, &rec);
                int drop = 0;
                if (rv == 0) break;
                if (rv < 0) break;
                for (n = files->head; n; n = n->next) {
                    if (node_matches_record(n, rec.name)) {
                        if (n->flag == 0) drop = 1;
                        break;
                    }
                }
                if (opt_paths == 0) { /* always use flags */ }
                if (drop) {
                    fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                } else {
                    if (write_record_header(out_arc, &rec, 1) != 0)
                        fatal_error(19, g_archive_path);
                    if (fseek(in_arc, rec.data_pos, SEEK_SET) != 0)
                        fatal_error(13, g_archive_path);
                    if (copy_data(in_arc, out_arc, rec.packed_size) != 0)
                        fatal_error(19, g_archive_path);
                    if ((u32)rec.date > newest_date ||
                        ((u32)rec.date == newest_date && (u32)rec.time > newest_time)) {
                        newest_date = rec.date;
                        newest_time = rec.time;
                    }
                }
            }
        }
    }

    if (opt_verify) {
        if (verify_temp_archive(out_arc, 1) < 0)
            fatal_error(3, g_archive_path);
    }

    if (g_active_temp_fp == out_arc) g_active_temp_fp = NULL;
    fclose(out_arc);
    if (in_arc) fclose(in_arc);
    if (has_old) {
        if (remove_file_quiet(g_archive_path) != 0)
            fatal_error(14, g_archive_path);
    }
    if (rename(g_temp_name, g_archive_path) != 0)
        fatal_error(23, g_archive_path);
    g_temp_name[0] = 0;
    if (opt_stamp && newest_date != 0) {
        set_file_dos_time(g_archive_path, (u16)newest_date, (u16)newest_time);
    }

    if (opt_move) {
        printf("\nDeleting Files:");
        for (n = files->head; n; n = n->next) {
            char full[1024];
            if (n->flag != 0) continue;
            canonicalize_archive_name(n->name, full, sizeof(full));
            if (str_upper_cmp(full, g_archive_path) == 0 ||
                (g_temp_name[0] && str_upper_cmp(full, g_temp_name) == 0))
                continue;
            printf("\n  %s \t", n->name);
            if (remove_file_quiet(n->name) != 0) {
                printf("\twarning: Cannot be deleted.");
            } else {
                deleted_count++;
            }
        }
        printf("\n%i file(s) deleted.", deleted_count);
    }
}

/* ---------------- delete/extract/list/test/print ---------------- */

static void run_delete_extract(char cmd, NodeList *archives,
                               NodeList *patterns)
{
    Node *an;
    for (an = archives->head; an; an = an->next) {
        FILE *in_arc;
        FILE *out_arc = NULL;
        long first_off = 0;
        Rec rec;
        int count = 0;
        u32 newest_date = 0, newest_time = 0;
        char arcpath[1024];
        strncpy(arcpath, an->name, sizeof(arcpath) - 1);
        arcpath[sizeof(arcpath) - 1] = 0;
        upper_inplace(arcpath);
        in_arc = fopen(arcpath, "rb");
        if (!in_arc) fatal_error(12, arcpath);
        g_dest_dir[0] = 0;

        if (cmd == 'd') {
            printf("\nDeleting Files from Archive: %s", arcpath);
            if (create_temp_archive(g_temp_name, sizeof(g_temp_name), &out_arc) != 0)
                fatal_error(17, arcpath);
        } else if (cmd == 'e') {
            printf("\nExtracting Files from Archive: %s", arcpath);
        } else if (cmd == 'l') {
            printf("\nListing of Archive: %s", arcpath);
            printf("\nCRC    Date   Time  Attr   Size   LH?  Length  Pct  Name");
            printf("\n---- -------- ----- ---- -------- --- -------- --- ------------");
        } else if (cmd == 'p') {
            printf("\nPrinting Files from Archive: %s", arcpath);
        } else if (cmd == 't') {
            printf("\nTesting Archive: %s", arcpath);
        }
        fflush(stdout);

        if (find_first_header(in_arc, &first_off) != 0) {
            if (cmd != 'd') {
                printf("\n%i file(s).\n", 0);
                fclose(in_arc);
                continue;
            }
            first_off = 0;
        }
        fseek(in_arc, first_off, SEEK_SET);

        while (1) {
            int rv = read_record(in_arc, &rec);
            int matched;
            if (rv == 0) break;
            if (rv < 0) {
                warning_msg(45, arcpath);
                break;
            }
            matched = selection_match(patterns, rec.name);
            if (cmd == 'd') {
                if (matched) {
                    printf("\n  %s \t", rec.name);
                    fflush(stdout);
                    fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                    count++;
                } else {
                    if (write_record_header(out_arc, &rec, 1) != 0)
                        fatal_error(19, arcpath);
                    if (fseek(in_arc, rec.data_pos, SEEK_SET) != 0)
                        fatal_error(13, arcpath);
                    if (copy_data(in_arc, out_arc, rec.packed_size) != 0)
                        fatal_error(19, arcpath);
                    if ((u32)rec.date > newest_date ||
                        ((u32)rec.date == newest_date && (u32)rec.time > newest_time)) {
                        newest_date = rec.date;
                        newest_time = rec.time;
                    }
                }
                continue;
            }
            if (!matched) {
                fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                continue;
            }
            if (cmd == 'l') {
                {
                    char a0 = (rec.attr & 0x01) ? 'r' : 'w';
                    char a1 = (rec.attr & 0x02) ? 'h' : '-';
                    char a2 = (rec.attr & 0x04) ? 's' : '-';
                    char a3 = (rec.attr & 0x20) ? 'a' : '-';
                    unsigned year = ((rec.date >> 9) & 0x7F) + 80;
                    unsigned mon = (rec.date >> 5) & 0x0F;
                    unsigned day = rec.date & 0x1F;
                    unsigned hour = (rec.time >> 11) & 0x1F;
                    unsigned min = (rec.time >> 5) & 0x3F;
                    u32 ratio = calc_ratio(rec.orig_size, rec.packed_size);
                    unsigned pct = (ratio <= 100) ? (100 - ratio) : 0;
                    printf("\n%04x %02u-%02u-%02u %02u:%02u %c%c%c%c%9lu lh%c%9lu %02u%% %s",
                           (unsigned)rec.crc, year, mon, day, hour, min,
                           a0, a1, a2, a3,
                           (unsigned long)rec.orig_size, rec.method,
                           (unsigned long)rec.packed_size, pct, rec.name);
                    fflush(stdout);
                }
                fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                count++;
            } else if (cmd == 'e') {
                if (!opt_paths) {
                    const char *bn = basename_ptr(rec.name);
                    memmove(rec.name, bn, strlen(bn) + 1);
                }
                if (g_dest_dir[0]) {
                    printf("\n  (%s) %s \t", g_dest_dir, rec.name);
                } else {
                    printf("\n  %s \t", rec.name);
                }
                fflush(stdout);
                if (!is_supported_method(rec.method)) {
                    printf("cannot expand; unknown method; use 'LHA'");
                    fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                    continue;
                }
                if (process_record_data(in_arc, &rec, 0) == 0) count++;
            } else if (cmd == 't' || cmd == 'p') {
                printf("\n  %s \t", rec.name);
                fflush(stdout);
                if (!is_supported_method(rec.method)) {
                    printf("unknown method; (try 'LHA')");
                    fseek(in_arc, rec.data_pos + (long)rec.packed_size, SEEK_SET);
                    continue;
                }
                if (cmd == 'p') printf("\n\n");
                if (process_record_data(in_arc, &rec, cmd == 'p' ? 1 : 2) == 0) count++;
            }
        }

        printf("\n%i file(s).\n", count);
        fflush(stdout);

        if (cmd == 'd') {
            if (opt_verify) {
                if (verify_temp_archive(out_arc, 1) < 0)
                    fatal_error(3, arcpath);
            }
            if (g_active_temp_fp == out_arc) g_active_temp_fp = NULL;
            fclose(out_arc);
            fclose(in_arc);
            if (remove_file_quiet(arcpath) != 0)
                fatal_error(14, arcpath);
            if (rename(g_temp_name, arcpath) != 0)
                fatal_error(23, arcpath);
            g_temp_name[0] = 0;
            if (opt_stamp && newest_date != 0)
                set_file_dos_time(arcpath, (u16)newest_date, (u16)newest_time);
        } else {
            fclose(in_arc);
        }
    }
}

/* ---------------- SFX creation ---------------- */

static int prompt_yes_no(const char *prompt)
{
    int ch;
    printf("%s", prompt);
    fflush(stdout);
    do {
        ch = getchar();
        if (ch == EOF) return 0;
        ch = toupper((unsigned char)ch);
    } while (ch != 'Y' && ch != 'N');
    return ch == 'Y';
}

static void run_sfx(NodeList *archives)
{
    Node *an;
    for (an = archives->head; an; an = an->next) {
        char arcpath[1024];
        char exename[1024];
        char *dot;
        FILE *in_arc;
        FILE *out_arc;
        long first_off;
        Rec rec;
        strncpy(arcpath, an->name, sizeof(arcpath) - 1);
        arcpath[sizeof(arcpath) - 1] = 0;
        upper_inplace(arcpath);
        printf("\nSelf-extracting Archive for %s\t", arcpath);
        fflush(stdout);
        in_arc = fopen(arcpath, "rb");
        if (!in_arc) {
            warning_msg(12, arcpath);
            continue;
        }
        if (create_temp_archive(g_temp_name, sizeof(g_temp_name), &out_arc) != 0) {
            fclose(in_arc);
            fatal_error(17, arcpath);
        }
        if (fwrite(sfx_stub, 1, (size_t)sfx_stub_len, out_arc) != (size_t)sfx_stub_len) {
            warning_msg(19, g_temp_name);
            if (g_active_temp_fp == out_arc) g_active_temp_fp = NULL;
            fclose(out_arc);
            fclose(in_arc);
            remove_file_quiet(g_temp_name);
            g_temp_name[0] = 0;
            continue;
        }
        if (find_first_header(in_arc, &first_off) == 0)
            fseek(in_arc, first_off, SEEK_SET);
        else
            fseek(in_arc, 0, SEEK_SET);
        while (1) {
            int rv = read_record(in_arc, &rec);
            if (rv <= 0) break;
            if (write_record_header(out_arc, &rec, 1) != 0) break;
            if (fseek(in_arc, rec.data_pos, SEEK_SET) != 0) break;
            if (copy_data(in_arc, out_arc, rec.packed_size) != 0) break;
        }
        if (g_active_temp_fp == out_arc) g_active_temp_fp = NULL;
        fclose(out_arc);
        fclose(in_arc);
        strncpy(exename, arcpath, sizeof(exename) - 1);
        exename[sizeof(exename) - 1] = 0;
        dot = ext_ptr(exename);
        strcpy(dot, ".EXE");
        printf("\nCreating %s\t", exename);
        fflush(stdout);
        if (file_exists(exename)) {
            printf("\n");
            if (!prompt_yes_no("Overwrite ? (y/n): ")) {
                remove_file_quiet(g_temp_name);
                continue;
            }
        }
        if (file_exists(exename)) remove_file_quiet(exename);
        if (rename(g_temp_name, exename) != 0)
            fatal_error(23, exename);
        g_temp_name[0] = 0;
    }
}

/* ---------------- check / mode change ---------------- */

static int check_executable_crc(const char *path, int mode_b)
{
    FILE *fp = fopen(path, "rb");
    unsigned char buf[0x400];
    u16 crc = 0;
    u16 w4 = 0, w6 = 0;
    size_t n;
    if (!fp) return -1;
    if (fread(buf, 1, 0x1C, fp) != 0x1C) { fclose(fp); return -2; }
    crc = crc16_update(0, buf, 0x1C);
    if (fread(buf, 1, 2, fp) != 2) { fclose(fp); return -2; }
    w4 = rd_le16(buf);
    if (fread(buf, 1, 2, fp) != 2) { fclose(fp); return -2; }
    w6 = rd_le16(buf);
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        crc = crc16_update(crc, buf, (u32)n);
    }
    fclose(fp);
    return (crc == (mode_b ? w6 : w4)) ? 0 : -6;
}

static int change_program_mode(const char *path)
{
    FILE *fp;
    (void)path;
    if (!g_mode_file[0]) return -4;
    fp = fopen(g_mode_file, "wb");
    if (!fp) return -3;
    fputc(g_mode_b ? 'A' : 'B', fp);
    fclose(fp);
    return 0;
}

/* ---------------- password input ---------------- */

static void read_password_line(char *out, size_t outsz)
{
    int i = 0;
    int ch;
    while ((ch = getchar()) != EOF && ch != '\n' && ch != '\r') {
        if (i < (int)outsz - 1) out[i++] = (char)ch;
    }
    if (ch == '\r') {
        int nx = getchar();
        if (nx != '\n' && nx != EOF) ungetc(nx, stdin);
    }
    out[i] = 0;
}

static void ask_passwords(void)
{
    char pw1[64], pw2[64];
    fprintf(stderr, "\nPassword: ");
    fflush(stderr);
    read_password_line(pw1, sizeof(pw1));
    fprintf(stderr, "\r\n");
    if (strchr(pw1, 3)) fatal_error(4, "");
    fprintf(stderr, "Re-enter: ");
    fflush(stderr);
    read_password_line(pw2, sizeof(pw2));
    fprintf(stderr, "\r\n");
    if (strchr(pw2, 3)) fatal_error(4, "");
    if (strcmp(pw1, pw2) != 0) fatal_error(7, "");
    strncpy(password, pw1, sizeof(password) - 1);
    password[sizeof(password) - 1] = 0;
    crypt_init(password);
}

/* ---------------- option processing ---------------- */

static int parse_option(const char *tok, int mode_b)
{
    const char *o = tok + 1;
    const char *name;
    const char *action = NULL;
    static const char *a_names[] = {
        "-", "a", "c0", "c5", "c7", "e", "d", "i", "k", "l", "m",
        "o", "p", "r", "s", "ta1", "ta2", "toa", "tob", "toe", "tt", "v", "w", NULL
    };
    static const char *b_names[] = {
        "-", "a", "c", "d", "e", "f", "g", "h", "i", "k", "l", "m",
        "n", "o", "p", "r", "s", "t", "u", "v", "w", "x", "y", "z", NULL
    };
    int i;
    if (strcmp(tok, "--") == 0) {
        opt_dash = !opt_dash;
        return 1;
    }
    if (mode_b) {
        (void)b_names;
        if (str_upper_cmp(o, "-") == 0) { opt_dash = 1; return 0; }
        if (str_upper_cmp(o, "a") == 0) { opt_anyattr = 1; return 0; }
        if (str_upper_cmp(o, "c") == 0) { opt_skip_time = 1; return 0; }
        if (str_upper_cmp(o, "d") == 0) { opt_dirs = 1; return 0; }
        if (str_upper_cmp(o, "e") == 0) { opt_encrypt = 1; return 0; }
        if (str_upper_cmp(o, "f") == 0) { opt_force = 1; return 0; }
        if (str_upper_cmp(o, "h") == 0) { return 0; }
        if (str_upper_cmp(o, "i") == 0) { opt_case = 1; return 0; }
        if (str_upper_cmp(o, "k") == 0) { opt_keep = 1; return 0; }
        if (str_upper_cmp(o, "l") == 0) { opt_longname_ind = 1; return 0; }
        if (str_upper_cmp(o, "m") == 0) { opt_overwrite = 1; return 0; }
        if (str_upper_cmp(o, "n") == 0) { opt_noind = 1; return 0; }
        if (str_upper_cmp(o, "o") == 0) { opt_old_method = 1; return 0; }
        if (str_upper_cmp(o, "p") == 0) { opt_paths = 1; return 0; }
        if (str_upper_cmp(o, "r") == 0) { opt_recurse = 1; return 0; }
        if (str_upper_cmp(o, "s") == 0) { return 0; }
        if (str_upper_cmp(o, "t") == 0) { opt_stamp = 1; return 0; }
        if (str_upper_cmp(o, "u") == 0) { opt_lfn = 1; return 0; }
        if (str_upper_cmp(o, "v") == 0) { opt_verify = 1; return 0; }
        if (str_upper_cmp(o, "w") == 0) { return 0; }
        if (str_upper_cmp(o, "x") == 0) { opt_paths = 1; opt_extnames = 1; return 0; }
        if (str_upper_cmp(o, "y") == 0) { opt_ctype = 'a'; return 0; }
        if (str_upper_cmp(o, "z") == 0) { opt_zero_comp = 1; return 0; }
    } else {
        for (i = 0; a_names[i]; i++) {
            if (str_upper_cmp(o, a_names[i]) == 0) {
                switch (i) {
                case 0: opt_dash = 1; break;
                case 1: opt_anyattr = 1; break;
                case 2: opt_method = '0'; break;
                case 3: opt_method = '5'; break;
                case 4: opt_method = '7'; break;
                case 5: opt_encrypt = 1; break;
                case 6: opt_dirs = 1; break;
                case 7: opt_case = 1; break;
                case 8: opt_keep = 1; break;
                case 9: opt_lfn = 1; break;
                case 10: opt_move = 1; break;
                case 11: opt_overwrite = 1; break;
                case 12: opt_paths = 1; break;
                case 13: opt_recurse = 1; break;
                case 14: opt_stamp = 1; break;
                case 15: opt_ctype = '1'; break;
                case 16: opt_ctype = '2'; break;
                case 17: opt_ctype = 'a'; break;
                case 18: opt_ctype = 'b'; break;
                case 19: opt_ctype = 'e'; break;
                case 20: opt_ctype = 't'; break;
                case 21: opt_verify = 1; break;
                case 22: opt_work = 1; break;
                }
                return 0;
            }
        }
    }
    (void)action; (void)name;
    return -1;
}

/* ---------------- main ---------------- */

int main(int argc, char **argv)
{
    char cmd = 0;
    int i;
    NodeList add_files;
    NodeList archives;
    NodeList patterns;
    int have_archive = 0;
    int explicit_file_args = 0;
    int archive_exists = 0;

    prog_name_init(argc > 0 ? argv[0] : "LHARK");
    detect_mode();
    print_banner();

    list_init(&add_files);
    list_init(&archives);
    list_init(&patterns);

    /* argument source stack for response files */
    {
        FILE *resp_fp = NULL;
        char resp_name[1024];
        int args_done = 0;
        int cur_arg = 1;

        while (1) {
            char tokbuf[1024];
            const char *tok;
            if (resp_fp) {
                int ch;
                size_t tl = 0;
                /* skip whitespace */
                do {
                    ch = fgetc(resp_fp);
                    if (ch == EOF) break;
                } while (ch <= ' ');
                if (ch == EOF) {
                    fclose(resp_fp);
                    resp_fp = NULL;
                    continue;
                }
                while (ch != EOF && ch > ' ') {
                    if (tl + 1 < sizeof(tokbuf)) tokbuf[tl++] = (char)ch;
                    ch = fgetc(resp_fp);
                }
                tokbuf[tl] = 0;
                if (tl == 0) continue;
                tok = tokbuf;
            } else {
                if (cur_arg >= argc) break;
                tok = argv[cur_arg++];
            }
            if (tok[0] == '@' && !opt_dash) {
                if (tok[1] == 0) fatal_error(2, tok);
                if (resp_fp) continue;
                strncpy(resp_name, tok + 1, sizeof(resp_name) - 1);
                resp_name[sizeof(resp_name) - 1] = 0;
                upper_inplace(resp_name);
                printf("\nUsing Reponse File: %s\t", resp_name);
                fflush(stdout);
                resp_fp = fopen(resp_name, "rb");
                if (!resp_fp) fatal_error(28, resp_name);
                continue;
            }
            if (tok[0] == '-' && !opt_dash) {
                if (tok[1] == '-' && tok[2] == 0) {
                    opt_dash = !opt_dash;
                    continue;
                }
                if (parse_option(tok, g_mode_b) != 0) {
                    fatal_error(2, tok);
                }
                continue;
            }
            if (cmd == 0) {
                char c = (char)tolower((unsigned char)tok[0]);
                const char *cset = g_mode_b ? "ocafeudxmplstvl" : "ocafeudplstl";
                if (strchr(cset, c) == NULL) fatal_error(0, tok);
                cmd = c;
                if (g_mode_b) {
                    if (cmd == 'm') { cmd = 'u'; opt_move = 1; }
                    else if (cmd == 'x') { cmd = 'e'; opt_paths = 1; }
                    else if (cmd == 'v') { cmd = 'l'; }
                }
                if (cmd == 'c') {
                    int r = check_executable_crc(g_prog_path, g_mode_b);
                    printf("\nChecking %s...", g_prog_path);
                    if (r == 0) printf("OK\n");
                    else printf("Not OK (%i)\n", r);
                    return 0;
                }
                if (cmd == 'o') {
                    int r;
                    printf("\nChanging mode of %s...", g_prog_path);
                    r = change_program_mode(g_prog_path);
                    if (r == 0) printf("Done.\n");
                    else printf("Error (%i) in changing mode.\n", r);
                    return 0;
                }
                continue;
            }
            if (!have_archive && (cmd == 'a' || cmd == 'u' || cmd == 'f' ||
                                  cmd == 'd' || cmd == 'e' || cmd == 'l' ||
                                  cmd == 'p' || cmd == 't' || cmd == 's')) {
                if (cmd == 'a' || cmd == 'u' || cmd == 'f') {
                    if (strchr(tok, '*') || strchr(tok, '?'))
                        fatal_error(1, "");
                    canonicalize_archive_name(tok, g_archive_path, sizeof(g_archive_path));
                    archive_exists = file_exists(g_archive_path);
                    have_archive = 1;
                } else {
                    char pat[1024];
                    canonicalize_archive_name(tok, pat, sizeof(pat));
                    collect_pattern(&archives, pat, 0, 0, 0, 0, 0);
                    if (!archives.head) fatal_error(10, "");
                    have_archive = 1;
                }
                continue;
            }
            if (cmd == 'a' || cmd == 'u' || cmd == 'f') {
                explicit_file_args++;
                collect_pattern(&add_files, tok, opt_recurse, opt_anyattr,
                                opt_dirs, 1, 1);
            } else if (cmd == 'd' || cmd == 'e' || cmd == 'l' ||
                       cmd == 'p' || cmd == 't' || cmd == 's') {
                list_append_copy(&patterns, tok);
            } else {
                fatal_error(2, tok);
            }
        }
        (void)args_done;
        (void)i;
    }

    if (cmd == 0) print_help();
    if (!have_archive) print_help();

    if ((cmd == 'a' || cmd == 'u' || cmd == 'f') &&
        !add_files.head && explicit_file_args == 0) {
        collect_pattern(&add_files, "*.*", opt_recurse, opt_anyattr,
                        opt_dirs, 1, 1);
    }
    if (cmd == 'a' || cmd == 'u' || cmd == 'f') {
        if (!add_files.head) fatal_error(9, "");
    }
    if (cmd == 'd' && !patterns.head) {
        print_help();
        return 0;
    }

    if (opt_encrypt) {
        ask_passwords();
    }

    switch (cmd) {
    case 'a':
    case 'u':
    case 'f':
        run_add_update_fresh(cmd, &add_files, &archives, archive_exists);
        break;
    case 'd':
    case 'e':
    case 'l':
    case 'p':
    case 't':
        run_delete_extract(cmd, &archives, &patterns);
        break;
    case 's':
        run_sfx(&archives);
        break;
    default:
        print_help();
        break;
    }

    list_free(&add_files);
    list_free(&archives);
    list_free(&patterns);
    return 0;
}

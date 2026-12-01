// COGBox-linux: the Win32 subset of windows.h, implemented on Linux for the COGBox launcher.
// Paths: wide Windows-style paths become UTF-8 POSIX paths at the boundary ('\' -> '/', "X:\" and "\\?\" dropped),
// and a path that doesn't exist is looked up case-insensitively, component by component, as Wine does (the launcher
// and the game folders it reads were written for a case-insensitive file system).
#include "windows.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <curl/curl.h>
#include <strings.h>
#include <openssl/evp.h>

extern char **environ;

// ---- errors -------------------------------------------------------------------------------------------------------
static thread_local DWORD t_err = 0;
DWORD GetLastError() { return t_err; }
void SetLastError(DWORD e) { t_err = e; }
static DWORD win_err(int e)
{
    switch (e) {
    case 0: return ERROR_SUCCESS;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    case ENOTEMPTY: return ERROR_DIR_NOT_EMPTY;
    case ENOSPC: return ERROR_DISK_FULL;
    case EBUSY: case ETXTBSY: return ERROR_BUSY;
    case EINVAL: return ERROR_INVALID_PARAMETER;
    case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
    case EBADF: return ERROR_INVALID_HANDLE;
    default: return ERROR_NOT_SUPPORTED;
    }
}
static BOOL fail_errno() { t_err = win_err(errno); return FALSE; }
static BOOL ok() { t_err = 0; return TRUE; }

// ---- UTF-8 <-> wchar_t (UTF-32 here) ------------------------------------------------------------------------------
static std::wstring utf8_to_w(const char *s, size_t n)
{
    std::wstring w;
    w.reserve(n);
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp;
        int len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1f; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0f; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { w.push_back(0xFFFD); i++; continue; }
        if (i + len > n) { w.push_back(0xFFFD); break; }
        bool bad = false;
        for (int k = 1; k < len; k++) {
            unsigned char d = (unsigned char)s[i + k];
            if ((d >> 6) != 2) { bad = true; break; }
            cp = (cp << 6) | (d & 0x3f);
        }
        if (bad) { w.push_back(0xFFFD); i++; continue; }
        w.push_back((wchar_t)cp);
        i += len;
    }
    return w;
}
static std::string w_to_utf8(const wchar_t *w, size_t n)
{
    std::string s;
    s.reserve(n);
    for (size_t i = 0; i < n; i++) {
        uint32_t cp = (uint32_t)w[i];
        if (cp < 0x80) s.push_back((char)cp);
        else if (cp < 0x800) { s.push_back((char)(0xC0 | (cp >> 6))); s.push_back((char)(0x80 | (cp & 0x3f))); }
        else if (cp < 0x10000) {
            s.push_back((char)(0xE0 | (cp >> 12))); s.push_back((char)(0x80 | ((cp >> 6) & 0x3f)));
            s.push_back((char)(0x80 | (cp & 0x3f)));
        } else {
            s.push_back((char)(0xF0 | (cp >> 18))); s.push_back((char)(0x80 | ((cp >> 12) & 0x3f)));
            s.push_back((char)(0x80 | ((cp >> 6) & 0x3f))); s.push_back((char)(0x80 | (cp & 0x3f)));
        }
    }
    return s;
}
static std::string W(LPCWSTR w) { return w ? w_to_utf8(w, wcslen(w)) : std::string(); }
static std::wstring WS(const std::string &s) { return utf8_to_w(s.data(), s.size()); }

int MultiByteToWideChar(UINT, DWORD, LPCSTR s, int n, LPWSTR out, int outn)
{
    if (!s) return 0;
    size_t len = n < 0 ? strlen(s) + 1 : (size_t)n;
    std::wstring w = utf8_to_w(s, len);
    if (!out || outn == 0) return (int)w.size();
    if ((int)w.size() > outn) { t_err = ERROR_INSUFFICIENT_BUFFER; return 0; }
    std::copy(w.begin(), w.end(), out);
    return (int)w.size();
}
int WideCharToMultiByte(UINT, DWORD, LPCWSTR w, int n, LPSTR out, int outn, LPCSTR, PBOOL used)
{
    if (used) *used = FALSE;
    if (!w) return 0;
    size_t len = n < 0 ? wcslen(w) + 1 : (size_t)n;
    std::string s = w_to_utf8(w, len);
    if (!out || outn == 0) return (int)s.size();
    if ((int)s.size() > outn) { t_err = ERROR_INSUFFICIENT_BUFFER; return 0; }
    memcpy(out, s.data(), s.size());
    return (int)s.size();
}
int _wcsicmp(const wchar_t *a, const wchar_t *b)
{
    for (;; a++, b++) {
        wint_t x = towlower(*a), y = towlower(*b);
        if (x != y || !x) return (int)x - (int)y;
    }
}
int _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        wint_t x = towlower(a[i]), y = towlower(b[i]);
        if (x != y || !x) return (int)x - (int)y;
    }
    return 0;
}
int CompareStringOrdinal(LPCWSTR a, int na, LPCWSTR b, int nb, BOOL ic)
{
    size_t la = na < 0 ? wcslen(a) : (size_t)na, lb = nb < 0 ? wcslen(b) : (size_t)nb;
    for (size_t i = 0; i < la && i < lb; i++) {
        wint_t x = ic ? towupper(a[i]) : (wint_t)a[i], y = ic ? towupper(b[i]) : (wint_t)b[i];
        if (x != y) return x < y ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
    }
    return la == lb ? CSTR_EQUAL : la < lb ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
}
DWORD CharUpperBuffW(LPWSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (wchar_t)towupper(s[i]); return n; }
DWORD CharLowerBuffW(LPWSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (wchar_t)towlower(s[i]); return n; }
int LCMapStringEx(LPCWSTR, DWORD flags, LPCWSTR src, int n, LPWSTR dst, int dn, void *, void *, LPARAM)
{
    size_t len = n < 0 ? wcslen(src) + 1 : (size_t)n;
    if (!dst || !dn) return (int)len;
    if ((int)len > dn) { t_err = ERROR_INSUFFICIENT_BUFFER; return 0; }
    for (size_t i = 0; i < len; i++)
        dst[i] = (wchar_t)((flags & LCMAP_UPPERCASE) ? towupper(src[i]) : (flags & LCMAP_LOWERCASE) ? towlower(src[i]) : src[i]);
    return (int)len;
}

// ---- paths --------------------------------------------------------------------------------------------------------
std::string cogbox_posix_path(const std::string &in)
{
    std::string s = in;
    if (s.rfind("\\\\?\\", 0) == 0 || s.rfind("\\??\\", 0) == 0) s = s.substr(4);
    if (s.size() >= 2 && s[1] == ':' && isalpha((unsigned char)s[0])) {
        s = s.substr(2);
        if (s.empty()) s = "/";
    }
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}
std::string cogbox_posix_path(const std::wstring &w) { return cogbox_posix_path(w_to_utf8(w.data(), w.size())); }
std::wstring cogbox_win_path(const std::string &posix) { return WS(posix); }

// a path that doesn't exist as written: each missing component looked up case-insensitively (as Wine does)
static std::string fix_case(const std::string &p)
{
    struct stat st;
    if (p.empty() || lstat(p.c_str(), &st) == 0) return p;
    std::string out = p[0] == '/' ? "" : ".";
    size_t i = p[0] == '/' ? 1 : 0;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        std::string comp = p.substr(i, j - i);
        if (!comp.empty()) {
            std::string next = out + "/" + comp;
            if (lstat(next.c_str(), &st) != 0) {
                bool found = false;
                if (DIR *d = opendir(out.empty() ? "/" : out.c_str())) {
                    while (dirent *e = readdir(d))
                        if (strcasecmp(e->d_name, comp.c_str()) == 0) { next = out + "/" + e->d_name; found = true; break; }
                    closedir(d);
                }
                if (!found) return p;   // as written: the caller sees "not found" for the right name
            }
            out = next;
        }
        i = j + 1;
    }
    if (p[0] != '/' && out.rfind("./", 0) == 0) out = out.substr(2);
    return out;
}
static std::string P(LPCWSTR w) { return w ? fix_case(cogbox_posix_path(W(w))) : std::string(); }
static std::string Pc(const char *s) { return s ? fix_case(cogbox_posix_path(std::string(s))) : std::string(); }

// ---- handles ------------------------------------------------------------------------------------------------------
namespace {
enum class Kind { File, Find, Thread, Event, Mutex, Process, Mapping, Snapshot, Http };
struct Obj {
    Kind kind;
    std::atomic<int> refs{1};
    explicit Obj(Kind k) : kind(k) {}
    virtual ~Obj() = default;
};
struct Waitable : Obj {
    std::mutex m;
    std::condition_variable cv;
    bool signaled = false;
    bool manual = true;
    using Obj::Obj;
};
struct FileObj : Obj {
    int fd = -1;
    std::string path;
    bool deleteOnClose = false;
    FileObj() : Obj(Kind::File) {}
    ~FileObj() override {
        if (fd >= 0) close(fd);
        if (deleteOnClose && !path.empty()) unlink(path.c_str());
    }
};
struct FindObj : Obj {
    std::vector<WIN32_FIND_DATAW> items;
    size_t next = 0;
    FindObj() : Obj(Kind::Find) {}
};
struct ThreadObj : Waitable {
    LPTHREAD_START_ROUTINE fn = nullptr;
    LPVOID arg = nullptr;
    DWORD code = STILL_ACTIVE;
    ThreadObj() : Waitable(Kind::Thread) {}
};
struct ProcessObj : Obj {
    pid_t pid = 0;
    bool done = false;
    DWORD code = STILL_ACTIVE;
    ProcessObj() : Obj(Kind::Process) {}
    bool poll() {
        if (done) return true;
        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) {
            done = true;
            code = WIFEXITED(st) ? (DWORD)WEXITSTATUS(st) : WIFSIGNALED(st) ? 0xC0000000u | (DWORD)WTERMSIG(st) : 0;
        } else if (r < 0 && errno == ECHILD) {   // not our child: alive while /proc has it
            if (kill(pid, 0) != 0 && errno == ESRCH) { done = true; code = 0; }
        }
        return done;
    }
};
struct MappingObj : Obj {
    int fd = -1;
    bool write = false;
    MappingObj() : Obj(Kind::Mapping) {}
    ~MappingObj() override { if (fd >= 0) close(fd); }
};
struct SnapshotObj : Obj {
    std::vector<PROCESSENTRY32W> procs;
    size_t next = 0;
    SnapshotObj() : Obj(Kind::Snapshot) {}
};
struct HttpObj : Obj {
    int level = 0;   // 0 session, 1 connection, 2 request
    std::string agent, host, method, path;
    int port = 443;
    bool secure = true, noRedirect = false;
    long timeoutMs = 30000;
    std::vector<std::string> headers;
    std::string body, response, rawHeaders;
    long status = 0;
    size_t readAt = 0;
    std::map<std::string, std::string> respHeaders;   // lower-case name -> value (the last one)
    HttpObj *parent = nullptr;
    HttpObj() : Obj(Kind::Http) {}
};
HANDLE pseudo_process = (HANDLE)(intptr_t)-1;   // GetCurrentProcess()
HANDLE pseudo_thread = (HANDLE)(intptr_t)-2;
Obj *obj(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE || h == pseudo_thread) return nullptr;
    return static_cast<Obj *>(h);
}
}  // namespace

BOOL CloseHandle(HANDLE h)
{
    Obj *o = obj(h);
    if (!o) return h == pseudo_process || h == pseudo_thread ? TRUE : (t_err = ERROR_INVALID_HANDLE, FALSE);
    if (o->kind == Kind::Thread) {   // the thread itself holds a reference until it ends
        if (--o->refs == 0) delete o;
        return TRUE;
    }
    if (--o->refs == 0) delete o;
    return TRUE;
}
BOOL DuplicateHandle(HANDLE, HANDLE h, HANDLE, HANDLE *out, DWORD, BOOL, DWORD)
{
    Obj *o = obj(h);
    if (!o) { *out = h; return TRUE; }
    o->refs++;
    *out = h;
    return TRUE;
}

// ---- files --------------------------------------------------------------------------------------------------------
static void unix_to_filetime(const struct timespec &ts, FILETIME *f)
{
    uint64_t t = ((uint64_t)ts.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)ts.tv_nsec / 100;
    f->dwLowDateTime = (DWORD)t;
    f->dwHighDateTime = (DWORD)(t >> 32);
}
static DWORD attrs_of(const std::string &p, struct stat *out = nullptr, DWORD *tag = nullptr)
{
    struct stat ls, st;
    if (lstat(p.c_str(), &ls) != 0) { t_err = win_err(errno); return INVALID_FILE_ATTRIBUTES; }
    DWORD a = 0;
    st = ls;
    if (S_ISLNK(ls.st_mode)) {
        a |= FILE_ATTRIBUTE_REPARSE_POINT;
        if (tag) *tag = IO_REPARSE_TAG_SYMLINK;
        if (stat(p.c_str(), &st) != 0) st = ls;
    }
    if (S_ISDIR(st.st_mode)) a |= FILE_ATTRIBUTE_DIRECTORY;
    if (!(st.st_mode & S_IWUSR)) a |= FILE_ATTRIBUTE_READONLY;
    if (!a) a = FILE_ATTRIBUTE_NORMAL;
    if (out) *out = st;
    t_err = 0;
    return a;
}
DWORD GetFileAttributesW(LPCWSTR path) { return attrs_of(P(path)); }
DWORD GetFileAttributesW(const char *path) { return attrs_of(Pc(path)); }
static BOOL set_attrs(const std::string &p, DWORD a)
{
    struct stat st;
    if (stat(p.c_str(), &st) != 0) return fail_errno();
    mode_t m = st.st_mode & 07777;
    m = (a & FILE_ATTRIBUTE_READONLY) ? (m & ~(mode_t)0222) : (m | S_IWUSR);
    return chmod(p.c_str(), m) == 0 ? ok() : fail_errno();
}
BOOL SetFileAttributesW(LPCWSTR path, DWORD a) { return set_attrs(P(path), a); }
BOOL SetFileAttributesW(const char *path, DWORD a) { return set_attrs(Pc(path), a); }
static BOOL attr_data(const std::string &p, LPVOID out)
{
    struct stat st;
    DWORD a = attrs_of(p, &st);
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    auto *d = static_cast<WIN32_FILE_ATTRIBUTE_DATA *>(out);
    memset(d, 0, sizeof *d);
    d->dwFileAttributes = a;
    unix_to_filetime(st.st_mtim, &d->ftCreationTime);
    unix_to_filetime(st.st_atim, &d->ftLastAccessTime);
    unix_to_filetime(st.st_mtim, &d->ftLastWriteTime);
    uint64_t sz = S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size;
    d->nFileSizeHigh = (DWORD)(sz >> 32);
    d->nFileSizeLow = (DWORD)sz;
    return ok();
}
BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS, LPVOID out) { return attr_data(P(path), out); }
BOOL GetFileAttributesExW(const char *path, GET_FILEEX_INFO_LEVELS, LPVOID out) { return attr_data(Pc(path), out); }

static HANDLE open_file(const std::string &p, DWORD access, DWORD disp, DWORD flags)
{
    struct stat st;
    bool isDir = stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    int of = 0;
    if (isDir) of = O_RDONLY | O_DIRECTORY;
    else {
        bool r = (access & GENERIC_READ) || (access & FILE_READ_ATTRIBUTES) || access == 0;
        bool w = (access & GENERIC_WRITE) || (access & FILE_APPEND_DATA);
        of = (r && w) ? O_RDWR : w ? O_WRONLY : O_RDONLY;
        if ((access & FILE_APPEND_DATA) && !(access & GENERIC_WRITE)) of |= O_APPEND;
        switch (disp) {
        case CREATE_NEW: of |= O_CREAT | O_EXCL; break;
        case CREATE_ALWAYS: of |= O_CREAT | O_TRUNC; break;
        case OPEN_ALWAYS: of |= O_CREAT; break;
        case TRUNCATE_EXISTING: of |= O_TRUNC; break;
        default: break;
        }
    }
    int fd = open(p.c_str(), of | O_CLOEXEC, 0644);
    if (fd < 0) {
        t_err = errno == EEXIST ? ERROR_FILE_EXISTS : win_err(errno);
        if (errno == ENOENT) {   // Windows tells a missing folder from a missing file
            size_t s = p.find_last_of('/');
            struct stat ps;
            if (s != std::string::npos && s > 0 && stat(p.substr(0, s).c_str(), &ps) != 0) t_err = ERROR_PATH_NOT_FOUND;
        }
        return INVALID_HANDLE_VALUE;
    }
    auto *f = new FileObj;
    f->fd = fd;
    f->path = p;
    f->deleteOnClose = (flags & FILE_FLAG_DELETE_ON_CLOSE) != 0;
    t_err = (disp == CREATE_ALWAYS || disp == OPEN_ALWAYS) && !isDir ? 0 : 0;
    return f;
}
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disp, DWORD flags, HANDLE)
{
    return open_file(P(path), access, disp, flags);
}
HANDLE CreateFileW(const char *path, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disp, DWORD flags, HANDLE)
{
    return open_file(Pc(path), access, disp, flags);
}
static FileObj *file(HANDLE h)
{
    Obj *o = obj(h);
    return o && o->kind == Kind::File ? static_cast<FileObj *>(o) : nullptr;
}
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, void *)
{
    FileObj *f = file(h);
    if (got) *got = 0;
    if (!f) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    size_t done = 0;
    while (done < n) {
        ssize_t r = read(f->fd, (char *)buf + done, n - done);
        if (r < 0) { if (errno == EINTR) continue; return fail_errno(); }
        if (r == 0) break;
        done += (size_t)r;
    }
    if (got) *got = (DWORD)done;
    return ok();
}
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD wrote, void *)
{
    FileObj *f = file(h);
    if (wrote) *wrote = 0;
    if (!f) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    size_t done = 0;
    while (done < n) {
        ssize_t r = write(f->fd, (const char *)buf + done, n - done);
        if (r < 0) { if (errno == EINTR) continue; return fail_errno(); }
        done += (size_t)r;
    }
    if (wrote) *wrote = (DWORD)done;
    return ok();
}
BOOL GetFileSizeEx(HANDLE h, PLARGE_INTEGER size)
{
    FileObj *f = file(h);
    struct stat st;
    if (!f || fstat(f->fd, &st) != 0) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    size->QuadPart = st.st_size;
    return ok();
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, PLARGE_INTEGER np, DWORD method)
{
    FileObj *f = file(h);
    if (!f) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    off_t r = lseek(f->fd, (off_t)dist.QuadPart, method == FILE_BEGIN ? SEEK_SET : method == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (r < 0) return fail_errno();
    if (np) np->QuadPart = r;
    return ok();
}
DWORD SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD method)
{
    LARGE_INTEGER d, n;
    d.QuadPart = hi ? (((LONGLONG)*hi) << 32) | (DWORD)lo : (LONGLONG)lo;
    if (!SetFilePointerEx(h, d, &n, method)) return INVALID_SET_FILE_POINTER;
    if (hi) *hi = n.HighPart;
    return n.LowPart;
}
BOOL SetEndOfFile(HANDLE h)
{
    FileObj *f = file(h);
    if (!f) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    off_t at = lseek(f->fd, 0, SEEK_CUR);
    return at >= 0 && ftruncate(f->fd, at) == 0 ? ok() : fail_errno();
}
BOOL FlushFileBuffers(HANDLE h)
{
    FileObj *f = file(h);
    if (!f) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    return fsync(f->fd) == 0 || errno == EINVAL ? ok() : fail_errno();
}
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w)
{
    FileObj *f = file(h);
    struct stat st;
    if (!f || fstat(f->fd, &st) != 0) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    if (c) unix_to_filetime(st.st_mtim, c);
    if (a) unix_to_filetime(st.st_atim, a);
    if (w) unix_to_filetime(st.st_mtim, w);
    return ok();
}
BOOL GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION info)
{
    FileObj *f = file(h);
    struct stat st;
    if (!f || fstat(f->fd, &st) != 0) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    memset(info, 0, sizeof *info);
    info->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    unix_to_filetime(st.st_mtim, &info->ftCreationTime);
    unix_to_filetime(st.st_atim, &info->ftLastAccessTime);
    unix_to_filetime(st.st_mtim, &info->ftLastWriteTime);
    info->dwVolumeSerialNumber = (DWORD)st.st_dev;
    info->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    info->nFileSizeLow = (DWORD)st.st_size;
    info->nNumberOfLinks = (DWORD)st.st_nlink;
    info->nFileIndexHigh = (DWORD)((uint64_t)st.st_ino >> 32);
    info->nFileIndexLow = (DWORD)st.st_ino;
    return ok();
}
DWORD GetFinalPathNameByHandleW(HANDLE h, LPWSTR out, DWORD n, DWORD)
{
    FileObj *f = file(h);
    if (!f) { t_err = ERROR_INVALID_HANDLE; return 0; }
    char buf[4096];
    std::string link = "/proc/self/fd/" + std::to_string(f->fd);
    ssize_t r = readlink(link.c_str(), buf, sizeof buf - 1);
    if (r < 0) { t_err = win_err(errno); return 0; }
    std::wstring w = WS(std::string(buf, (size_t)r));
    if (w.size() + 1 > n) return (DWORD)w.size() + 1;
    wcscpy(out, w.c_str());
    t_err = 0;
    return (DWORD)w.size();
}
static BOOL delete_file(const std::string &p)
{
    struct stat st;
    if (lstat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) { t_err = ERROR_ACCESS_DENIED; return FALSE; }
    return unlink(p.c_str()) == 0 ? ok() : fail_errno();
}
BOOL DeleteFileW(LPCWSTR path) { return delete_file(P(path)); }
BOOL DeleteFileW(const char *path) { return delete_file(Pc(path)); }
static BOOL remove_dir(const std::string &p)
{
    struct stat st;
    if (lstat(p.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) return unlink(p.c_str()) == 0 ? ok() : fail_errno();   // a junction
    return rmdir(p.c_str()) == 0 ? ok() : fail_errno();
}
BOOL RemoveDirectoryW(LPCWSTR path) { return remove_dir(P(path)); }
BOOL RemoveDirectoryW(const char *path) { return remove_dir(Pc(path)); }
static BOOL make_dir(const std::string &p)
{
    if (mkdir(p.c_str(), 0755) == 0) return ok();
    t_err = errno == EEXIST ? ERROR_ALREADY_EXISTS : win_err(errno);
    return FALSE;
}
BOOL CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES) { return make_dir(P(path)); }
BOOL CreateDirectoryW(const char *path, LPSECURITY_ATTRIBUTES) { return make_dir(Pc(path)); }
static BOOL copy_file(const std::string &from, const std::string &to, bool failIfExists)
{
    struct stat st;
    if (failIfExists && lstat(to.c_str(), &st) == 0) { t_err = ERROR_FILE_EXISTS; return FALSE; }
    int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return fail_errno();
    fstat(in, &st);
    std::string tmp = to + ".cogbox-copy";
    int out = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, st.st_mode & 0777);
    if (out < 0) { int e = errno; close(in); errno = e; return fail_errno(); }
    std::vector<char> buf(1 << 20);
    ssize_t r;
    bool good = true;
    while ((r = read(in, buf.data(), buf.size())) > 0)
        if (write(out, buf.data(), (size_t)r) != r) { good = false; break; }
    if (r < 0) good = false;
    int e = errno;
    close(in);
    if (close(out) != 0) good = false;
    if (!good || rename(tmp.c_str(), to.c_str()) != 0) { unlink(tmp.c_str()); errno = e ? e : EIO; return fail_errno(); }
    struct timespec ts[2] = {st.st_atim, st.st_mtim};
    utimensat(AT_FDCWD, to.c_str(), ts, 0);
    return ok();
}
BOOL CopyFileW(LPCWSTR from, LPCWSTR to, BOOL fe) { return copy_file(P(from), cogbox_posix_path(W(to)), fe); }
BOOL CopyFileW(const char *from, const char *to, BOOL fe) { return copy_file(Pc(from), cogbox_posix_path(std::string(to)), fe); }
static BOOL move_file(const std::string &from, const std::string &to, DWORD flags)
{
    struct stat st;
    if (to.empty()) return unlink(from.c_str()) == 0 ? ok() : fail_errno();   // MOVEFILE_DELAY_UNTIL_REBOOT-style delete
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && lstat(to.c_str(), &st) == 0) { t_err = ERROR_ALREADY_EXISTS; return FALSE; }
    if (rename(from.c_str(), to.c_str()) == 0) return ok();
    if (errno == EXDEV && (flags & MOVEFILE_COPY_ALLOWED)) {
        if (!copy_file(from, to, false)) return FALSE;
        unlink(from.c_str());
        return ok();
    }
    return fail_errno();
}
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags) { return move_file(P(from), to ? fix_case(cogbox_posix_path(W(to))) : "", flags); }
BOOL MoveFileExW(const char *from, const char *to, DWORD flags) { return move_file(Pc(from), to ? Pc(to) : "", flags); }
BOOL CreateHardLinkW(LPCWSTR link, LPCWSTR target, LPSECURITY_ATTRIBUTES)
{
    return ::link(P(target).c_str(), cogbox_posix_path(W(link)).c_str()) == 0 ? ok() : fail_errno();
}

static HANDLE find_first(const std::string &pattern, bool dirsOnly, LPWIN32_FIND_DATAW out)
{
    size_t s = pattern.find_last_of('/');
    std::string dir = s == std::string::npos ? "." : (s == 0 ? "/" : pattern.substr(0, s));
    std::string mask = s == std::string::npos ? pattern : pattern.substr(s + 1);
    dir = fix_case(dir);
    if (mask == "*.*") mask = "*";
    bool wild = mask.find_first_of("*?") != std::string::npos;
    auto *f = new FindObj;
    DIR *d = opendir(dir.c_str());
    if (!d) {
        t_err = errno == ENOENT ? ERROR_PATH_NOT_FOUND : win_err(errno);
        delete f;
        return INVALID_HANDLE_VALUE;
    }
    while (dirent *e = readdir(d)) {
        const char *n = e->d_name;
        bool match = wild ? fnmatch(mask.c_str(), n, FNM_CASEFOLD | FNM_PERIOD) == 0 || (mask == "*" && n[0] == '.')
                          : strcasecmp(mask.c_str(), n) == 0;
        if (!match) continue;
        std::string full = (dir == "/" ? "" : dir) + "/" + n;
        struct stat st;
        DWORD tag = 0;
        DWORD a = attrs_of(full, &st, &tag);
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if (dirsOnly && !(a & FILE_ATTRIBUTE_DIRECTORY)) continue;
        WIN32_FIND_DATAW fd;
        memset(&fd, 0, sizeof fd);
        fd.dwFileAttributes = a;
        fd.dwReserved0 = tag;
        unix_to_filetime(st.st_mtim, &fd.ftCreationTime);
        unix_to_filetime(st.st_atim, &fd.ftLastAccessTime);
        unix_to_filetime(st.st_mtim, &fd.ftLastWriteTime);
        uint64_t sz = (a & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (uint64_t)st.st_size;
        fd.nFileSizeHigh = (DWORD)(sz >> 32);
        fd.nFileSizeLow = (DWORD)sz;
        std::wstring wn = WS(n);
        wcsncpy(fd.cFileName, wn.c_str(), MAX_PATH - 1);
        f->items.push_back(fd);
    }
    closedir(d);
    if (f->items.empty()) { delete f; t_err = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    *out = f->items[0];
    f->next = 1;
    t_err = 0;
    return f;
}
HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW out) { return find_first(cogbox_posix_path(W(pattern)), false, out); }
HANDLE FindFirstFileW(const char *pattern, LPWIN32_FIND_DATAW out) { return find_first(cogbox_posix_path(std::string(pattern)), false, out); }
HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS, LPVOID out, FINDEX_SEARCH_OPS op, LPVOID, DWORD)
{
    return find_first(cogbox_posix_path(W(pattern)), op == FindExSearchLimitToDirectories, static_cast<LPWIN32_FIND_DATAW>(out));
}
BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW out)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Find) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *f = static_cast<FindObj *>(o);
    if (f->next >= f->items.size()) { t_err = ERROR_NO_MORE_FILES; return FALSE; }
    *out = f->items[f->next++];
    return ok();
}
BOOL FindClose(HANDLE h) { return CloseHandle(h); }

DWORD GetFullPathNameW(LPCWSTR path, DWORD n, LPWSTR out, LPWSTR *filePart)
{
    std::string p = cogbox_posix_path(W(path));
    if (p.empty() || p[0] != '/') {
        char cwd[4096];
        if (getcwd(cwd, sizeof cwd)) p = std::string(cwd) + "/" + p;
    }
    // normalise "." and ".." and repeated slashes
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        std::string c = p.substr(i, j - i);
        if (c == "..") { if (!parts.empty()) parts.pop_back(); }
        else if (!c.empty() && c != ".") parts.push_back(c);
        i = j + 1;
    }
    std::string r;
    for (auto &c : parts) r += "/" + c;
    if (r.empty()) r = "/";
    if (!p.empty() && p.back() == '/' && r != "/") r += "/";
    std::wstring w = WS(r);
    if (w.size() + 1 > n) return (DWORD)w.size() + 1;
    wcscpy(out, w.c_str());
    if (filePart) {
        wchar_t *s = wcsrchr(out, L'/');
        *filePart = s && s[1] ? s + 1 : nullptr;
    }
    t_err = 0;
    return (DWORD)w.size();
}
DWORD GetShortPathNameW(LPCWSTR path, LPWSTR out, DWORD n)
{
    size_t l = wcslen(path);
    if (l + 1 > n) return (DWORD)l + 1;
    wcscpy(out, path);
    return (DWORD)l;
}
DWORD GetTempPathW(DWORD n, LPWSTR out)
{
    const char *t = getenv("TMPDIR");
    std::wstring w = WS(std::string(t && *t ? t : "/tmp") + "/");
    if (w.size() + 1 > n) return (DWORD)w.size() + 1;
    wcscpy(out, w.c_str());
    return (DWORD)w.size();
}
BOOL GetDiskFreeSpaceExW(LPCWSTR path, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER freeb)
{
    std::string p = P(path);
    struct statvfs v;
    while (statvfs(p.c_str(), &v) != 0) {   // the nearest folder that exists
        size_t s = p.find_last_of('/');
        if (s == std::string::npos || p == "/") return fail_errno();
        p = s == 0 ? "/" : p.substr(0, s);
    }
    if (avail) avail->QuadPart = (ULONGLONG)v.f_bavail * v.f_frsize;
    if (total) total->QuadPart = (ULONGLONG)v.f_blocks * v.f_frsize;
    if (freeb) freeb->QuadPart = (ULONGLONG)v.f_bfree * v.f_frsize;
    return ok();
}
DWORD GetWindowsDirectoryW(LPWSTR out, UINT n) { const wchar_t *s = L"C:\\windows"; if (wcslen(s) + 1 > n) return 11; wcscpy(out, s); return 10; }
DWORD GetSystemDirectoryW(LPWSTR out, UINT n) { const wchar_t *s = L"C:\\windows\\system32"; if (wcslen(s) + 1 > n) return 20; wcscpy(out, s); return 19; }
UINT GetDriveTypeW(LPCWSTR root) { return root && (root[0] == L'Z' || root[0] == L'z') ? DRIVE_FIXED : DRIVE_NO_ROOT_DIR; }
DWORD GetLogicalDrives() { return 1u << 25; }   // Z: only - the whole Linux file system, as under Wine

// a directory junction (games.cpp) becomes a symbolic link: the reparse buffer's substitute name is its target
BOOL DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD inn, LPVOID, DWORD, LPDWORD got, void *)
{
    if (got) *got = 0;
    FileObj *f = file(h);
    if (!f || code != FSCTL_SET_REPARSE_POINT || inn < 16) { t_err = ERROR_NOT_SUPPORTED; return FALSE; }
    const uint8_t *b = static_cast<const uint8_t *>(in);
    uint32_t tag;
    memcpy(&tag, b, 4);
    if (tag != IO_REPARSE_TAG_MOUNT_POINT) { t_err = ERROR_NOT_SUPPORTED; return FALSE; }
    uint16_t subOff, subLen;
    memcpy(&subOff, b + 8, 2);
    memcpy(&subLen, b + 10, 2);
    const uint8_t *names = b + 16;
    if (16u + subOff + subLen > inn) { t_err = ERROR_INVALID_PARAMETER; return FALSE; }
    std::wstring target;
    for (uint16_t k = 0; k + 1 < subLen; k += 2) target.push_back((wchar_t)(names[subOff + k] | (names[subOff + k + 1] << 8)));
    std::string t = fix_case(cogbox_posix_path(w_to_utf8(target.data(), target.size())));
    std::string at = f->path;
    close(f->fd);
    f->fd = -1;
    if (rmdir(at.c_str()) != 0 && errno != ENOENT) return fail_errno();
    return symlink(t.c_str(), at.c_str()) == 0 ? ok() : fail_errno();
}

// file mappings: the whole file, mmap'ed
static std::mutex g_mapsLock;
static std::map<const void *, size_t> g_maps;
HANDLE CreateFileMappingW(HANDLE fh, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD, DWORD, LPCWSTR)
{
    FileObj *f = file(fh);
    if (!f) { t_err = ERROR_INVALID_HANDLE; return nullptr; }
    auto *m = new MappingObj;
    m->fd = dup(f->fd);
    m->write = (protect & PAGE_READWRITE) != 0;
    return m;
}
HANDLE OpenFileMappingW(DWORD, BOOL, LPCWSTR) { t_err = ERROR_FILE_NOT_FOUND; return nullptr; }
LPVOID MapViewOfFile(HANDLE mh, DWORD access, DWORD offHi, DWORD offLo, SIZE_T n)
{
    Obj *o = obj(mh);
    if (!o || o->kind != Kind::Mapping) { t_err = ERROR_INVALID_HANDLE; return nullptr; }
    auto *m = static_cast<MappingObj *>(o);
    struct stat st;
    if (fstat(m->fd, &st) != 0) { fail_errno(); return nullptr; }
    off_t off = (off_t)(((uint64_t)offHi << 32) | offLo);
    size_t len = n ? n : (size_t)(st.st_size - off);
    if (!len) { t_err = ERROR_INVALID_PARAMETER; return nullptr; }
    void *p = mmap(nullptr, len, PROT_READ | ((access & FILE_MAP_WRITE) && m->write ? PROT_WRITE : 0), MAP_SHARED, m->fd, off);
    if (p == MAP_FAILED) { fail_errno(); return nullptr; }
    std::lock_guard<std::mutex> l(g_mapsLock);
    g_maps[p] = len;
    return p;
}
BOOL UnmapViewOfFile(LPCVOID p)
{
    std::lock_guard<std::mutex> l(g_mapsLock);
    auto it = g_maps.find(p);
    if (it == g_maps.end()) { t_err = ERROR_INVALID_PARAMETER; return FALSE; }
    munmap(const_cast<void *>(p), it->second);
    g_maps.erase(it);
    return TRUE;
}

FILE *_wfopen(const wchar_t *path, const wchar_t *mode)
{
    std::string m = W(mode);
    m.erase(std::remove(m.begin(), m.end(), 'b'), m.end());   // no text mode here; 'b' is accepted but drop ccs=...
    size_t c = m.find(',');
    if (c != std::string::npos) m = m.substr(0, c);
    std::string p = m[0] == 'r' ? P(path) : fix_case(cogbox_posix_path(W(path)));
    return fopen(p.c_str(), m.c_str());
}
FILE *_wfopen(const char *path, const wchar_t *mode)
{
    std::wstring wp = WS(path ? path : "");
    return _wfopen(wp.c_str(), mode);
}
int _wremove(const wchar_t *path) { return remove(P(path).c_str()); }
int _wremove(const char *path) { return remove(Pc(path).c_str()); }
int _wrename(const wchar_t *from, const wchar_t *to) { return rename(P(from).c_str(), cogbox_posix_path(W(to)).c_str()); }

// ---- synchronisation ----------------------------------------------------------------------------------------------
void InitializeCriticalSection(LPCRITICAL_SECTION cs)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&cs->m, &a);
    pthread_mutexattr_destroy(&a);
    cs->init = true;
}
BOOL InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD) { InitializeCriticalSection(cs); return TRUE; }
void EnterCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_lock(&cs->m); }
void LeaveCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_unlock(&cs->m); }
void DeleteCriticalSection(LPCRITICAL_SECTION cs) { if (cs->init) pthread_mutex_destroy(&cs->m); cs->init = false; }

static void *thread_main(void *p)
{
    auto *t = static_cast<ThreadObj *>(p);
    DWORD code = t->fn(t->arg);
    {
        std::lock_guard<std::mutex> l(t->m);
        t->code = code;
        t->signaled = true;
    }
    t->cv.notify_all();
    if (--t->refs == 0) delete t;   // the thread's own reference
    return nullptr;
}
HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD, LPDWORD tid)
{
    auto *t = new ThreadObj;
    t->fn = fn;
    t->arg = arg;
    t->refs = 2;   // the caller's handle + the running thread
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (stack) pthread_attr_setstacksize(&a, std::max<size_t>(stack, 1 << 20));
    pthread_t th;
    int r = pthread_create(&th, &a, thread_main, t);
    pthread_attr_destroy(&a);
    if (r != 0) { delete t; t_err = ERROR_NOT_ENOUGH_MEMORY; return nullptr; }
    if (tid) *tid = (DWORD)(uintptr_t)th;
    return t;
}
BOOL GetExitCodeThread(HANDLE h, LPDWORD code)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Thread) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *t = static_cast<ThreadObj *>(o);
    std::lock_guard<std::mutex> l(t->m);
    *code = t->signaled ? t->code : STILL_ACTIVE;
    return TRUE;
}
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, LPCWSTR)
{
    auto *e = new Waitable(Kind::Event);
    e->manual = manual != 0;
    e->signaled = initial != 0;
    return e;
}
BOOL SetEvent(HANDLE h)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Event) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *e = static_cast<Waitable *>(o);
    { std::lock_guard<std::mutex> l(e->m); e->signaled = true; }
    e->cv.notify_all();
    return TRUE;
}
BOOL ResetEvent(HANDLE h)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Event) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *e = static_cast<Waitable *>(o);
    std::lock_guard<std::mutex> l(e->m);
    e->signaled = false;
    return TRUE;
}
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES, BOOL owner, LPCWSTR)
{
    auto *m = new Waitable(Kind::Mutex);   // an auto-reset event: enough for the launcher's single-owner use
    m->manual = false;
    m->signaled = !owner;
    return m;
}
BOOL ReleaseMutex(HANDLE h)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Mutex) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *m = static_cast<Waitable *>(o);
    { std::lock_guard<std::mutex> l(m->m); m->signaled = true; }
    m->cv.notify_all();
    return TRUE;
}
// one object, once: true if signalled (and consumed, for auto-reset objects)
static bool try_once(Obj *o)
{
    if (o->kind == Kind::Process) return static_cast<ProcessObj *>(o)->poll();
    if (o->kind == Kind::Thread || o->kind == Kind::Event || o->kind == Kind::Mutex) {
        auto *w = static_cast<Waitable *>(o);
        std::lock_guard<std::mutex> l(w->m);
        if (!w->signaled) return false;
        if (!w->manual) w->signaled = false;
        return true;
    }
    return true;
}
DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    Obj *o = obj(h);
    if (!o) { t_err = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
    if (o->kind == Kind::Thread || o->kind == Kind::Event || o->kind == Kind::Mutex) {
        auto *w = static_cast<Waitable *>(o);
        std::unique_lock<std::mutex> l(w->m);
        auto pred = [w] { return w->signaled; };
        if (ms == INFINITE) w->cv.wait(l, pred);
        else if (!w->cv.wait_for(l, std::chrono::milliseconds(ms), pred)) return WAIT_TIMEOUT;
        if (!w->manual) w->signaled = false;
        return WAIT_OBJECT_0;
    }
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms == INFINITE ? 0 : ms);
    for (;;) {
        if (try_once(o)) return WAIT_OBJECT_0;
        if (ms != INFINITE && std::chrono::steady_clock::now() >= end) return WAIT_TIMEOUT;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms)
{
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms == INFINITE ? 0 : ms);
    std::vector<bool> done(n, false);
    for (;;) {
        DWORD count = 0;
        for (DWORD i = 0; i < n; i++) {
            Obj *o = obj(hs[i]);
            if (!o) { t_err = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
            if (!done[i] && try_once(o)) {
                if (!all) return WAIT_OBJECT_0 + i;
                done[i] = true;
            }
            if (done[i]) count++;
        }
        if (all && count == n) return WAIT_OBJECT_0;
        if (ms != INFINITE && std::chrono::steady_clock::now() >= end) return WAIT_TIMEOUT;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
DWORD GetCurrentThreadId() { return (DWORD)gettid(); }
DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
HANDLE GetCurrentProcess() { return pseudo_process; }
HANDLE GetCurrentThread() { return pseudo_thread; }

// ---- processes ----------------------------------------------------------------------------------------------------
LPWSTR *CommandLineToArgvW(LPCWSTR cmd, int *argc)
{
    std::vector<std::wstring> args;
    std::wstring cur;
    bool inq = false, any = false;
    for (const wchar_t *p = cmd; p && *p; p++) {
        if (*p == L'\\') {
            size_t bs = 0;
            while (p[bs] == L'\\') bs++;
            if (p[bs] == L'"') {
                cur.append(bs / 2, L'\\');
                if (bs % 2) { cur.push_back(L'"'); p += bs; }
                else p += bs - 1;
            } else { cur.append(bs, L'\\'); p += bs - 1; }
            any = true;
        } else if (*p == L'"') { inq = !inq; any = true; }
        else if ((*p == L' ' || *p == L'\t') && !inq) { if (any) { args.push_back(cur); cur.clear(); any = false; } }
        else { cur.push_back(*p); any = true; }
    }
    if (any) args.push_back(cur);
    size_t bytes = (args.size() + 1) * sizeof(LPWSTR);
    for (auto &a : args) bytes += (a.size() + 1) * sizeof(wchar_t);
    auto **out = static_cast<LPWSTR *>(malloc(bytes));
    auto *s = reinterpret_cast<wchar_t *>(out + args.size() + 1);
    for (size_t i = 0; i < args.size(); i++) {
        out[i] = s;
        wcscpy(s, args[i].c_str());
        s += args[i].size() + 1;
    }
    out[args.size()] = nullptr;
    if (argc) *argc = (int)args.size();
    return out;
}
HLOCAL LocalFree(HLOCAL p) { free(p); return nullptr; }
void CoTaskMemFree(LPVOID p) { free(p); }

BOOL CreateProcessW(LPCWSTR app, LPWSTR cmdline, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD flags,
                    LPVOID env, LPCWSTR cwd, LPSTARTUPINFOW, LPPROCESS_INFORMATION pi)
{
    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(cmdline ? cmdline : app, &argc);
    std::vector<std::string> args;
    for (int i = 0; i < argc; i++) args.push_back(W(wargv[i]));
    LocalFree(wargv);
    std::string exe = app ? P(app) : (args.empty() ? "" : Pc(args[0].c_str()));
    if (exe.empty()) { t_err = ERROR_FILE_NOT_FOUND; return FALSE; }
    if (!args.empty()) args[0] = exe;
    std::vector<char *> argv;
    for (auto &a : args) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    std::vector<std::string> envs;
    std::vector<char *> envp;
    if (env) {
        if (flags & CREATE_UNICODE_ENVIRONMENT)
            for (const wchar_t *e = static_cast<const wchar_t *>(env); *e; e += wcslen(e) + 1) envs.push_back(W(e));
        else
            for (const char *e = static_cast<const char *>(env); *e; e += strlen(e) + 1) envs.push_back(e);
        for (auto &e : envs) envp.push_back(&e[0]);
        envp.push_back(nullptr);
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    std::string dir = cwd ? P(cwd) : "";
    if (!dir.empty()) posix_spawn_file_actions_addchdir_np(&fa, dir.c_str());
    pid_t pid = 0;
    int r = posix_spawnp(&pid, exe.c_str(), &fa, nullptr, argv.data(), env ? envp.data() : environ);
    posix_spawn_file_actions_destroy(&fa);
    if (r != 0) { t_err = win_err(r); return FALSE; }
    auto *p = new ProcessObj;
    p->pid = pid;
    if (pi) {
        pi->hProcess = p;
        pi->hThread = nullptr;
        pi->dwProcessId = (DWORD)pid;
        pi->dwThreadId = 0;
    } else CloseHandle(p);
    return ok();
}
DWORD GetProcessId(HANDLE h)
{
    if (h == pseudo_process) return (DWORD)getpid();
    Obj *o = obj(h);
    return o && o->kind == Kind::Process ? (DWORD)static_cast<ProcessObj *>(o)->pid : 0;
}
HANDLE OpenProcess(DWORD, BOOL, DWORD pid)
{
    if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) { t_err = ERROR_INVALID_PARAMETER; return nullptr; }
    auto *p = new ProcessObj;
    p->pid = (pid_t)pid;
    return p;
}
BOOL TerminateProcess(HANDLE h, UINT code)
{
    if (h == pseudo_process) _exit((int)code);
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Process) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    return kill(static_cast<ProcessObj *>(o)->pid, SIGKILL) == 0 ? ok() : fail_errno();
}
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Process) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *p = static_cast<ProcessObj *>(o);
    p->poll();
    *code = p->done ? p->code : STILL_ACTIVE;
    return TRUE;
}
HANDLE CreateToolhelp32Snapshot(DWORD, DWORD)
{
    auto *s = new SnapshotObj;
    if (DIR *d = opendir("/proc")) {
        while (dirent *e = readdir(d)) {
            if (!isdigit((unsigned char)e->d_name[0])) continue;
            PROCESSENTRY32W pe;
            memset(&pe, 0, sizeof pe);
            pe.dwSize = sizeof pe;
            pe.th32ProcessID = (DWORD)atoi(e->d_name);
            std::string name;
            // the first command-line word's file name (a Wine program: its .exe), else the short comm name
            std::string cmd;
            if (FILE *f = fopen(("/proc/" + std::string(e->d_name) + "/cmdline").c_str(), "rb")) {
                char buf[4096];
                size_t n = fread(buf, 1, sizeof buf - 1, f);
                fclose(f);
                buf[n] = 0;
                cmd = buf;
            }
            if (!cmd.empty()) {
                size_t s2 = cmd.find_last_of("/\\");
                name = s2 == std::string::npos ? cmd : cmd.substr(s2 + 1);
            } else if (FILE *f = fopen(("/proc/" + std::string(e->d_name) + "/comm").c_str(), "r")) {
                char buf[64] = {};
                if (fgets(buf, sizeof buf, f)) name = buf;
                fclose(f);
                while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) name.pop_back();
            }
            if (name.empty()) continue;
            std::wstring wn = WS(name);
            wcsncpy(pe.szExeFile, wn.c_str(), MAX_PATH - 1);
            s->procs.push_back(pe);
        }
        closedir(d);
    }
    return s;
}
BOOL Process32FirstW(HANDLE h, LPPROCESSENTRY32W e)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Snapshot) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *s = static_cast<SnapshotObj *>(o);
    s->next = 0;
    return Process32NextW(h, e);
}
BOOL Process32NextW(HANDLE h, LPPROCESSENTRY32W e)
{
    Obj *o = obj(h);
    if (!o || o->kind != Kind::Snapshot) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    auto *s = static_cast<SnapshotObj *>(o);
    if (s->next >= s->procs.size()) { t_err = ERROR_NO_MORE_FILES; return FALSE; }
    *e = s->procs[s->next++];
    return TRUE;
}

// ---- time ---------------------------------------------------------------------------------------------------------
static void tm_to_systemtime(const struct tm &t, long nsec, LPSYSTEMTIME s)
{
    s->wYear = (WORD)(t.tm_year + 1900);
    s->wMonth = (WORD)(t.tm_mon + 1);
    s->wDayOfWeek = (WORD)t.tm_wday;
    s->wDay = (WORD)t.tm_mday;
    s->wHour = (WORD)t.tm_hour;
    s->wMinute = (WORD)t.tm_min;
    s->wSecond = (WORD)t.tm_sec;
    s->wMilliseconds = (WORD)(nsec / 1000000);
}
void GetLocalTime(LPSYSTEMTIME s)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm t;
    localtime_r(&ts.tv_sec, &t);
    tm_to_systemtime(t, ts.tv_nsec, s);
}
void GetSystemTime(LPSYSTEMTIME s)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm t;
    gmtime_r(&ts.tv_sec, &t);
    tm_to_systemtime(t, ts.tv_nsec, s);
}
void GetSystemTimeAsFileTime(LPFILETIME f)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    unix_to_filetime(ts, f);
}
BOOL FileTimeToSystemTime(const FILETIME *f, LPSYSTEMTIME s)
{
    uint64_t t = ((uint64_t)f->dwHighDateTime << 32) | f->dwLowDateTime;
    time_t sec = (time_t)(t / 10000000ull) - 11644473600ll;
    struct tm tm;
    gmtime_r(&sec, &tm);
    tm_to_systemtime(tm, (long)(t % 10000000ull) * 100, s);
    return TRUE;
}
BOOL SystemTimeToFileTime(const SYSTEMTIME *s, LPFILETIME f)
{
    struct tm t = {};
    t.tm_year = s->wYear - 1900;
    t.tm_mon = s->wMonth - 1;
    t.tm_mday = s->wDay;
    t.tm_hour = s->wHour;
    t.tm_min = s->wMinute;
    t.tm_sec = s->wSecond;
    struct timespec ts = {timegm(&t), (long)s->wMilliseconds * 1000000};
    unix_to_filetime(ts, f);
    return TRUE;
}
BOOL FileTimeToLocalFileTime(const FILETIME *in, LPFILETIME out)
{
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    uint64_t v = (((uint64_t)in->dwHighDateTime << 32) | in->dwLowDateTime) + (int64_t)t.tm_gmtoff * 10000000ll;
    out->dwLowDateTime = (DWORD)v;
    out->dwHighDateTime = (DWORD)(v >> 32);
    return TRUE;
}
DWORD GetTickCount() { return (DWORD)GetTickCount64(); }
ULONGLONG GetTickCount64()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (ULONGLONG)ts.tv_sec * 1000 + (ULONGLONG)ts.tv_nsec / 1000000;
}
BOOL QueryPerformanceCounter(LARGE_INTEGER *c)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    c->QuadPart = (LONGLONG)ts.tv_sec * 1000000000ll + ts.tv_nsec;
    return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000ll; return TRUE; }
DWORD GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz)
{
    memset(tz, 0, sizeof *tz);
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    tz->Bias = -(LONG)(t.tm_gmtoff / 60);
    std::wstring n = WS(t.tm_zone ? t.tm_zone : "");
    wcsncpy(tz->StandardName, n.c_str(), 31);
    return t.tm_isdst > 0 ? TIME_ZONE_ID_DAYLIGHT : TIME_ZONE_ID_STANDARD;
}

// ---- environment, modules, system ---------------------------------------------------------------------------------
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR out, DWORD n)
{
    const char *v = getenv(W(name).c_str());
    if (!v) { t_err = ERROR_ENVVAR_NOT_FOUND; return 0; }
    std::wstring w = WS(v);
    if (!out || w.size() + 1 > n) return (DWORD)w.size() + 1;
    wcscpy(out, w.c_str());
    t_err = 0;
    return (DWORD)w.size();
}
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR out, DWORD n)
{
    const char *v = getenv(name);
    if (!v) { t_err = ERROR_ENVVAR_NOT_FOUND; return 0; }
    size_t l = strlen(v);
    if (!out || l + 1 > n) return (DWORD)l + 1;
    memcpy(out, v, l + 1);
    t_err = 0;
    return (DWORD)l;
}
BOOL SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value)
{
    return (value ? setenv(W(name).c_str(), W(value).c_str(), 1) : unsetenv(W(name).c_str())) == 0 ? ok() : fail_errno();
}
LPWSTR GetEnvironmentStringsW()
{
    std::wstring block;
    for (char **e = environ; e && *e; e++) { block += WS(*e); block.push_back(0); }
    block.push_back(0);
    auto *p = static_cast<wchar_t *>(malloc(block.size() * sizeof(wchar_t)));
    memcpy(p, block.data(), block.size() * sizeof(wchar_t));
    return p;
}
BOOL FreeEnvironmentStringsW(LPWSTR p) { free(p); return TRUE; }
LPWSTR GetCommandLineW()
{
    static std::wstring line = [] {
        std::wstring l;
        if (FILE *f = fopen("/proc/self/cmdline", "rb")) {
            std::string all;
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n);
            fclose(f);
            size_t i = 0;
            while (i < all.size()) {
                std::string a = all.c_str() + i;
                i += a.size() + 1;
                if (!l.empty()) l += L' ';
                bool q = a.empty() || a.find_first_of(" \t\"") != std::string::npos;
                std::wstring wa = WS(a);
                if (q) {
                    l += L'"';
                    for (wchar_t c : wa) { if (c == L'"') l += L'\\'; l += c; }
                    l += L'"';
                } else l += wa;
            }
        }
        return l;
    }();
    return &line[0];
}

static std::string dll_to_so(const std::string &name)
{
    std::string n = name;
    for (auto &c : n) c = (char)tolower((unsigned char)c);
    size_t s = n.find_last_of("/\\");
    if (s != std::string::npos) n = n.substr(s + 1);
    if (n == "vulkan-1.dll") return "libvulkan.so.1";
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".dll") == 0) return "";   // a Windows DLL: not here
    return name;
}
HMODULE LoadLibraryA(LPCSTR name)
{
    std::string so = dll_to_so(name ? name : "");
    if (so.empty()) { t_err = ERROR_FILE_NOT_FOUND; return nullptr; }
    void *h = dlopen(so.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) t_err = ERROR_FILE_NOT_FOUND;
    return h;
}
HMODULE LoadLibraryW(LPCWSTR name) { return LoadLibraryA(W(name).c_str()); }
HMODULE LoadLibraryExW(LPCWSTR name, HANDLE, DWORD flags)
{
    if (flags & (LOAD_LIBRARY_AS_DATAFILE | DONT_RESOLVE_DLL_REFERENCES)) { t_err = ERROR_NOT_SUPPORTED; return nullptr; }
    return LoadLibraryW(name);
}
// ntdll.dll: the launcher asks Wine's ntdll whether it runs on Linux (wine_get_version, wine_get_host_version) and starts
// the native games through __wine_unix_spawnvp. Natively on Linux the answers are the same as under Proton, so every
// Linux path the launcher already has (tested under Proton) is the one it takes.
static int g_ntdll_tag;
#define NTDLL_HANDLE ((HMODULE)&g_ntdll_tag)
static const char *nt_wine_get_version() { return "native"; }
static const char *nt_wine_get_build_id() { return "COGBox-linux native"; }
static void nt_wine_get_host_version(const char **sys, const char **rel)
{
    static struct utsname u;
    static bool got = uname(&u) == 0;
    if (sys) *sys = got ? u.sysname : "Linux";
    if (rel) *rel = got ? u.release : "";
}
static LONG nt_wine_unix_spawnvp(char *const argv[], int wait)
{
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv, environ) != 0) return -1;
    if (!wait) return 0;
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
FARPROC GetProcAddress(HMODULE m, LPCSTR name)
{
    if (!m || !name) return nullptr;
    if (m == NTDLL_HANDLE) {
        if (!strcmp(name, "wine_get_version")) return (FARPROC)(void *)nt_wine_get_version;
        if (!strcmp(name, "wine_get_build_id")) return (FARPROC)(void *)nt_wine_get_build_id;
        if (!strcmp(name, "wine_get_host_version")) return (FARPROC)(void *)nt_wine_get_host_version;
        if (!strcmp(name, "__wine_unix_spawnvp")) return (FARPROC)(void *)nt_wine_unix_spawnvp;
        return nullptr;
    }
    return dlsym(m, name);
}
BOOL FreeLibrary(HMODULE m) { return m && m != NTDLL_HANDLE && dlclose(m) == 0; }
static HMODULE module_handle(const std::string &name)
{
    std::string n = name;
    for (auto &c : n) c = (char)tolower((unsigned char)c);
    if (n == "ntdll.dll" || n == "ntdll") return NTDLL_HANDLE;
    return nullptr;   // no other Windows modules here
}
HMODULE GetModuleHandleA(LPCSTR name) { return name ? module_handle(name) : nullptr; }
HMODULE GetModuleHandleW(LPCWSTR name) { return name ? module_handle(W(name)) : nullptr; }
BOOL GetModuleHandleExW(DWORD, LPCWSTR, HMODULE *out) { if (out) *out = nullptr; t_err = ERROR_NOT_SUPPORTED; return FALSE; }
// The launcher keeps everything beside its exe. In the AppImage the program is read-only, so COGBOX_HOME (set by
// AppRun) names the writable folder that plays the part of the exe's folder.
DWORD GetModuleFileNameW(HMODULE, LPWSTR out, DWORD n)
{
    std::string path;
    char buf[4096];
    ssize_t r = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (r > 0) path.assign(buf, (size_t)r);
    if (const char *home = getenv("COGBOX_HOME"); home && *home) {
        size_t s = path.find_last_of('/');
        path = std::string(home) + "/" + (s == std::string::npos ? path : path.substr(s + 1));
    }
    std::wstring w = WS(path);
    if (w.size() + 1 > n) {
        wcsncpy(out, w.c_str(), n ? n - 1 : 0);
        if (n) out[n - 1] = 0;
        t_err = ERROR_INSUFFICIENT_BUFFER;
        return n;
    }
    wcscpy(out, w.c_str());
    t_err = 0;
    return (DWORD)w.size();
}
void GetSystemInfo(LPSYSTEM_INFO si)
{
    memset(si, 0, sizeof *si);
    si->wProcessorArchitecture = 9;   // x64
    si->dwPageSize = (DWORD)sysconf(_SC_PAGESIZE);
    si->dwNumberOfProcessors = (DWORD)sysconf(_SC_NPROCESSORS_ONLN);
    si->dwAllocationGranularity = 65536;
}
BOOL GlobalMemoryStatusEx(LPMEMORYSTATUSEX m)
{
    struct sysinfo s;
    if (sysinfo(&s) != 0) return fail_errno();
    m->ullTotalPhys = (DWORDLONG)s.totalram * s.mem_unit;
    m->ullAvailPhys = (DWORDLONG)(s.freeram + s.bufferram) * s.mem_unit;
    m->ullTotalPageFile = m->ullTotalPhys + (DWORDLONG)s.totalswap * s.mem_unit;
    m->ullAvailPageFile = m->ullAvailPhys + (DWORDLONG)s.freeswap * s.mem_unit;
    m->ullTotalVirtual = m->ullAvailVirtual = 1ull << 47;
    m->dwMemoryLoad = m->ullTotalPhys ? (DWORD)(100 - m->ullAvailPhys * 100 / m->ullTotalPhys) : 0;
    return TRUE;
}
BOOL IsProcessorFeaturePresent(DWORD f)
{
    __builtin_cpu_init();
    switch (f) {
    case PF_SSE3_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse3");
    case PF_SSSE3_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("ssse3");
    case PF_SSE4_1_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse4.1");
    case PF_SSE4_2_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse4.2");
    case PF_AVX_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("avx");
    case PF_AVX2_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("avx2");
    case PF_AVX512F_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("avx512f");
    default: return FALSE;
    }
}
LANGID GetUserDefaultUILanguage()
{
    const char *v = getenv("LC_ALL");
    if (!v || !*v) v = getenv("LC_MESSAGES");
    if (!v || !*v) v = getenv("LANG");
    std::string l = v ? v : "";
    auto is = [&](const char *p) { return l.rfind(p, 0) == 0; };
    if (is("pt_BR")) return MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE_BRAZILIAN);
    if (is("pt")) return MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE);
    if (is("de")) return MAKELANGID(LANG_GERMAN, SUBLANG_DEFAULT);
    if (is("es_MX")) return MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MEXICAN);
    if (is("es")) return MAKELANGID(LANG_SPANISH, SUBLANG_DEFAULT);
    if (is("fr")) return MAKELANGID(LANG_FRENCH, SUBLANG_DEFAULT);
    if (is("it")) return MAKELANGID(LANG_ITALIAN, SUBLANG_DEFAULT);
    if (is("ja")) return MAKELANGID(LANG_JAPANESE, SUBLANG_DEFAULT);
    if (is("ko")) return MAKELANGID(LANG_KOREAN, SUBLANG_DEFAULT);
    if (is("pl")) return MAKELANGID(LANG_POLISH, SUBLANG_DEFAULT);
    if (is("ru")) return MAKELANGID(LANG_RUSSIAN, SUBLANG_DEFAULT);
    if (is("hu")) return MAKELANGID(LANG_HUNGARIAN, SUBLANG_DEFAULT);
    if (is("cs")) return MAKELANGID(LANG_CZECH, SUBLANG_DEFAULT);
    if (is("nl")) return MAKELANGID(LANG_DUTCH, SUBLANG_DEFAULT);
    if (is("tr")) return MAKELANGID(LANG_TURKISH, SUBLANG_DEFAULT);
    if (is("zh_TW") || is("zh_HK")) return MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL);
    if (is("zh")) return MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
    return MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT);
}
LANGID GetUserDefaultLangID() { return GetUserDefaultUILanguage(); }

// ---- absent Windows features: the callers' fallbacks take over ----------------------------------------------------
DWORD GetFileVersionInfoSizeW(LPCWSTR, LPDWORD h) { if (h) *h = 0; t_err = ERROR_NOT_SUPPORTED; return 0; }
BOOL GetFileVersionInfoW(LPCWSTR, DWORD, DWORD, LPVOID) { t_err = ERROR_NOT_SUPPORTED; return FALSE; }
BOOL VerQueryValueW(LPCVOID, LPCWSTR, LPVOID *out, PUINT len) { if (out) *out = nullptr; if (len) *len = 0; return FALSE; }
LONG RegOpenKeyExW(HKEY, LPCWSTR, DWORD, DWORD, HKEY *out) { if (out) *out = nullptr; return ERROR_FILE_NOT_FOUND; }
LONG RegCreateKeyExW(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, HKEY *out, LPDWORD) { if (out) *out = nullptr; return ERROR_ACCESS_DENIED; }
LONG RegQueryValueExW(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegGetValueW(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegGetValueA(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegSetValueExW(HKEY, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD) { return ERROR_ACCESS_DENIED; }
LONG RegDeleteValueW(HKEY, LPCWSTR) { return ERROR_FILE_NOT_FOUND; }
LONG RegCloseKey(HKEY) { return ERROR_SUCCESS; }
BOOL OpenProcessToken(HANDLE, DWORD, HANDLE *out) { if (out) *out = nullptr; t_err = ERROR_NOT_SUPPORTED; return FALSE; }
BOOL GetTokenInformation(HANDLE, TOKEN_INFORMATION_CLASS, LPVOID, DWORD, LPDWORD) { t_err = ERROR_NOT_SUPPORTED; return FALSE; }
BOOL IsWow64Process(HANDLE, PBOOL wow) { if (wow) *wow = FALSE; return TRUE; }
HWND GetForegroundWindow() { return nullptr; }
BOOL SetForegroundWindow(HWND) { return FALSE; }
BOOL BringWindowToTop(HWND) { return FALSE; }
HWND SetFocus(HWND) { return nullptr; }
BOOL IsIconic(HWND) { return FALSE; }
BOOL IsWindow(HWND w) { return w != nullptr; }
BOOL IsWindowVisible(HWND w) { return w != nullptr; }
BOOL ShowWindow(HWND, int) { return FALSE; }
BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return FALSE; }
DWORD GetWindowThreadProcessId(HWND, LPDWORD pid) { if (pid) *pid = 0; return 0; }
BOOL AttachThreadInput(DWORD, DWORD, BOOL) { return FALSE; }
UINT SendInput(UINT, LPINPUT, int) { return 0; }
int GetSystemMetrics(int) { return 0; }
int MessageBoxW(HWND, LPCWSTR text, LPCWSTR caption, UINT type)
{
    fprintf(stderr, "[%s] %s\n", W(caption).c_str(), W(text).c_str());
    return (type & MB_YESNO) ? IDNO : IDOK;
}
int MessageBoxA(HWND, LPCSTR text, LPCSTR caption, UINT type)
{
    fprintf(stderr, "[%s] %s\n", caption ? caption : "", text ? text : "");
    return (type & MB_YESNO) ? IDNO : IDOK;
}
// "open" a file, folder or address with the desktop's handler (xdg-open), as Explorer would
HINSTANCE ShellExecuteW(HWND, LPCWSTR, LPCWSTR file, LPCWSTR, LPCWSTR, INT)
{
    std::string f = W(file);
    std::string target = f.find("://") != std::string::npos || f.rfind("mailto:", 0) == 0 ? f : P(file);
    pid_t pid = 0;
    const char *argv[] = {"xdg-open", target.c_str(), nullptr};
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, const_cast<char **>(argv), environ) != 0) return (HINSTANCE)(intptr_t)2;
    std::thread([pid] { int st; waitpid(pid, &st, 0); }).detach();   // no zombie
    return (HINSTANCE)(intptr_t)33;
}

const GUID IID_IShellLinkW{}, IID_IPersistFile{}, IID_IFileOpenDialog{}, IID_IFileSaveDialog{}, IID_IShellItem{};
const GUID CLSID_ShellLink{}, CLSID_FileOpenDialog{}, CLSID_FileSaveDialog{};
const GUID FOLDERID_Desktop{1}, FOLDERID_Documents{2}, FOLDERID_LocalAppData{3}, FOLDERID_RoamingAppData{4};
const GUID IID_IDXGIFactory1{}, IID_IDXGIDevice{};
HRESULT CoInitializeEx(LPVOID, DWORD) { return S_OK; }
void CoUninitialize() {}
HRESULT CoCreateInstance(REFCLSID, void *, DWORD, REFIID, LPVOID *out) { if (out) *out = nullptr; return E_NOTIMPL; }
HRESULT SHCreateItemFromParsingName(PCWSTR, void *, REFIID, void **out) { if (out) *out = nullptr; return E_NOTIMPL; }
HRESULT CreateDXGIFactory1(REFIID, void **out) { if (out) *out = nullptr; return E_NOTIMPL; }

static std::string xdg_dir(const char *kind, const char *fallback)
{
    std::string out;
    std::string cmd = std::string("xdg-user-dir ") + kind + " 2>/dev/null";
    if (FILE *p = popen(cmd.c_str(), "r")) {
        char buf[4096] = {};
        if (fgets(buf, sizeof buf, p)) out = buf;
        pclose(p);
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    }
    if (out.empty()) {
        const char *home = getenv("HOME");
        out = std::string(home ? home : "/tmp") + "/" + fallback;
    }
    return out;
}
static std::string known_folder(int which)
{
    const char *home = getenv("HOME");
    std::string h = home ? home : "/tmp";
    switch (which) {
    case 1: return xdg_dir("DESKTOP", "Desktop");
    case 2: return xdg_dir("DOCUMENTS", "Documents");
    case 3: { const char *d = getenv("XDG_DATA_HOME"); return d && *d ? d : h + "/.local/share"; }
    case 4: { const char *d = getenv("XDG_CONFIG_HOME"); return d && *d ? d : h + "/.config"; }
    default: return h;
    }
}
HRESULT SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD, HANDLE, PWSTR *out)
{
    std::wstring w = WS(known_folder((int)id.Data1));
    *out = static_cast<PWSTR>(malloc((w.size() + 1) * sizeof(wchar_t)));
    wcscpy(*out, w.c_str());
    return S_OK;
}
HRESULT SHGetFolderPathW(HWND, int csidl, HANDLE, DWORD, LPWSTR out)
{
    int which = csidl == CSIDL_DESKTOPDIRECTORY ? 1 : csidl == CSIDL_PERSONAL ? 2 : csidl == CSIDL_LOCAL_APPDATA ? 3 : 0;
    std::wstring w = WS(known_folder(which));
    wcsncpy(out, w.c_str(), MAX_PATH - 1);
    out[MAX_PATH - 1] = 0;
    return S_OK;
}

// ---- bcrypt (OpenSSL) ---------------------------------------------------------------------------------------------
namespace {
struct Alg { const EVP_MD *md; };
struct Hash { EVP_MD_CTX *ctx; };
}  // namespace
NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *alg, LPCWSTR id, LPCWSTR, ULONG)
{
    std::string n = W(id);
    const EVP_MD *md = n == "SHA256" ? EVP_sha256() : n == "SHA1" ? EVP_sha1() : n == "MD5" ? EVP_md5() : nullptr;
    if (!md) return (NTSTATUS)0xC00000BBL;   // STATUS_NOT_SUPPORTED
    *alg = new Alg{md};
    return 0;
}
NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE alg, ULONG) { delete static_cast<Alg *>(alg); return 0; }
NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE alg, BCRYPT_HASH_HANDLE *h, PUCHAR, ULONG, PUCHAR, ULONG, ULONG)
{
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    if (!c || EVP_DigestInit_ex(c, static_cast<Alg *>(alg)->md, nullptr) != 1) { EVP_MD_CTX_free(c); return (NTSTATUS)0xC0000001L; }
    *h = new Hash{c};
    return 0;
}
NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR data, ULONG n, ULONG)
{
    return EVP_DigestUpdate(static_cast<Hash *>(h)->ctx, data, n) == 1 ? 0 : (NTSTATUS)0xC0000001L;
}
NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG n, ULONG)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(static_cast<Hash *>(h)->ctx, md, &len) != 1 || n < len) return (NTSTATUS)0xC0000001L;
    memcpy(out, md, len);
    return 0;
}
NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h)
{
    auto *x = static_cast<Hash *>(h);
    EVP_MD_CTX_free(x->ctx);
    delete x;
    return 0;
}
NTSTATUS BCryptGetProperty(void *obj, LPCWSTR prop, PUCHAR out, ULONG n, ULONG *got, ULONG)
{
    std::string p = W(prop);
    DWORD v = 0;
    if (p == "HashDigestLength") v = (DWORD)EVP_MD_get_size(static_cast<Alg *>(obj)->md);
    else if (p == "ObjectLength") v = 64;
    else return (NTSTATUS)0xC00000BBL;
    if (n < sizeof v) return (NTSTATUS)0xC0000023L;   // STATUS_BUFFER_TOO_SMALL
    memcpy(out, &v, sizeof v);
    if (got) *got = sizeof v;
    return 0;
}
NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE, PUCHAR buf, ULONG n, ULONG)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = getrandom(buf + done, n - done, 0);
        if (r < 0) { if (errno == EINTR) continue; return (NTSTATUS)0xC0000001L; }
        done += (size_t)r;
    }
    return 0;
}

// ---- WinHTTP (libcurl) --------------------------------------------------------------------------------------------
static HttpObj *http(HINTERNET h)
{
    Obj *o = obj(h);
    return o && o->kind == Kind::Http ? static_cast<HttpObj *>(o) : nullptr;
}
HINTERNET WinHttpOpen(LPCWSTR agent, DWORD, LPCWSTR, LPCWSTR, DWORD)
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    auto *s = new HttpObj;
    s->level = 0;
    s->agent = W(agent);
    return s;
}
HINTERNET WinHttpConnect(HINTERNET session, LPCWSTR host, INTERNET_PORT port, DWORD)
{
    HttpObj *s = http(session);
    if (!s) { t_err = ERROR_INVALID_HANDLE; return nullptr; }
    auto *c = new HttpObj;
    c->level = 1;
    c->parent = s;
    c->agent = s->agent;
    c->timeoutMs = s->timeoutMs;
    c->host = W(host);
    c->port = port ? port : 443;
    return c;
}
HINTERNET WinHttpOpenRequest(HINTERNET conn, LPCWSTR verb, LPCWSTR path, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD flags)
{
    HttpObj *c = http(conn);
    if (!c) { t_err = ERROR_INVALID_HANDLE; return nullptr; }
    auto *r = new HttpObj;
    r->level = 2;
    r->parent = c;
    r->agent = c->agent;
    r->host = c->host;
    r->port = c->port;
    r->timeoutMs = c->timeoutMs;
    r->noRedirect = c->noRedirect;
    r->method = verb ? W(verb) : "GET";
    r->path = path ? W(path) : "/";
    r->secure = (flags & WINHTTP_FLAG_SECURE) != 0 || c->port == 443;
    return r;
}
BOOL WinHttpSetTimeouts(HINTERNET h, int, int connect, int send, int receive)
{
    HttpObj *x = http(h);
    if (!x) return FALSE;
    x->timeoutMs = std::max({(long)connect, (long)send, (long)receive, 1000L});
    return TRUE;
}
BOOL WinHttpSetOption(HINTERNET h, DWORD option, LPVOID buf, DWORD n)
{
    HttpObj *x = http(h);
    if (!x) return FALSE;
    if (option == WINHTTP_OPTION_DISABLE_FEATURE && buf && n >= 4) {
        DWORD v;
        memcpy(&v, buf, 4);
        if (v & WINHTTP_DISABLE_REDIRECTS) x->noRedirect = true;
    }
    if (option == WINHTTP_OPTION_REDIRECT_POLICY && buf && n >= 4) {
        DWORD v;
        memcpy(&v, buf, 4);
        x->noRedirect = v == WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    }
    return TRUE;
}
static void add_headers(HttpObj *r, LPCWSTR headers, DWORD n)
{
    if (!headers) return;
    std::string all = n == (DWORD)-1 ? W(headers) : w_to_utf8(headers, n);
    size_t i = 0;
    while (i < all.size()) {
        size_t j = all.find("\r\n", i);
        if (j == std::string::npos) j = all.size();
        std::string line = all.substr(i, j - i);
        if (!line.empty()) r->headers.push_back(line);
        i = j + 2;
    }
}
BOOL WinHttpAddRequestHeaders(HINTERNET req, LPCWSTR headers, DWORD n, DWORD)
{
    HttpObj *r = http(req);
    if (!r) return FALSE;
    add_headers(r, headers, n);
    return TRUE;
}
BOOL WinHttpSendRequest(HINTERNET req, LPCWSTR headers, DWORD hn, LPVOID body, DWORD bn, DWORD, DWORD_PTR)
{
    HttpObj *r = http(req);
    if (!r) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    add_headers(r, headers, hn);
    if (body && bn) r->body.assign(static_cast<const char *>(body), bn);
    return TRUE;
}
BOOL WinHttpWriteData(HINTERNET req, LPCVOID buf, DWORD n, LPDWORD wrote)
{
    HttpObj *r = http(req);
    if (!r) return FALSE;
    r->body.append(static_cast<const char *>(buf), n);
    if (wrote) *wrote = n;
    return TRUE;
}
static size_t curl_body(char *p, size_t s, size_t n, void *u) { static_cast<HttpObj *>(u)->response.append(p, s * n); return s * n; }
static size_t curl_header(char *p, size_t s, size_t n, void *u)
{
    auto *r = static_cast<HttpObj *>(u);
    std::string line(p, s * n);
    if (line.rfind("HTTP/", 0) == 0) { r->respHeaders.clear(); r->rawHeaders.clear(); }   // a new response (after 1xx)
    r->rawHeaders += line;
    size_t c = line.find(':');
    if (c != std::string::npos) {
        std::string k = line.substr(0, c), v = line.substr(c + 1);
        for (auto &ch : k) ch = (char)tolower((unsigned char)ch);
        while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(0, 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' ')) v.pop_back();
        r->respHeaders[k] = v;
    }
    return s * n;
}
BOOL WinHttpReceiveResponse(HINTERNET req, LPVOID)
{
    HttpObj *r = http(req);
    if (!r) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    CURL *c = curl_easy_init();
    if (!c) { t_err = ERROR_NOT_ENOUGH_MEMORY; return FALSE; }
    std::string url = std::string(r->secure ? "https://" : "http://") + r->host;
    if (!((r->secure && r->port == 443) || (!r->secure && r->port == 80))) url += ":" + std::to_string(r->port);
    url += r->path.empty() || r->path[0] != '/' ? "/" + r->path : r->path;
    curl_slist *hl = nullptr;
    bool hasType = false;
    for (auto &h : r->headers) {
        hl = curl_slist_append(hl, h.c_str());
        if (h.size() >= 13 && strncasecmp(h.c_str(), "content-type:", 13) == 0) hasType = true;
    }
    // WinHTTP sends only the headers it is given. curl adds "Content-Type: application/x-www-form-urlencoded" to every
    // POST without one (the launcher's social calls with no body: the COGBox server answered 415 Unsupported Media Type,
    // and joining a listed match did nothing) and "Expect: 100-continue" to larger bodies: both left out, as on Windows.
    if (!hasType) hl = curl_slist_append(hl, "Content-Type:");
    hl = curl_slist_append(hl, "Expect:");
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, r->agent.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, r->noRedirect ? 0L : 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 12L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, std::max(r->timeoutMs, 1000L) * 4);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, std::max(r->timeoutMs, 1000L));
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, r);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, curl_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, r);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    if (r->method == "HEAD") curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    else if (r->method == "POST" || !r->body.empty()) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, r->body.data());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)r->body.size());
        if (r->method != "POST") curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r->method.c_str());
    } else if (r->method != "GET") curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r->method.c_str());
    r->response.clear();
    r->readAt = 0;
    CURLcode rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r->status);
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { t_err = 12002; return FALSE; }   // ERROR_WINHTTP_TIMEOUT-ish: the callers only test failure
    return TRUE;
}
BOOL WinHttpQueryHeaders(HINTERNET req, DWORD level, LPCWSTR name, LPVOID buf, LPDWORD n, LPDWORD)
{
    HttpObj *r = http(req);
    if (!r || !n) { t_err = ERROR_INVALID_HANDLE; return FALSE; }
    DWORD what = level & 0xFFFF;
    if (level & WINHTTP_QUERY_FLAG_NUMBER) {
        DWORD v = 0;
        if (what == WINHTTP_QUERY_STATUS_CODE) v = (DWORD)r->status;
        else if (what == WINHTTP_QUERY_CONTENT_LENGTH) {
            auto it = r->respHeaders.find("content-length");
            if (it == r->respHeaders.end()) { t_err = 12150; return FALSE; }   // ERROR_WINHTTP_HEADER_NOT_FOUND
            v = (DWORD)strtoul(it->second.c_str(), nullptr, 10);
        } else { t_err = 12150; return FALSE; }
        if (*n < sizeof v) { *n = sizeof v; t_err = ERROR_INSUFFICIENT_BUFFER; return FALSE; }
        memcpy(buf, &v, sizeof v);
        *n = sizeof v;
        return TRUE;
    }
    std::string v;
    if (what == WINHTTP_QUERY_STATUS_CODE) v = std::to_string(r->status);
    else if (what == WINHTTP_QUERY_RAW_HEADERS_CRLF) v = r->rawHeaders;
    else {
        std::string key = what == WINHTTP_QUERY_LOCATION ? "location" : what == WINHTTP_QUERY_CONTENT_TYPE ? "content-type" :
                          what == WINHTTP_QUERY_CONTENT_LENGTH ? "content-length" : W(name);
        for (auto &ch : key) ch = (char)tolower((unsigned char)ch);
        auto it = r->respHeaders.find(key);
        if (it == r->respHeaders.end()) { t_err = 12150; return FALSE; }
        v = it->second;
    }
    std::wstring w = WS(v);
    DWORD need = (DWORD)((w.size() + 1) * sizeof(wchar_t));
    if (!buf || *n < need) { *n = need; t_err = ERROR_INSUFFICIENT_BUFFER; return FALSE; }
    memcpy(buf, w.c_str(), need);
    *n = (DWORD)(w.size() * sizeof(wchar_t));
    return TRUE;
}
BOOL WinHttpQueryDataAvailable(HINTERNET req, LPDWORD n)
{
    HttpObj *r = http(req);
    if (!r) return FALSE;
    *n = (DWORD)std::min<size_t>(r->response.size() - r->readAt, 1u << 20);
    return TRUE;
}
BOOL WinHttpReadData(HINTERNET req, LPVOID buf, DWORD n, LPDWORD got)
{
    HttpObj *r = http(req);
    if (!r) return FALSE;
    size_t k = std::min<size_t>(n, r->response.size() - r->readAt);
    memcpy(buf, r->response.data() + r->readAt, k);
    r->readAt += k;
    if (got) *got = (DWORD)k;
    return TRUE;
}
BOOL WinHttpCloseHandle(HINTERNET h) { return CloseHandle(h); }

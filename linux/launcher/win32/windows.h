// COGBox-linux: the subset of the Win32 API the COGBox launcher uses, implemented on Linux (win32.cpp).
// Like Wine, but only what the launcher needs. Paths are converted at the API boundary (wide -> UTF-8, '\' -> '/',
// "Z:\" -> "/", "\\?\" dropped), so the launcher's own code, which builds paths with '\', stays as upstream wrote it.
// Functions that have no meaning here (registry, Authenticode, DXGI, COM dialogs, window focus) fail or do nothing
// the way they do on a Windows without that feature, and the launcher's existing fallbacks take over.
#pragma once
#ifndef _WIN32

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <cstdio>
#include <ctime>
#include <string>
#include <strings.h>
#include <pthread.h>
#include <sched.h>

// ---- basic types ------------------------------------------------------------------------------------------------
typedef int BOOL;
typedef BOOL *PBOOL;
typedef unsigned char BYTE, UCHAR, BOOLEAN;
typedef UCHAR *PUCHAR;
typedef uint16_t WORD, USHORT, LANGID;
typedef uint32_t DWORD, ULONG, UINT32;
typedef int32_t LONG, INT32;
typedef int64_t LONGLONG, INT64, __int64;
typedef uint64_t ULONGLONG, UINT64, DWORD64;
typedef uintptr_t ULONG_PTR, DWORD_PTR, UINT_PTR, SIZE_T;
typedef intptr_t LONG_PTR, INT_PTR;
typedef unsigned int UINT;
typedef int INT;
typedef char CHAR;
typedef wchar_t WCHAR;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *HWND, *HKEY, *HLOCAL, *HINTERNET, *PVOID, *LPVOID;
typedef void *FARPROC;
typedef const void *LPCVOID;
typedef char *LPSTR, *PSTR;
typedef const char *LPCSTR, *PCSTR;
typedef wchar_t *LPWSTR, *PWSTR;
typedef const wchar_t *LPCWSTR, *PCWSTR;
typedef DWORD *LPDWORD, *PDWORD;
typedef BYTE *PBYTE, *LPBYTE;
typedef ULONG *PULONG;
typedef LONG *PLONG;
typedef LONG HRESULT;
typedef LONG NTSTATUS;
typedef uint16_t INTERNET_PORT;
typedef DWORD LCID;
typedef intptr_t LPARAM;
typedef uintptr_t WPARAM;
typedef uint64_t DWORDLONG;
typedef UINT *PUINT;
#define WINAPI
#define CALLBACK
#define APIENTRY
#define STDMETHODCALLTYPE
#define __stdcall
#define __cdecl
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INFINITE 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define MAKELANGID(p, s) ((((WORD)(s)) << 10) | (WORD)(p))
#define PRIMARYLANGID(lgid) ((WORD)(lgid) & 0x3ff)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define S_OK ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_FAIL ((HRESULT)0x80004005L)
#define E_NOTIMPL ((HRESULT)0x80004001L)
#define BCRYPT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)

typedef union _LARGE_INTEGER {
  struct { DWORD LowPart; LONG HighPart; };
  struct { DWORD LowPart; LONG HighPart; } u;
  LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef union _ULARGE_INTEGER {
  struct { DWORD LowPart; DWORD HighPart; };
  struct { DWORD LowPart; DWORD HighPart; } u;
  ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *LPFILETIME, *PFILETIME;
typedef struct _SYSTEMTIME {
  WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *LPSYSTEMTIME;
typedef struct _GUID { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID, IID, CLSID, KNOWNFOLDERID;
typedef const GUID &REFIID;
typedef const GUID &REFCLSID;
typedef const GUID &REFKNOWNFOLDERID;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;

// ---- errors -----------------------------------------------------------------------------------------------------
#define ERROR_SUCCESS 0L
#define NO_ERROR 0L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_PATH_NOT_FOUND 3L
#define ERROR_ACCESS_DENIED 5L
#define ERROR_INVALID_HANDLE 6L
#define ERROR_NOT_ENOUGH_MEMORY 8L
#define ERROR_NO_MORE_FILES 18L
#define ERROR_SHARING_VIOLATION 32L
#define ERROR_LOCK_VIOLATION 33L
#define ERROR_HANDLE_EOF 38L
#define ERROR_NOT_SUPPORTED 50L
#define ERROR_FILE_EXISTS 80L
#define ERROR_INVALID_PARAMETER 87L
#define ERROR_DISK_FULL 112L
#define ERROR_INSUFFICIENT_BUFFER 122L
#define ERROR_DIR_NOT_EMPTY 145L
#define ERROR_BUSY 170L
#define ERROR_ALREADY_EXISTS 183L
#define ERROR_ENVVAR_NOT_FOUND 203L
#define ERROR_MORE_DATA 234L
#define ERROR_NO_MORE_ITEMS 259L
#define ERROR_DELETE_PENDING 303L
#define ERROR_USER_MAPPED_FILE 1224L
#define ERROR_CANCELLED 1223L
#define WAIT_OBJECT_0 0x00000000u
#define WAIT_TIMEOUT 0x00000102u
#define WAIT_FAILED 0xFFFFFFFFu
#define STILL_ACTIVE 259u
DWORD GetLastError();
void SetLastError(DWORD e);

// ---- strings ------------------------------------------------------------------------------------------------------
#define CP_ACP 0
#define CP_UTF8 65001
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR out, int outn);
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR s, int n, LPSTR out, int outn, LPCSTR def, PBOOL used);
int _wcsicmp(const wchar_t *a, const wchar_t *b);
int _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n);
inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
inline int _strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
#define CSTR_LESS_THAN 1
#define CSTR_EQUAL 2
#define CSTR_GREATER_THAN 3
int CompareStringOrdinal(LPCWSTR a, int na, LPCWSTR b, int nb, BOOL ignoreCase);
DWORD CharUpperBuffW(LPWSTR s, DWORD n);
DWORD CharLowerBuffW(LPWSTR s, DWORD n);
#define LOCALE_NAME_INVARIANT L""
#define LCMAP_LOWERCASE 0x00000100
#define LCMAP_UPPERCASE 0x00000200
int LCMapStringEx(LPCWSTR locale, DWORD flags, LPCWSTR src, int n, LPWSTR dst, int dn, void *, void *, LPARAM);

// ---- files --------------------------------------------------------------------------------------------------------
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_READ_ATTRIBUTES 0x0080u
#define FILE_APPEND_DATA 0x0004u
#define DELETE 0x00010000u
#define FILE_SHARE_READ 1u
#define FILE_SHARE_WRITE 2u
#define FILE_SHARE_DELETE 4u
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5
#define FILE_ATTRIBUTE_READONLY 0x1u
#define FILE_ATTRIBUTE_HIDDEN 0x2u
#define FILE_ATTRIBUTE_SYSTEM 0x4u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_ARCHIVE 0x20u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_ATTRIBUTE_TEMPORARY 0x100u
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400u
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_FLAG_WRITE_THROUGH 0x80000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_FLAG_DELETE_ON_CLOSE 0x04000000u
#define FILE_FLAG_BACKUP_SEMANTICS 0x02000000u
#define FILE_FLAG_OPEN_REPARSE_POINT 0x00200000u
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define MOVEFILE_REPLACE_EXISTING 0x1u
#define MOVEFILE_COPY_ALLOWED 0x2u
#define MOVEFILE_WRITE_THROUGH 0x8u
#define IO_REPARSE_TAG_MOUNT_POINT 0xA0000003u
#define IO_REPARSE_TAG_SYMLINK 0xA000000Cu
#define VOLUME_NAME_DOS 0x0
#define FILE_NAME_NORMALIZED 0x0
#define FSCTL_SET_REPARSE_POINT 0x000900A4u
#define DUPLICATE_SAME_ACCESS 0x2u
#define PAGE_READONLY 0x02u
#define PAGE_READWRITE 0x04u
#define FILE_MAP_READ 0x4u
#define FILE_MAP_WRITE 0x2u

typedef struct _WIN32_FIND_DATAW {
  DWORD dwFileAttributes;
  FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
  DWORD nFileSizeHigh, nFileSizeLow;
  DWORD dwReserved0, dwReserved1;
  WCHAR cFileName[MAX_PATH];
  WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW, *LPWIN32_FIND_DATAW, *PWIN32_FIND_DATAW;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
  DWORD dwFileAttributes;
  FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
  DWORD nFileSizeHigh, nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;
typedef struct _BY_HANDLE_FILE_INFORMATION {
  DWORD dwFileAttributes;
  FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
  DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow;
} BY_HANDLE_FILE_INFORMATION, *LPBY_HANDLE_FILE_INFORMATION;
typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;
typedef enum _FINDEX_INFO_LEVELS { FindExInfoStandard, FindExInfoBasic } FINDEX_INFO_LEVELS;
typedef enum _FINDEX_SEARCH_OPS { FindExSearchNameMatch, FindExSearchLimitToDirectories } FINDEX_SEARCH_OPS;
#define FIND_FIRST_EX_LARGE_FETCH 2

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE tmpl);
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, void *ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD wrote, void *ov);
BOOL CloseHandle(HANDLE h);
BOOL GetFileSizeEx(HANDLE h, PLARGE_INTEGER size);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER dist, PLARGE_INTEGER newpos, DWORD method);
BOOL SetEndOfFile(HANDLE h);
BOOL FlushFileBuffers(HANDLE h);
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w);
BOOL GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION info);
DWORD GetFinalPathNameByHandleW(HANDLE h, LPWSTR out, DWORD n, DWORD flags);
DWORD GetFileAttributesW(LPCWSTR path);
BOOL SetFileAttributesW(LPCWSTR path, DWORD attrs);
BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID out);
BOOL DeleteFileW(LPCWSTR path);
BOOL RemoveDirectoryW(LPCWSTR path);
BOOL CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES sa);
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
inline BOOL MoveFileW(LPCWSTR from, LPCWSTR to) { return MoveFileExW(from, to, 0); }
BOOL CopyFileW(LPCWSTR from, LPCWSTR to, BOOL failIfExists);
BOOL CreateHardLinkW(LPCWSTR link, LPCWSTR target, LPSECURITY_ATTRIBUTES sa);
HANDLE FindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW out);
HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS level, LPVOID out, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags);
BOOL FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW out);
BOOL FindClose(HANDLE h);
DWORD GetFullPathNameW(LPCWSTR path, DWORD n, LPWSTR out, LPWSTR *filePart);
DWORD GetShortPathNameW(LPCWSTR path, LPWSTR out, DWORD n);
DWORD GetTempPathW(DWORD n, LPWSTR out);
BOOL GetDiskFreeSpaceExW(LPCWSTR path, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free);
DWORD GetWindowsDirectoryW(LPWSTR out, UINT n);
DWORD GetSystemDirectoryW(LPWSTR out, UINT n);
BOOL DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD inn, LPVOID out, DWORD outn, LPDWORD got, void *ov);
HANDLE CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect, DWORD hi, DWORD lo, LPCWSTR name);
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD offHi, DWORD offLo, SIZE_T n);
BOOL UnmapViewOfFile(LPCVOID p);
BOOL DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, HANDLE *out, DWORD access, BOOL inherit, DWORD opts);
FILE *_wfopen(const wchar_t *path, const wchar_t *mode);
int _wremove(const wchar_t *path);
int _wrename(const wchar_t *from, const wchar_t *to);
inline int64_t _ftelli64(FILE *f) { return ftello(f); }
inline int _fseeki64(FILE *f, int64_t o, int w) { return fseeko(f, o, w); }
inline time_t _mkgmtime(struct tm *t) { return timegm(t); }
inline int localtime_s(struct tm *out, const time_t *t) { return localtime_r(t, out) ? 0 : 1; }
inline int gmtime_s(struct tm *out, const time_t *t) { return gmtime_r(t, out) ? 0 : 1; }

// COGBox-linux: a Windows-style path (as the launcher builds them) as a Linux path, and back.
std::string cogbox_posix_path(const std::wstring &w);
std::string cogbox_posix_path(const std::string &utf8);
std::wstring cogbox_win_path(const std::string &posix);

// ---- synchronisation, threads, processes --------------------------------------------------------------------------
typedef struct _CRITICAL_SECTION { pthread_mutex_t m; bool init; } CRITICAL_SECTION, *LPCRITICAL_SECTION;
void InitializeCriticalSection(LPCRITICAL_SECTION cs);
BOOL InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD spin);
void EnterCriticalSection(LPCRITICAL_SECTION cs);
void LeaveCriticalSection(LPCRITICAL_SECTION cs);
void DeleteCriticalSection(LPCRITICAL_SECTION cs);
typedef struct _SRWLOCK { pthread_mutex_t m; } SRWLOCK, *PSRWLOCK;
#define SRWLOCK_INIT {PTHREAD_MUTEX_INITIALIZER}
inline void InitializeSRWLock(PSRWLOCK l) { pthread_mutex_init(&l->m, nullptr); }
inline void AcquireSRWLockExclusive(PSRWLOCK l) { pthread_mutex_lock(&l->m); }
inline void ReleaseSRWLockExclusive(PSRWLOCK l) { pthread_mutex_unlock(&l->m); }
inline void AcquireSRWLockShared(PSRWLOCK l) { pthread_mutex_lock(&l->m); }
inline void ReleaseSRWLockShared(PSRWLOCK l) { pthread_mutex_unlock(&l->m); }
inline LONG InterlockedExchange(volatile LONG *p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
inline LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG cmp) {
  __atomic_compare_exchange_n(p, &cmp, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  return cmp;
}
inline LONG InterlockedIncrement(volatile LONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline LONG InterlockedDecrement(volatile LONG *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline LONG InterlockedExchangeAdd(volatile LONG *p, LONG v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
inline LONG InterlockedOr(volatile LONG *p, LONG v) { return __atomic_fetch_or(p, v, __ATOMIC_SEQ_CST); }
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid);
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCWSTR name);
inline HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR) { return CreateEventW(sa, manual, initial, nullptr); }
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCWSTR name);
BOOL ReleaseMutex(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms);
BOOL GetExitCodeThread(HANDLE h, LPDWORD code);
void Sleep(DWORD ms);
inline BOOL SwitchToThread() { return sched_yield() == 0; }
DWORD GetCurrentThreadId();
DWORD GetCurrentProcessId();
HANDLE GetCurrentProcess();
HANDLE GetCurrentThread();
DWORD GetProcessId(HANDLE h);
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid);
BOOL TerminateProcess(HANDLE h, UINT code);
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code);
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000u
#define PROCESS_TERMINATE 0x0001u
#define SYNCHRONIZE 0x00100000u
#define CREATE_UNICODE_ENVIRONMENT 0x00000400u
#define CREATE_NO_WINDOW 0x08000000u
#define DETACHED_PROCESS 0x00000008u
#define CREATE_NEW_PROCESS_GROUP 0x00000200u
#define STARTF_USESHOWWINDOW 0x1u
#define STARTF_USESTDHANDLES 0x100u
typedef struct _STARTUPINFOW {
  DWORD cb; LPWSTR lpReserved, lpDesktop, lpTitle; DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars,
  dwFillAttribute, dwFlags; WORD wShowWindow, cbReserved2; LPBYTE lpReserved2; HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOW, *LPSTARTUPINFOW;
typedef struct _PROCESS_INFORMATION { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION, *LPPROCESS_INFORMATION;
BOOL CreateProcessW(LPCWSTR app, LPWSTR cmdline, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inherit,
                    DWORD flags, LPVOID env, LPCWSTR cwd, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi);
// Toolhelp: the running processes, from /proc
#define TH32CS_SNAPPROCESS 0x2u
typedef struct _PROCESSENTRY32W {
  DWORD dwSize, cntUsage, th32ProcessID; ULONG_PTR th32DefaultHeapID; DWORD th32ModuleID, cntThreads,
  th32ParentProcessID; LONG pcPriClassBase; DWORD dwFlags; WCHAR szExeFile[MAX_PATH];
} PROCESSENTRY32W, *LPPROCESSENTRY32W;
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL Process32FirstW(HANDLE h, LPPROCESSENTRY32W e);
BOOL Process32NextW(HANDLE h, LPPROCESSENTRY32W e);

// ---- time ---------------------------------------------------------------------------------------------------------
void GetLocalTime(LPSYSTEMTIME t);
void GetSystemTime(LPSYSTEMTIME t);
void GetSystemTimeAsFileTime(LPFILETIME t);
BOOL FileTimeToSystemTime(const FILETIME *f, LPSYSTEMTIME t);
BOOL SystemTimeToFileTime(const SYSTEMTIME *t, LPFILETIME f);
BOOL FileTimeToLocalFileTime(const FILETIME *in, LPFILETIME out);
DWORD GetTickCount();
ULONGLONG GetTickCount64();
BOOL QueryPerformanceCounter(LARGE_INTEGER *c);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f);
typedef struct _TIME_ZONE_INFORMATION {
  LONG Bias; WCHAR StandardName[32]; SYSTEMTIME StandardDate; LONG StandardBias; WCHAR DaylightName[32];
  SYSTEMTIME DaylightDate; LONG DaylightBias;
} TIME_ZONE_INFORMATION, *LPTIME_ZONE_INFORMATION;
#define TIME_ZONE_ID_UNKNOWN 0
#define TIME_ZONE_ID_STANDARD 1
#define TIME_ZONE_ID_DAYLIGHT 2
DWORD GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz);

// ---- environment, modules, system ---------------------------------------------------------------------------------
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR out, DWORD n);
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR out, DWORD n);
BOOL SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value);
LPWSTR GetEnvironmentStringsW();
BOOL FreeEnvironmentStringsW(LPWSTR p);
LPWSTR GetCommandLineW();
LPWSTR *CommandLineToArgvW(LPCWSTR cmd, int *argc);
HLOCAL LocalFree(HLOCAL p);
HMODULE LoadLibraryA(LPCSTR name);
HMODULE LoadLibraryW(LPCWSTR name);
HMODULE LoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags);
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800u
#define LOAD_LIBRARY_AS_DATAFILE 0x00000002u
#define DONT_RESOLVE_DLL_REFERENCES 0x00000001u
#define GET_MODULE_HANDLE_EX_FLAG_PIN 0x1u
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 0x4u
FARPROC GetProcAddress(HMODULE m, LPCSTR name);
BOOL FreeLibrary(HMODULE m);
HMODULE GetModuleHandleA(LPCSTR name);
HMODULE GetModuleHandleW(LPCWSTR name);
BOOL GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE *out);
DWORD GetModuleFileNameW(HMODULE m, LPWSTR out, DWORD n);
typedef struct _SYSTEM_INFO {
  WORD wProcessorArchitecture, wReserved; DWORD dwPageSize; LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
  DWORD_PTR dwActiveProcessorMask; DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
  WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO, *LPSYSTEM_INFO;
void GetSystemInfo(LPSYSTEM_INFO si);
inline void GetNativeSystemInfo(LPSYSTEM_INFO si) { GetSystemInfo(si); }
typedef struct _MEMORYSTATUSEX {
  DWORD dwLength, dwMemoryLoad; DWORDLONG ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile,
  ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
} MEMORYSTATUSEX, *LPMEMORYSTATUSEX;
BOOL GlobalMemoryStatusEx(LPMEMORYSTATUSEX m);
BOOL IsProcessorFeaturePresent(DWORD feature);
#define PF_SSE3_INSTRUCTIONS_AVAILABLE 13
#define PF_SSSE3_INSTRUCTIONS_AVAILABLE 36
#define PF_SSE4_1_INSTRUCTIONS_AVAILABLE 37
#define PF_SSE4_2_INSTRUCTIONS_AVAILABLE 38
#define PF_AVX_INSTRUCTIONS_AVAILABLE 39
#define PF_AVX2_INSTRUCTIONS_AVAILABLE 40
#define PF_AVX512F_INSTRUCTIONS_AVAILABLE 41
LANGID GetUserDefaultUILanguage();
LANGID GetUserDefaultLangID();
#define LANG_NEUTRAL 0x00
#define LANG_CHINESE 0x04
#define LANG_CZECH 0x05
#define LANG_GERMAN 0x07
#define LANG_ENGLISH 0x09
#define LANG_SPANISH 0x0a
#define LANG_FRENCH 0x0c
#define LANG_HUNGARIAN 0x0e
#define LANG_ITALIAN 0x10
#define LANG_JAPANESE 0x11
#define LANG_KOREAN 0x12
#define LANG_DUTCH 0x13
#define LANG_POLISH 0x15
#define LANG_PORTUGUESE 0x16
#define LANG_RUSSIAN 0x19
#define LANG_TURKISH 0x1f
#define SUBLANG_DEFAULT 0x01
#define SUBLANG_PORTUGUESE_BRAZILIAN 0x01
#define SUBLANG_PORTUGUESE 0x02
#define SUBLANG_CHINESE_TRADITIONAL 0x01
#define SUBLANG_CHINESE_SIMPLIFIED 0x02
#define SUBLANG_SPANISH_MEXICAN 0x02

// ---- version resources (none on Linux: the callers fall back) ------------------------------------------------------
typedef struct tagVS_FIXEDFILEINFO {
  DWORD dwSignature, dwStrucVersion, dwFileVersionMS, dwFileVersionLS, dwProductVersionMS, dwProductVersionLS,
  dwFileFlagsMask, dwFileFlags, dwFileOS, dwFileType, dwFileSubtype, dwFileDateMS, dwFileDateLS;
} VS_FIXEDFILEINFO;
DWORD GetFileVersionInfoSizeW(LPCWSTR path, LPDWORD handle);
BOOL GetFileVersionInfoW(LPCWSTR path, DWORD handle, DWORD n, LPVOID data);
BOOL VerQueryValueW(LPCVOID block, LPCWSTR sub, LPVOID *out, PUINT len);

// ---- registry (absent: every key "not found") ---------------------------------------------------------------------
#define HKEY_CLASSES_ROOT ((HKEY)(uintptr_t)0x80000000)
#define HKEY_CURRENT_USER ((HKEY)(uintptr_t)0x80000001)
#define HKEY_LOCAL_MACHINE ((HKEY)(uintptr_t)0x80000002)
#define KEY_READ 0x20019u
#define KEY_WRITE 0x20006u
#define KEY_SET_VALUE 0x0002u
#define KEY_QUERY_VALUE 0x0001u
#define KEY_WOW64_64KEY 0x0100u
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_DWORD 4
#define RRF_RT_REG_SZ 0x00000002
#define RRF_RT_REG_DWORD 0x00000010
#define RRF_RT_ANY 0x0000ffff
LONG RegOpenKeyExW(HKEY key, LPCWSTR sub, DWORD opts, DWORD sam, HKEY *out);
LONG RegCreateKeyExW(HKEY key, LPCWSTR sub, DWORD r, LPWSTR cls, DWORD opts, DWORD sam, LPSECURITY_ATTRIBUTES sa, HKEY *out, LPDWORD disp);
LONG RegQueryValueExW(HKEY key, LPCWSTR name, LPDWORD r, LPDWORD type, LPBYTE data, LPDWORD n);
LONG RegGetValueW(HKEY key, LPCWSTR sub, LPCWSTR name, DWORD flags, LPDWORD type, PVOID data, LPDWORD n);
LONG RegSetValueExW(HKEY key, LPCWSTR name, DWORD r, DWORD type, const BYTE *data, DWORD n);
LONG RegDeleteValueW(HKEY key, LPCWSTR name);
LONG RegCloseKey(HKEY key);

// ---- process token (never elevated) ------------------------------------------------------------------------------
#define TOKEN_QUERY 0x0008u
typedef enum _TOKEN_ELEVATION_TYPE { TokenElevationTypeDefault = 1, TokenElevationTypeFull, TokenElevationTypeLimited } TOKEN_ELEVATION_TYPE;
typedef enum _TOKEN_INFORMATION_CLASS { TokenElevationType = 18, TokenElevation = 20 } TOKEN_INFORMATION_CLASS;
BOOL OpenProcessToken(HANDLE p, DWORD access, HANDLE *out);
BOOL GetTokenInformation(HANDLE t, TOKEN_INFORMATION_CLASS c, LPVOID out, DWORD n, LPDWORD got);

// ---- windows, input, shell (no Win32 windows here: SDL owns the window) -------------------------------------------
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOW 5
#define SW_RESTORE 9
#define SWP_NOSIZE 0x1u
#define SWP_NOMOVE 0x2u
#define SWP_SHOWWINDOW 0x40u
#define HWND_TOPMOST ((HWND)(intptr_t)-1)
#define HWND_NOTOPMOST ((HWND)(intptr_t)-2)
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define MB_OK 0x0u
#define MB_ICONERROR 0x10u
#define MB_ICONWARNING 0x30u
#define MB_ICONINFORMATION 0x40u
#define MB_YESNO 0x4u
#define IDYES 6
#define IDNO 7
#define IDOK 1
#define VK_MENU 0x12
#define INPUT_KEYBOARD 1
#define KEYEVENTF_KEYUP 0x2u
typedef struct tagKEYBDINPUT { WORD wVk, wScan; DWORD dwFlags, time; ULONG_PTR dwExtraInfo; } KEYBDINPUT;
typedef struct tagINPUT { DWORD type; union { KEYBDINPUT ki; uint8_t pad[32]; }; } INPUT, *LPINPUT;
HWND GetForegroundWindow();
BOOL SetForegroundWindow(HWND w);
BOOL BringWindowToTop(HWND w);
HWND SetFocus(HWND w);
BOOL IsIconic(HWND w);
BOOL IsWindow(HWND w);
BOOL IsWindowVisible(HWND w);
BOOL ShowWindow(HWND w, int cmd);
BOOL SetWindowPos(HWND w, HWND after, int x, int y, int cx, int cy, UINT flags);
DWORD GetWindowThreadProcessId(HWND w, LPDWORD pid);
BOOL AttachThreadInput(DWORD a, DWORD b, BOOL attach);
UINT SendInput(UINT n, LPINPUT in, int size);
int GetSystemMetrics(int i);
int MessageBoxW(HWND w, LPCWSTR text, LPCWSTR caption, UINT type);
int MessageBoxA(HWND w, LPCSTR text, LPCSTR caption, UINT type);
HINSTANCE ShellExecuteW(HWND w, LPCWSTR verb, LPCWSTR file, LPCWSTR params, LPCWSTR dir, INT show);

// ---- COM (absent: CoCreateInstance fails, the callers take their fallback) ----------------------------------------
#define COINIT_APARTMENTTHREADED 0x2
#define COINIT_MULTITHREADED 0x0
#define COINIT_DISABLE_OLE1DDE 0x4
#define CLSCTX_INPROC_SERVER 0x1
#define CLSCTX_ALL 0x17
HRESULT CoInitializeEx(LPVOID r, DWORD flags);
inline HRESULT CoInitialize(LPVOID r) { return CoInitializeEx(r, 0); }
void CoUninitialize();
HRESULT CoCreateInstance(REFCLSID clsid, void *outer, DWORD ctx, REFIID iid, LPVOID *out);
void CoTaskMemFree(LPVOID p);
struct IUnknown {
  virtual HRESULT QueryInterface(REFIID, void **) = 0;
  virtual ULONG AddRef() = 0;
  virtual ULONG Release() = 0;
  virtual ~IUnknown() = default;
};
extern const GUID IID_IShellLinkW, IID_IPersistFile, IID_IFileOpenDialog, IID_IFileSaveDialog, IID_IShellItem;
extern const GUID CLSID_ShellLink, CLSID_FileOpenDialog, CLSID_FileSaveDialog;
extern const GUID FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_LocalAppData, FOLDERID_RoamingAppData;
#define __uuidof(x) IID_##x
typedef enum _SIGDN { SIGDN_FILESYSPATH = (int)0x80058000 } SIGDN;
struct IShellItem : IUnknown {
  virtual HRESULT GetDisplayName(SIGDN, LPWSTR *) = 0;
};
typedef struct _COMDLG_FILTERSPEC { LPCWSTR pszName, pszSpec; } COMDLG_FILTERSPEC;
#define FOS_OVERWRITEPROMPT 0x2u
#define FOS_FORCEFILESYSTEM 0x40u
#define FOS_PICKFOLDERS 0x20u
#define FOS_FILEMUSTEXIST 0x1000u
#define FOS_PATHMUSTEXIST 0x800u
struct IFileDialog : IUnknown {
  virtual HRESULT Show(HWND) = 0;
  virtual HRESULT SetFileTypes(UINT, const COMDLG_FILTERSPEC *) = 0;
  virtual HRESULT SetOptions(DWORD) = 0;
  virtual HRESULT GetOptions(DWORD *) = 0;
  virtual HRESULT SetTitle(LPCWSTR) = 0;
  virtual HRESULT SetFileName(LPCWSTR) = 0;
  virtual HRESULT SetDefaultExtension(LPCWSTR) = 0;
  virtual HRESULT SetFolder(IShellItem *) = 0;
  virtual HRESULT GetResult(IShellItem **) = 0;
};
struct IFileOpenDialog : IFileDialog {};
struct IFileSaveDialog : IFileDialog {};
struct IShellLinkW : IUnknown {
  virtual HRESULT SetPath(LPCWSTR) = 0;
  virtual HRESULT SetArguments(LPCWSTR) = 0;
  virtual HRESULT SetWorkingDirectory(LPCWSTR) = 0;
  virtual HRESULT SetIconLocation(LPCWSTR, int) = 0;
  virtual HRESULT SetDescription(LPCWSTR) = 0;
};
struct IPersistFile : IUnknown {
  virtual HRESULT Save(LPCWSTR, BOOL) = 0;
};
HRESULT SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR *out);
HRESULT SHCreateItemFromParsingName(PCWSTR path, void *bc, REFIID riid, void **out);
#define CSIDL_DESKTOPDIRECTORY 0x0010
#define CSIDL_PERSONAL 0x0005
#define CSIDL_LOCAL_APPDATA 0x001c
#define SHGFP_TYPE_CURRENT 0
HRESULT SHGetFolderPathW(HWND w, int csidl, HANDLE token, DWORD flags, LPWSTR out);

// ---- DXGI (absent: CreateDXGIFactory1 fails, so no adapter list) -------------------------------------------------
#define DXGI_ERROR_NOT_FOUND ((HRESULT)0x887A0002L)
#define DXGI_ADAPTER_FLAG_SOFTWARE 2u
typedef struct _LUID { DWORD LowPart; LONG HighPart; } LUID;
typedef struct DXGI_ADAPTER_DESC1 {
  WCHAR Description[128]; UINT VendorId, DeviceId, SubSysId, Revision; SIZE_T DedicatedVideoMemory,
  DedicatedSystemMemory, SharedSystemMemory; LUID AdapterLuid; UINT Flags;
} DXGI_ADAPTER_DESC1;
typedef DXGI_ADAPTER_DESC1 DXGI_ADAPTER_DESC;
struct IDXGIAdapter : IUnknown { virtual HRESULT GetDesc(DXGI_ADAPTER_DESC *) = 0; };
struct IDXGIAdapter1 : IDXGIAdapter {
  virtual HRESULT GetDesc1(DXGI_ADAPTER_DESC1 *) = 0;
  virtual HRESULT CheckInterfaceSupport(REFIID, LARGE_INTEGER *) = 0;
};
struct IDXGIFactory1 : IUnknown { virtual HRESULT EnumAdapters1(UINT, IDXGIAdapter1 **) = 0; };
struct IDXGIDevice : IUnknown { virtual HRESULT GetAdapter(IDXGIAdapter **) = 0; };
extern const GUID IID_IDXGIFactory1;
HRESULT CreateDXGIFactory1(REFIID riid, void **out);

// ---- bcrypt (OpenSSL underneath) ----------------------------------------------------------------------------------
typedef void *BCRYPT_ALG_HANDLE, *BCRYPT_HASH_HANDLE;
#define BCRYPT_SHA256_ALGORITHM L"SHA256"
#define BCRYPT_SHA1_ALGORITHM L"SHA1"
#define BCRYPT_MD5_ALGORITHM L"MD5"
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 0x00000002u
#define BCRYPT_HASH_LENGTH L"HashDigestLength"
#define BCRYPT_OBJECT_LENGTH L"ObjectLength"
NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *alg, LPCWSTR id, LPCWSTR impl, ULONG flags);
NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE alg, ULONG flags);
NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE alg, BCRYPT_HASH_HANDLE *h, PUCHAR obj, ULONG objn, PUCHAR secret, ULONG sn, ULONG flags);
NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR data, ULONG n, ULONG flags);
NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG n, ULONG flags);
NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h);
NTSTATUS BCryptGetProperty(void *obj, LPCWSTR prop, PUCHAR out, ULONG n, ULONG *got, ULONG flags);
NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE alg, PUCHAR buf, ULONG n, ULONG flags);

// ---- WinHTTP (libcurl underneath; the whole response is fetched at WinHttpReceiveResponse) ------------------------
#define WINHTTP_ACCESS_TYPE_DEFAULT_PROXY 0
#define WINHTTP_ACCESS_TYPE_NO_PROXY 1
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#define WINHTTP_NO_PROXY_NAME nullptr
#define WINHTTP_NO_PROXY_BYPASS nullptr
#define WINHTTP_NO_REFERER nullptr
#define WINHTTP_DEFAULT_ACCEPT_TYPES nullptr
#define WINHTTP_NO_ADDITIONAL_HEADERS nullptr
#define WINHTTP_NO_REQUEST_DATA nullptr
#define WINHTTP_HEADER_NAME_BY_INDEX nullptr
#define WINHTTP_NO_HEADER_INDEX nullptr
#define WINHTTP_FLAG_SECURE 0x00800000u
#define WINHTTP_FLAG_REFRESH 0x00000100u
#define INTERNET_DEFAULT_HTTPS_PORT 443
#define INTERNET_DEFAULT_HTTP_PORT 80
#define INTERNET_DEFAULT_PORT 0
#define WINHTTP_QUERY_CONTENT_TYPE 1
#define WINHTTP_QUERY_CONTENT_LENGTH 5
#define WINHTTP_QUERY_STATUS_CODE 19
#define WINHTTP_QUERY_RAW_HEADERS_CRLF 22
#define WINHTTP_QUERY_LOCATION 33
#define WINHTTP_QUERY_CUSTOM 65535
#define WINHTTP_QUERY_FLAG_NUMBER 0x20000000u
#define WINHTTP_OPTION_DISABLE_FEATURE 63
#define WINHTTP_OPTION_REDIRECT_POLICY 88
#define WINHTTP_OPTION_SECURE_PROTOCOLS 84
#define WINHTTP_DISABLE_REDIRECTS 0x00000002u
#define WINHTTP_OPTION_REDIRECT_POLICY_NEVER 0
#define WINHTTP_ADDREQ_FLAG_ADD 0x20000000u
#define WINHTTP_ADDREQ_FLAG_REPLACE 0x80000000u
#define WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH 0
HINTERNET WinHttpOpen(LPCWSTR agent, DWORD access, LPCWSTR proxy, LPCWSTR bypass, DWORD flags);
HINTERNET WinHttpConnect(HINTERNET session, LPCWSTR host, INTERNET_PORT port, DWORD r);
HINTERNET WinHttpOpenRequest(HINTERNET conn, LPCWSTR verb, LPCWSTR path, LPCWSTR version, LPCWSTR referrer, LPCWSTR *accept, DWORD flags);
BOOL WinHttpSetTimeouts(HINTERNET h, int resolve, int connect, int send, int receive);
BOOL WinHttpSetOption(HINTERNET h, DWORD option, LPVOID buf, DWORD n);
BOOL WinHttpAddRequestHeaders(HINTERNET req, LPCWSTR headers, DWORD n, DWORD flags);
BOOL WinHttpSendRequest(HINTERNET req, LPCWSTR headers, DWORD hn, LPVOID body, DWORD bn, DWORD total, DWORD_PTR ctx);
BOOL WinHttpWriteData(HINTERNET req, LPCVOID buf, DWORD n, LPDWORD wrote);
BOOL WinHttpReceiveResponse(HINTERNET req, LPVOID r);
BOOL WinHttpQueryHeaders(HINTERNET req, DWORD level, LPCWSTR name, LPVOID buf, LPDWORD n, LPDWORD index);
BOOL WinHttpQueryDataAvailable(HINTERNET req, LPDWORD n);
BOOL WinHttpReadData(HINTERNET req, LPVOID buf, DWORD n, LPDWORD got);
BOOL WinHttpCloseHandle(HINTERNET h);


// ---- overloads for std::filesystem::path::c_str() (char on Linux): the path is already UTF-8 ----------------------
HANDLE CreateFileW(const char *path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE tmpl);
DWORD GetFileAttributesW(const char *path);
BOOL SetFileAttributesW(const char *path, DWORD attrs);
BOOL GetFileAttributesExW(const char *path, GET_FILEEX_INFO_LEVELS level, LPVOID out);
BOOL DeleteFileW(const char *path);
BOOL RemoveDirectoryW(const char *path);
BOOL CreateDirectoryW(const char *path, LPSECURITY_ATTRIBUTES sa);
BOOL MoveFileExW(const char *from, const char *to, DWORD flags);
BOOL CopyFileW(const char *from, const char *to, BOOL failIfExists);
HANDLE FindFirstFileW(const char *pattern, LPWIN32_FIND_DATAW out);
FILE *_wfopen(const char *path, const wchar_t *mode);
int _wremove(const char *path);
DWORD SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD method);
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
HANDLE OpenFileMappingW(DWORD access, BOOL inherit, LPCWSTR name);

// ---- PE image layouts (the launcher reads the game exe's headers) -------------------------------------------------
#define IMAGE_DOS_SIGNATURE 0x5A4D
#define IMAGE_NT_SIGNATURE 0x00004550
#define IMAGE_NT_OPTIONAL_HDR32_MAGIC 0x10b
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x20b
#define IMAGE_NUMBEROF_DIRECTORY_ENTRIES 16
#define IMAGE_DIRECTORY_ENTRY_EXPORT 0
#define IMAGE_DIRECTORY_ENTRY_IMPORT 1
#define IMAGE_SIZEOF_SHORT_NAME 8
#pragma pack(push, 4)
typedef struct _IMAGE_DOS_HEADER {
  WORD e_magic, e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc, e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno;
  WORD e_res[4]; WORD e_oemid, e_oeminfo; WORD e_res2[10]; LONG e_lfanew;
} IMAGE_DOS_HEADER, *PIMAGE_DOS_HEADER;
typedef struct _IMAGE_FILE_HEADER {
  WORD Machine, NumberOfSections; DWORD TimeDateStamp, PointerToSymbolTable, NumberOfSymbols; WORD SizeOfOptionalHeader, Characteristics;
} IMAGE_FILE_HEADER, *PIMAGE_FILE_HEADER;
typedef struct _IMAGE_DATA_DIRECTORY { DWORD VirtualAddress, Size; } IMAGE_DATA_DIRECTORY, *PIMAGE_DATA_DIRECTORY;
typedef struct _IMAGE_OPTIONAL_HEADER32 {
  WORD Magic; BYTE MajorLinkerVersion, MinorLinkerVersion; DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData,
  AddressOfEntryPoint, BaseOfCode, BaseOfData, ImageBase, SectionAlignment, FileAlignment; WORD MajorOperatingSystemVersion,
  MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion, MajorSubsystemVersion, MinorSubsystemVersion;
  DWORD Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum; WORD Subsystem, DllCharacteristics; DWORD SizeOfStackReserve,
  SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit, LoaderFlags, NumberOfRvaAndSizes;
  IMAGE_DATA_DIRECTORY DataDirectory[IMAGE_NUMBEROF_DIRECTORY_ENTRIES];
} IMAGE_OPTIONAL_HEADER32;
#pragma pack(pop)
#pragma pack(push, 8)
typedef struct _IMAGE_OPTIONAL_HEADER64 {
  WORD Magic; BYTE MajorLinkerVersion, MinorLinkerVersion; DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData,
  AddressOfEntryPoint, BaseOfCode; ULONGLONG ImageBase; DWORD SectionAlignment, FileAlignment; WORD MajorOperatingSystemVersion,
  MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion, MajorSubsystemVersion, MinorSubsystemVersion;
  DWORD Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum; WORD Subsystem, DllCharacteristics; ULONGLONG SizeOfStackReserve,
  SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit; DWORD LoaderFlags, NumberOfRvaAndSizes;
  IMAGE_DATA_DIRECTORY DataDirectory[IMAGE_NUMBEROF_DIRECTORY_ENTRIES];
} IMAGE_OPTIONAL_HEADER64;
typedef struct _IMAGE_NT_HEADERS64 { DWORD Signature; IMAGE_FILE_HEADER FileHeader; IMAGE_OPTIONAL_HEADER64 OptionalHeader; } IMAGE_NT_HEADERS64;
#pragma pack(pop)
typedef struct _IMAGE_SECTION_HEADER {
  BYTE Name[IMAGE_SIZEOF_SHORT_NAME]; union { DWORD PhysicalAddress, VirtualSize; } Misc; DWORD VirtualAddress, SizeOfRawData,
  PointerToRawData, PointerToRelocations, PointerToLinenumbers; WORD NumberOfRelocations, NumberOfLinenumbers; DWORD Characteristics;
} IMAGE_SECTION_HEADER, *PIMAGE_SECTION_HEADER;
typedef struct _IMAGE_IMPORT_DESCRIPTOR {
  union { DWORD Characteristics, OriginalFirstThunk; }; DWORD TimeDateStamp, ForwarderChain, Name, FirstThunk;
} IMAGE_IMPORT_DESCRIPTOR, *PIMAGE_IMPORT_DESCRIPTOR;

// ---- OS version (the report says Linux instead) -------------------------------------------------------------------
#define CDECL
typedef struct _OSVERSIONINFOW {
  DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId; WCHAR szCSDVersion[128];
} OSVERSIONINFOW, *LPOSVERSIONINFOW;
BOOL IsWow64Process(HANDLE p, PBOOL wow);
LONG RegGetValueA(HKEY key, LPCSTR sub, LPCSTR name, DWORD flags, LPDWORD type, PVOID data, LPDWORD n);
extern const GUID IID_IDXGIDevice;

#define DRIVE_UNKNOWN 0
#define DRIVE_NO_ROOT_DIR 1
#define DRIVE_REMOVABLE 2
#define DRIVE_FIXED 3
UINT GetDriveTypeW(LPCWSTR root);
DWORD GetLogicalDrives();

#endif  // !_WIN32

// COGBox-linux: checks of the Win32 layer (linux/launcher/win32) on Linux. Build and run: linux/launcher/test.sh
#include <windows.h>

#include <cstdio>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, what) do { if (c) printf("  ok   %s\n", what); else { printf("  FAIL %s\n", what); g_fail++; } } while (0)

static std::wstring W(const std::string &s) { return cogbox_win_path(s); }

int main()
{
    char tmpl[] = "/tmp/cogbox-w32-XXXXXX";
    std::string root = mkdtemp(tmpl);
    std::string winRoot = "Z:" + root;   // as the launcher writes it, with '\' joins
    for (char &c : winRoot) if (c == '/') c = '\\';

    printf("files\n");
    CHECK(CreateDirectoryW(W(winRoot + "\\Gears2").c_str(), nullptr), "CreateDirectoryW (Z:\\ path)");
    HANDLE h = CreateFileW(W(winRoot + "\\Gears2\\Test.TXT").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, "CreateFileW CREATE_ALWAYS");
    DWORD n = 0;
    CHECK(WriteFile(h, "hello", 5, &n, nullptr) && n == 5, "WriteFile");
    CloseHandle(h);
    h = CreateFileW(W(winRoot + "\\gears2\\test.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, "CreateFileW OPEN_EXISTING with other letter case");
    char buf[16] = {};
    CHECK(ReadFile(h, buf, sizeof buf, &n, nullptr) && n == 5 && std::string(buf) == "hello", "ReadFile");
    LARGE_INTEGER sz;
    CHECK(GetFileSizeEx(h, &sz) && sz.QuadPart == 5, "GetFileSizeEx");
    CloseHandle(h);
    DWORD a = GetFileAttributesW(W(winRoot + "\\Gears2").c_str());
    CHECK(a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY), "GetFileAttributesW directory");
    CHECK(GetFileAttributesW(W(winRoot + "\\nope").c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
          "GetFileAttributesW missing -> ERROR_FILE_NOT_FOUND");
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(W(winRoot + "\\Gears2\\*").c_str(), &fd);
    int count = 0;
    bool sawTest = false;
    if (f != INVALID_HANDLE_VALUE) {
        do {
            count++;
            if (std::wstring(fd.cFileName) == L"Test.TXT" && fd.nFileSizeLow == 5) sawTest = true;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    CHECK(sawTest, "FindFirstFileW / FindNextFileW (name, size)");
    CHECK(MoveFileExW(W(winRoot + "\\Gears2\\Test.TXT").c_str(), W(winRoot + "\\Gears2\\moved.txt").c_str(), MOVEFILE_REPLACE_EXISTING),
          "MoveFileExW");
    CHECK(CopyFileW(W(winRoot + "\\Gears2\\moved.txt").c_str(), W(winRoot + "\\Gears2\\copy.txt").c_str(), TRUE), "CopyFileW");
    CHECK(!CopyFileW(W(winRoot + "\\Gears2\\moved.txt").c_str(), W(winRoot + "\\Gears2\\copy.txt").c_str(), TRUE) &&
          GetLastError() == ERROR_FILE_EXISTS, "CopyFileW failIfExists");
    FILE *fp = _wfopen(W(winRoot + "\\Gears2\\copy.txt").c_str(), L"rb");
    CHECK(fp != nullptr, "_wfopen");
    if (fp) fclose(fp);
    CHECK(DeleteFileW(W(winRoot + "\\Gears2\\copy.txt").c_str()), "DeleteFileW");
    CHECK(!RemoveDirectoryW(W(winRoot + "\\Gears2").c_str()) && GetLastError() == ERROR_DIR_NOT_EMPTY, "RemoveDirectoryW not empty");

    printf("junction (games.cpp) -> symlink\n");
    CHECK(CreateDirectoryW(W(winRoot + "\\target").c_str(), nullptr) && CreateDirectoryW(W(winRoot + "\\junction").c_str(), nullptr),
          "folders");
    h = CreateFileW(W(winRoot + "\\junction").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    std::wstring target = L"\\??\\" + W(winRoot + "\\target");
    std::vector<uint8_t> rb(16 + (target.size() + 1) * 2 * 2, 0);
    uint32_t tag = IO_REPARSE_TAG_MOUNT_POINT;
    memcpy(rb.data(), &tag, 4);
    uint16_t subLen = (uint16_t)(target.size() * 2), subOff = 0;
    memcpy(rb.data() + 8, &subOff, 2);
    memcpy(rb.data() + 10, &subLen, 2);
    for (size_t i = 0; i < target.size(); i++) { rb[16 + i * 2] = (uint8_t)target[i]; rb[16 + i * 2 + 1] = (uint8_t)(target[i] >> 8); }
    CHECK(DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, rb.data(), (DWORD)rb.size(), nullptr, 0, &n, nullptr), "DeviceIoControl FSCTL_SET_REPARSE_POINT");
    CloseHandle(h);
    a = GetFileAttributesW(W(winRoot + "\\junction").c_str());
    CHECK(a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) && (a & FILE_ATTRIBUTE_DIRECTORY), "the junction is a directory link");
    CHECK(RemoveDirectoryW(W(winRoot + "\\junction").c_str()), "RemoveDirectoryW removes the link only");
    CHECK(GetFileAttributesW(W(winRoot + "\\target").c_str()) != INVALID_FILE_ATTRIBUTES, "the target is still there");

    printf("text\n");
    std::string utf8 = "Configurações ✓";
    int wn = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring wide(wn, 0);
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &wide[0], wn);
    char back[64] = {};
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, back, sizeof back, nullptr, nullptr);
    CHECK(utf8 == back, "UTF-8 <-> wide round trip");
    CHECK(_wcsicmp(L"GEARS", L"gears") == 0, "_wcsicmp");

    printf("threads, events, processes\n");
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE th = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { Sleep(50); SetEvent((HANDLE)p); return 7; }, ev, 0, nullptr);
    CHECK(WaitForSingleObject(ev, 2000) == WAIT_OBJECT_0, "event set by a thread");
    CHECK(WaitForSingleObject(th, 2000) == WAIT_OBJECT_0, "thread end");
    DWORD code = 0;
    CHECK(GetExitCodeThread(th, &code) && code == 7, "GetExitCodeThread");
    CloseHandle(th);
    CloseHandle(ev);
    typedef LONG (*Spawn)(char *const[], int);
    auto spawn = (Spawn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "__wine_unix_spawnvp");
    typedef const char *(*Ver)();
    auto ver = (Ver)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version");
    CHECK(ver && std::string(ver()) == "native", "ntdll wine_get_version");
    char a0[] = "/bin/sh", a1[] = "-c", a2[] = "exit 3";
    char *argv[] = {a0, a1, a2, nullptr};
    CHECK(spawn && spawn(argv, 1) == 3, "__wine_unix_spawnvp (exit code)");

    printf("bcrypt\n");
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_HASH_HANDLE hh;
    unsigned char md[32];
    BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    BCryptCreateHash(alg, &hh, nullptr, 0, nullptr, 0, 0);
    BCryptHashData(hh, (PUCHAR)"abc", 3, 0);
    BCryptFinishHash(hh, md, 32, 0);
    BCryptDestroyHash(hh);
    BCryptCloseAlgorithmProvider(alg, 0);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", md[i]);
    CHECK(std::string(hex) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of \"abc\"");

    printf("WinHTTP (network)\n");
    HINTERNET s = WinHttpOpen(L"COGBox-linux-test", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = WinHttpConnect(s, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = WinHttpOpenRequest(c, L"HEAD", L"/Shagg88/COGBox/releases/latest", nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    DWORD off = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    bool sent = WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr);
    DWORD status = 0, sl = sizeof status;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sl, WINHTTP_NO_HEADER_INDEX);
    wchar_t loc[512] = {};
    DWORD ll = sizeof loc;
    bool hasLoc = WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &ll, WINHTTP_NO_HEADER_INDEX);
    printf("       status %lu, Location %ls\n", (unsigned long)status, loc);
    CHECK(sent && status == 302 && hasLoc && wcsstr(loc, L"/releases/tag/"), "HEAD /releases/latest -> 302 to the tag (the update check's request)");
    WinHttpCloseHandle(r);
    WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);

    printf("WinHTTP (local server: what goes out)\n");
    {
        // one request each: a POST with no body / headers (the social "join"), then one with a JSON body
        auto serve = [](int ls, std::string *got) {
            int c = accept(ls, nullptr, nullptr);
            char buf[4096];
            ssize_t n = recv(c, buf, sizeof buf - 1, 0);
            if (n > 0) got->assign(buf, (size_t)n);
            const char ok[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            send(c, ok, sizeof ok - 1, 0);
            close(c);
        };
        int ls = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(ls, (sockaddr *)&sa, sizeof sa);
        socklen_t sl2 = sizeof sa;
        getsockname(ls, (sockaddr *)&sa, &sl2);
        listen(ls, 2);
        const INTERNET_PORT port = ntohs(sa.sin_port);
        auto post = [&](const wchar_t *hdrs, const char *body) {
            std::string got;
            std::thread t(serve, ls, &got);
            HINTERNET ss = WinHttpOpen(L"COGBox-linux-test", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            HINTERNET cc = WinHttpConnect(ss, L"127.0.0.1", port, 0);
            HINTERNET rr = WinHttpOpenRequest(cc, L"POST", L"/join", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
            const DWORD bl = body ? (DWORD)strlen(body) : 0;
            WinHttpSendRequest(rr, hdrs ? hdrs : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1L, body ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA, bl, bl, 0);
            WinHttpReceiveResponse(rr, nullptr);
            WinHttpCloseHandle(rr); WinHttpCloseHandle(cc); WinHttpCloseHandle(ss);
            t.join();
            for (char &ch : got) ch = (char)tolower((unsigned char)ch);
            return got;
        };
        std::string a = post(nullptr, nullptr);
        CHECK(a.find("post /join") == 0 && a.find("content-type") == std::string::npos && a.find("expect:") == std::string::npos,
              "POST with no body: no Content-Type / Expect added (the server's 415)");
        std::string b = post(L"Content-Type: application/json\r\n", "{\"a\":1}");
        CHECK(b.find("content-type: application/json") != std::string::npos && b.find("x-www-form-urlencoded") == std::string::npos,
              "POST with JSON: its own Content-Type kept, no other");
        close(ls);
    }

    std::string cmd = "rm -rf '" + root + "'";
    if (system(cmd.c_str()) != 0) printf("(couldn't remove %s)\n", root.c_str());
    printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}

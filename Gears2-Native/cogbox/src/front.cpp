// COGBox - the front screen: the games as boxes on a turning carousel, with Play and Settings under the one in
// front. Each box is drawn flat, then every vertex of it is carried through a small 3D turn and perspective, so the
// cover, its spine and its reflection on the floor bend together.
#include "app.h"
#include "theme.h"
#include "i18n.h"   // 0.2.0
#include "update.h"
#include "social_client.h"   // 0.6.0: social_stop (deleting a profile)
#include "profiles.h"   // 0.6.0: profile_dir (deleting a profile)
#include "fabricator_state.h"   // the FABRICATOR button's job figure
#include "imgui_internal.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "../third_party/stb_image.h"

#include <cmath>
#include <algorithm>
#include <cstdio>

static const float kCoverAspect = 0.70f;      // an Xbox 360 case: about 0.70 wide per 1 high
static const float kDepth = 0.075f;           // the case's thickness, per height

// ---- covers ----------------------------------------------------------------------------------------------------------
static SDL_Texture *load_texture(SDL_Renderer *ren, const std::string &path, int &w, int &h)
{
    std::string data;
    if (!read_file(path, data, 32u << 20)) return nullptr;
    int n = 0;
    unsigned char *px = stbi_load_from_memory((const unsigned char *)data.data(), (int)data.size(), &w, &h, &n, 4);
    if (!px) return nullptr;
    // 0.5.0: HD box art (up to ~2900 px tall) is halved with a 2x2 average while it stays at least 1200 px tall, so a
    // linear-filtered draw at cover size doesn't shimmer and the GPU texture stays small.
    while (h / 2 >= 1200 && w >= 2) {
        int nw = w / 2, nh = h / 2;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    const unsigned char *a = px + ((size_t)(2 * y) * w + 2 * x) * 4 + c, *b = a + (size_t)w * 4;
                    px[((size_t)y * nw + x) * 4 + c] = (unsigned char)((a[0] + a[4] + b[0] + b[4] + 2) / 4);
                }
        w = nw; h = nh;
    }
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, nullptr, px, w * 4);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    stbi_image_free(px);
    return t;
}

// covers\gears2.png (or .jpg): the player's own scan, which wins; covers\gears2-boxart.jpg / gears2-background.jpg: the
// art "Get box art" downloads.
void covers_load(App &a)
{
    std::string dir = join(exe_dir(), "covers");
    for (int g = 0; g < G_ALL; g++) {
        if (a.cover[g].tex) { SDL_DestroyTexture(a.cover[g].tex); a.cover[g] = Cover(); }
        if (a.backdrop[g].tex) { SDL_DestroyTexture(a.backdrop[g].tex); a.backdrop[g] = Cover(); }
        std::string k = game_def(g).key;
        for (const char *n : { ".png", ".jpg", ".jpeg", "-boxart.jpg" }) {
            std::string p = join(dir, k + n);
            if (!file_exists(p)) continue;
            a.cover[g].tex = load_texture(a.ren, p, a.cover[g].w, a.cover[g].h);
            if (a.cover[g].tex) break;
        }
        for (const char *n : { "-background.png", "-background.jpg" }) {
            std::string p = join(dir, k + n);
            if (!file_exists(p)) continue;
            a.backdrop[g].tex = load_texture(a.ren, p, a.backdrop[g].w, a.backdrop[g].h);
            if (a.backdrop[g].tex) break;
        }
    }
}

// GitHub #241: a picture (.png / .jpg) dropped on the launcher becomes that game's own cover (covers\gears2.png etc.),
// e.g. a SteamGridDB 600x900 PNG. Any other own cover of that game is replaced. False if it isn't a picture we can read.
bool cover_set_from_file(App &a, int g, const std::string &path)
{
    if (g < 0 || g >= G_ALL) return false;
    std::string ext = path.size() > 4 ? path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.')) : "";
    for (char &c : ext) c = (char)tolower((unsigned char)c);
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg") return false;
    std::string data;
    if (!read_file(path, data, 32u << 20)) return false;
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_memory((const unsigned char *)data.data(), (int)data.size(), &w, &h, &n) || w < 16 || h < 16) return false;
    std::string dir = join(exe_dir(), "covers"), k = game_def(g).key;
    make_dirs(dir);
    if (!write_file(join(dir, k + (ext == ".png" ? ".png" : ".jpg")), data)) return false;
    for (const char *o : { ".png", ".jpg", ".jpeg" })   // the old own cover in another format would still win over the new one
        if (std::string(o) != (ext == ".png" ? ".png" : ".jpg")) DeleteFileW(widen(join(dir, k + o)).c_str());
    covers_load(a);
    return true;
}

// ---- Get box art: the Xbox Marketplace's box art and background for each game, from the x360db archive on GitHub
// (github.com/xenia-manager/x360db - the archive Xenia Manager uses). Only on the player's request; nothing is sent.
#include <winhttp.h>
static std::atomic<int> g_artState{0};   // 0 idle, 1 working, 2 done, 3 failed
static bool http_get_from(const wchar_t *host, const std::wstring &path, std::string &out);
static bool http_get_raw(const std::wstring &path, std::string &out) { return http_get_from(L"raw.githubusercontent.com", path, out); }
static bool http_get_from(const wchar_t *host, const std::wstring &path, std::string &out)
{
    out.clear();
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"COGBox launcher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 8000, 8000, 10000, 20000);
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
    if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
        DWORD status = 0, size = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            ok = true;
            char buf[65536];
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(r, buf, sizeof buf, &got)) { ok = false; break; }
                if (!got) break;
                out.append(buf, got);
                if (out.size() > (16u << 20)) { ok = false; break; }
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok && out.size() > 1000;
}

void art_download_start()
{
    if (g_artState.load() == 1) return;
    g_artState = 1;
    std::thread([] {
        std::string dir = join(exe_dir(), "covers");
        make_dirs(dir);
        int got = 0;
        for (int g = 0; g < G_ALL; g++) {
            char tid[16];
            snprintf(tid, sizeof tid, "%08X", game_def(g).titleId);
            for (const char *n : { "boxart.jpg", "background.jpg" }) {
                std::string data;
                if (http_get_raw(L"/xenia-manager/x360db/HEAD/titles/" + widen(tid) + L"/artwork/" + widen(n), data) &&
                    data.size() > 2 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8 &&   // a JPEG, not an error page
                    write_file(join(dir, std::string(game_def(g).key) + "-" + n), data)) got++;
            }
        }
        // 0.5.0 (Shagg): front box scans from the LaunchBox Games Database (gamesdb.launchbox-app.com, North America).
        // x360db's boxart is ~220x300 and blurry; these are 967x1368 to 2017x2867 and replace it when they download.
        // Only on request (UPDATE ART); credited in the release notes.
        // The pages' small pictures are 200 px thumbnails; these are the full-size files the lightbox links to.
        static const struct { int g; const char *suffix; const wchar_t *path; } kHd[] = {
            { G_GEARS1,   "-boxart.jpg",     L"/d69d0ec5-dcfb-4e02-ba1b-d66d9032b8f6.jpg" },     // NA 1530x2148
            { G_GEARS2,   "-boxart.jpg",     L"/efd00fb8-5ce4-44a8-81dc-36b44ba9ab4c.jpg" },     // NA 1280x1799
            { G_GEARS3,   "-boxart.jpg",     L"/65b666f4-1ffb-4c58-b337-2671fbdc3f3a.jpg" },     // NA 2017x2867
            { G_JUDGMENT, "-boxart.jpg",     L"/r2_b093f8e2-3a13-409a-8420-0037f5b97a65.jpg" },  // EU 1700x2400 (NA is 967 px)
            { G_GEARS1,   "-background.jpg", L"/f498024e-6fce-410e-9b8d-c9eadc3b851c.jpg" },     // 1920x1080, Shagg's pick
            { G_GEARS2,   "-background.jpg", L"/b914653f-2b5d-43ca-bdf0-92fdcaa497ea.jpg" },     // 1920x1080, Shagg's pick
            { G_JUDGMENT, "-background.jpg", L"/f4f66b95-e4e7-4b31-a011-811ac6e33fd1.jpg" },     // 1920x1080, Shagg's pick
            { G_GEARS3,   "-background.jpg", L"/bb39f832-8072-4843-a650-1025cca5f98b.jpg" },     // 1920x1080 (Shagg: x360db's Gears 3 one replaced; the others stay x360db, 1280x720 originals)
        };
        for (const auto &h : kHd) {
            std::string data;
            if (http_get_from(L"images.launchbox-app.com", h.path, data) &&
                data.size() > 2 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8 &&   // a JPEG
                write_file(join(dir, std::string(game_def(h.g).key) + h.suffix), data)) got++;
        }
        g_artState = got ? 2 : 3;
    }).detach();
}

int art_download_poll()   // 2 done, 3 failed (each reported once), else 0 / 1
{
    int s = g_artState.load();
    if (s >= 2) g_artState = 0;
    return s;
}

// ---- the 3D carry ----------------------------------------------------------------------------------------------------
struct Proj {
    ImVec2 c;          // the box's centre on screen
    float H;           // its height on screen when facing straight on
    float yaw;         // radians; > 0 turns its right edge away
    float f;           // focal length
    ImVec2 flat0;      // where the flat drawing was made (top-left), and its size
    ImVec2 flatSize;
    ImVec2 map(float u, float v, float z) const   // u, v in -0.5..0.5 of the cover; z towards the back, per height
    {
        float x = u * H * kCoverAspect, zz = z * H;
        float xr = x * cosf(yaw) + zz * sinf(yaw), zr = -x * sinf(yaw) + zz * cosf(yaw);
        float k = f / (f + zr);
        return ImVec2(c.x + xr * k, c.y + v * H * k);
    }
};

// Carries the vertices [v0, end) drawn flat in p.flat0..+flatSize onto the face at depth z; 'fade' (reflection)
// multiplies alpha by how far down the cover a vertex is.
static void carry(ImDrawList *dl, int v0, const Proj &p, float z, bool mirror, float fadeTop, float fadeBottom)
{
    for (int i = v0; i < dl->VtxBuffer.Size; i++) {
        ImDrawVert &vt = dl->VtxBuffer[i];
        float u = (vt.pos.x - p.flat0.x) / p.flatSize.x - 0.5f, v = (vt.pos.y - p.flat0.y) / p.flatSize.y - 0.5f;
        if (mirror) {
            float t = v + 0.5f;   // 0 at the cover's top .. 1 at its bottom; the mirror shows the bottom nearest the floor
            float al = fadeBottom + (fadeTop - fadeBottom) * (1.0f - t);
            al = std::max(0.0f, std::min(1.0f, al));
            vt.col = (vt.col & 0x00FFFFFF) | ((ImU32)(((vt.col >> 24) & 0xFF) * al) << 24);
            v = 1.0f - v;      // below the box: its bottom edge touches the box's
        }
        vt.pos = p.map(u, v, z);
    }
}

// The cover drawn flat in a w x h rectangle at 'o': the player's scan, or one made from shapes and type.
static void draw_cover_flat(App &a, ImDrawList *dl, int g, ImVec2 o, float w, float h, float light)
{
    const Cover &cv = a.cover[g];
    ImU32 shade = U(ImVec4(light, light, light, 1));
    if (cv.tex) {
        // GitHub #241: a picture of another shape (a SteamGridDB 600x900 is 0.67 wide per 1 high) is cropped to the case
        // from its middle, not stretched
        float ua = 0, us = 1, va = 0, vs = 1;
        if (cv.w > 0 && cv.h > 0 && w > 0 && h > 0) {
            float img = (float)cv.w / cv.h, box = w / h;
            if (img > box) { us = box / img; ua = (1 - us) * 0.5f; }
            else { vs = img / box; va = (1 - vs) * 0.5f; }
        }
        // thin vertical strips, so the picture bends with the turn instead of skewing as two triangles
        const int strips = 24;
        for (int i = 0; i < strips; i++) {
            float u0 = (float)i / strips, u1 = (float)(i + 1) / strips;
            for (int j = 0; j < 4; j++) {
                float t0 = j / 4.0f, t1 = (j + 1) / 4.0f;
                dl->AddImage((ImTextureID)(intptr_t)cv.tex, ImVec2(o.x + u0 * w, o.y + t0 * h), ImVec2(o.x + u1 * w, o.y + t1 * h),
                             ImVec2(ua + u0 * us, va + t0 * vs), ImVec2(ua + u1 * us, va + t1 * vs), shade);
            }
        }
        return;
    }
    const GameDef &d = game_def(g);
    static const ImVec4 tints[G_ALL] = { ImVec4(0.20f, 0.30f, 0.42f, 1), ImVec4(0.42f, 0.30f, 0.16f, 1), ImVec4(0.40f, 0.12f, 0.10f, 1),
                                         ImVec4(0.26f, 0.30f, 0.24f, 1) };
    ImVec4 t = tints[g];
    auto L = [&](ImVec4 c) { return U(ImVec4(c.x * light, c.y * light, c.z * light, c.w)); };
    ImVec2 b(o.x + w, o.y + h);
    // the case's band across the top (in the case's green) and the cover below it
    float band = h * 0.075f;
    dl->AddRectFilledMultiColor(ImVec2(o.x, o.y + band), b, L(ImVec4(t.x * 0.55f, t.y * 0.55f, t.z * 0.55f, 1)), L(ImVec4(t.x * 0.55f, t.y * 0.55f, t.z * 0.55f, 1)),
                                L(ImVec4(0.03f, 0.03f, 0.035f, 1)), L(ImVec4(0.03f, 0.03f, 0.035f, 1)));
    // the city burning on the horizon, from the background's own shapes
    for (int i = 0; i < 14; i++) {
        float x0 = o.x + w * (i / 14.0f), bw = w / 14.0f * (0.7f + 0.3f * sinf(i * 3.1f + g));
        float bh = h * (0.08f + 0.14f * (0.5f + 0.5f * sinf(i * 1.7f + g * 2.3f)));
        dl->AddRectFilled(ImVec2(x0, o.y + h * 0.80f - bh), ImVec2(x0 + bw, o.y + h * 0.80f), L(ImVec4(0.02f, 0.02f, 0.025f, 1)));
    }
    dl->AddRectFilled(ImVec2(o.x, o.y + h * 0.80f), b, L(ImVec4(0.02f, 0.02f, 0.025f, 1)));
    dl->AddRectFilledMultiColor(ImVec2(o.x, o.y + h * 0.62f), ImVec2(b.x, o.y + h * 0.80f), L(ImVec4(t.x, t.y, t.z, 0.0f)), L(ImVec4(t.x, t.y, t.z, 0.0f)),
                                L(ImVec4(t.x * 1.6f, t.y * 1.2f, t.z * 0.8f, 0.55f)), L(ImVec4(t.x * 1.6f, t.y * 1.2f, t.z * 0.8f, 0.55f)));
    // a big machine cog behind the title
    th_cog(dl, ImVec2(o.x + w * 0.5f, o.y + h * 0.43f), w * 0.40f, 12, 0.13f * g, L(ImVec4(0.55f, 0.56f, 0.58f, 0.22f)), L(ImVec4(0.03f, 0.03f, 0.035f, 0.5f)));
    dl->AddRectFilledMultiColor(ImVec2(o.x, o.y), ImVec2(b.x, o.y + band), L(ImVec4(0.30f, 0.62f, 0.14f, 1)), L(ImVec4(0.30f, 0.62f, 0.14f, 1)),
                                L(ImVec4(0.16f, 0.40f, 0.07f, 1)), L(ImVec4(0.16f, 0.40f, 0.07f, 1)));
    dl->AddLine(ImVec2(o.x, o.y + band), ImVec2(b.x, o.y + band), L(ImVec4(0.85f, 0.88f, 0.8f, 0.7f)), h * 0.004f);
    // the title: "GEARS OF WAR" and the big number / word (plain type, no logo)
    // Gears 1 (no number): "GEARS OF" over a big "WAR"
    const bool one = g == G_GEARS1;
    const char *top = one ? "GEARS OF" : "GEARS OF WAR", *big = g == G_GEARS2 ? "2" : g == G_GEARS3 ? "3" : one ? "WAR" : "JUDGMENT";
    float sTop = h * 0.075f, sBig = g == G_JUDGMENT ? h * 0.13f : one ? h * 0.20f : h * 0.30f;
    ImVec2 st = F_TITLE->CalcTextSizeA(sTop, FLT_MAX, 0, top);
    float topY = o.y + h * (g == G_JUDGMENT ? 0.26f : one ? 0.22f : 0.18f);
    dl->AddText(F_TITLE, sTop, ImVec2(o.x + (w - st.x) * 0.5f + h * 0.004f, topY + h * 0.004f), IM_COL32(0, 0, 0, 160), top);
    dl->AddText(F_TITLE, sTop, ImVec2(o.x + (w - st.x) * 0.5f, topY), L(ImVec4(0.90f, 0.88f, 0.84f, 1)), top);
    ImVec2 sb = F_TITLE->CalcTextSizeA(sBig, FLT_MAX, 0, big);
    if (sb.x > w * 0.9f) { sBig *= w * 0.9f / sb.x; sb = F_TITLE->CalcTextSizeA(sBig, FLT_MAX, 0, big); }
    float bigY = topY + st.y * 1.05f;
    dl->AddText(F_TITLE, sBig, ImVec2(o.x + (w - sb.x) * 0.5f + h * 0.006f, bigY + h * 0.006f), IM_COL32(0, 0, 0, 170), big);
    dl->AddText(F_TITLE, sBig, ImVec2(o.x + (w - sb.x) * 0.5f, bigY), L(ImVec4(0.66f, 0.07f, 0.09f, 1)), big);
    // a hazard strip and the year at the foot
    th_hazard(dl, ImVec2(o.x, o.y + h * 0.93f), ImVec2(b.x, o.y + h * 0.945f), light * 0.8f);
    float sy = h * 0.035f;
    ImVec2 ys = F_HEAD->CalcTextSizeA(sy, FLT_MAX, 0, d.year);
    dl->AddText(F_HEAD, sy, ImVec2(b.x - ys.x - w * 0.05f, o.y + h * 0.87f), L(ImVec4(0.7f, 0.7f, 0.68f, 1)), d.year);
    dl->AddText(F_HEAD, sy, ImVec2(o.x + w * 0.05f, o.y + h * 0.87f), L(ImVec4(0.7f, 0.7f, 0.68f, 1)), tr("PC PORT"));
    dl->AddRect(o, b, L(ImVec4(1, 1, 1, 0.08f)), 0, 0, h * 0.003f);
}

void draw_box(App &a, int g, ImVec2 center, float H, float yawDeg, float light, bool reflection)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    Proj p;
    p.c = center; p.H = H; p.yaw = yawDeg * 3.14159265f / 180.0f; p.f = H * 2.6f;
    float w = H * kCoverAspect;
    // the flat drawing is made off to one side at the box's own size (the carry moves it into place)
    p.flat0 = ImVec2(center.x - w * 0.5f, center.y - H * 0.5f);
    p.flatSize = ImVec2(w, H);

    // reflection on the floor first (under everything)
    if (reflection) {
        int v0 = dl->VtxBuffer.Size;
        draw_cover_flat(a, dl, g, p.flat0, w, H, light * 0.5f);
        carry(dl, v0, p, 0, true, 0.0f, 0.28f);
    }
    // the spine: on whichever side faces the viewer
    bool rightSide = p.yaw < 0;   // turned left: its right edge comes forward and the right spine shows
    if (fabsf(p.yaw) > 0.02f) {
        float u = rightSide ? 0.5f : -0.5f;
        ImVec2 q0 = p.map(u, -0.5f, 0), q1 = p.map(u, -0.5f, kDepth), q2 = p.map(u, 0.5f, kDepth), q3 = p.map(u, 0.5f, 0);
        ImU32 sc = U(ImVec4(0.06f * light, 0.07f * light, 0.06f * light, 1));
        dl->AddQuadFilled(q0, q1, q2, q3, sc);
        // the green band runs round the spine too
        ImVec2 b0 = p.map(u, -0.5f, 0), b1 = p.map(u, -0.5f, kDepth), b2 = p.map(u, -0.425f, kDepth), b3 = p.map(u, -0.425f, 0);
        dl->AddQuadFilled(b0, b1, b2, b3, U(ImVec4(0.22f * light, 0.48f * light, 0.10f * light, 1)));
        dl->AddLine(q0, q3, U(ImVec4(1, 1, 1, 0.12f * light)), S(1));
    }
    // the cover
    int v0 = dl->VtxBuffer.Size;
    draw_cover_flat(a, dl, g, p.flat0, w, H, light);
    carry(dl, v0, p, 0, false, 1, 1);
    // a sheen across the plastic sleeve
    ImVec2 s0 = p.map(-0.5f, -0.5f, 0), s1 = p.map(0.5f, -0.5f, 0), s2 = p.map(0.5f, 0.5f, 0), s3 = p.map(-0.5f, 0.5f, 0);
    (void)s2;
    dl->AddQuadFilled(s0, ImVec2(s0.x + (s1.x - s0.x) * 0.45f, s0.y + (s1.y - s0.y) * 0.45f),
                      ImVec2(s3.x + (s1.x - s0.x) * 0.15f, s3.y), s3, IM_COL32(255, 255, 255, (int)(10 * light)));
}

// ---- the carousel ----------------------------------------------------------------------------------------------------
// The carousel works in slots of the library (the added games in release order, library_games); a.front stays a game
// index, a.carPos is a slot position in the library.
std::vector<int> library_games(const App &a)
{
    std::vector<int> v;
    for (int s = 0; s < G_ALL; s++)
        if (game_in_library(a.st[game_at_slot(s)])) v.push_back(game_at_slot(s));
    return v;
}

int library_slot(const App &a, int g)
{
    const std::vector<int> v = library_games(a);
    for (size_t i = 0; i < v.size(); i++) if (v[i] == g) return (int)i;
    return -1;
}

static float wrap_d(float d, int count)   // -count/2 .. count/2
{
    const float n = (float)std::max(1, count), half = n * 0.5f;
    while (d > half) d -= n;
    while (d < -half) d += n;
    return d;
}

static void turn(App &a, int dir)
{
    const std::vector<int> lib = library_games(a);
    const int n = (int)lib.size();
    if (n == 0) return;
    const int s = std::max(0, library_slot(a, a.front));
    a.front = lib[((s + dir) % n + n) % n];
    a.ini.seti("Front", "Box", a.front);
}

// 0.4.6 (Shagg 5 Nov 18:07): a longer explanation of a drawn line shows when the mouse rests on it
static void hover_tip(ImVec2 p0, ImVec2 p1, const char *text)
{
    if (!ImGui::IsWindowHovered() || !ImGui::IsMouseHoveringRect(p0, p1) || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(S(460), FLT_MAX));
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(S(440));
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// No game added yet: a short welcome in place of the carousel, with the way to add one
static void empty_draw(App &a, ImVec2 size, bool nav)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float cx = size.x * 0.5f, wrap = std::min(size.x - S(120), S(720));
    float y = size.y * 0.30f;
    th_cog(dl, ImVec2(cx, y), S(34), 10, (float)ImGui::GetTime() * 0.15f, U(col::redHi, 0.9f), U(ImVec4(0.03f, 0.03f, 0.035f, 1)));
    y += S(54);
    auto centred = [&](ImFont *f, float fs, ImVec4 c, const char *t) {
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, wrap, t);
        dl->AddText(f, fs, ImVec2(cx - ts.x * 0.5f, y), U(c), t, nullptr, wrap);
        y += ts.y;
    };
    centred(F_HEAD, FS(F_HEAD) * 1.25f, col::text, tr("Your library is empty"));
    y += S(8);
    // 0.4.6 (Shagg 4 Nov): short; drag and drop first (ADD A GAME below opens the same import, for controllers)
    centred(F_BODY, FS(F_BODY), col::amber, tr("Drag and drop your game, Title Update or DLC files here to install them."));
    y += S(4);
    {   // 0.4.6: one short line; the cloud-folder advice is its tooltip
        const float y0 = y;
        centred(F_BODY, FS(F_BODY), col::dim, tr("COGBox does not include game files. See the README for details."));
        hover_tip(ImVec2(cx - wrap * 0.5f, y0), ImVec2(cx + wrap * 0.5f, y),
                  tr("Install COGBox outside cloud-synced folders such as OneDrive, Dropbox or Google Drive - syncing can lock, move or partly update files while they are in use."));
    }
    y += S(22);
    const float bw = T(180), bh = T(36);
    ImGui::SetCursorScreenPos(ImVec2(cx - bw * 0.5f, y));
    const bool busy = a.job.state.load() == 1;
    (void)bw; (void)bh; (void)busy; (void)nav;   // 0.4.6 (Shagg 5 Nov): drag and drop only
    {   // proton049 / 0.6.1: where dragging doesn't work (Steam Deck Game Mode, some Linux desktops): pick, paste or search
        ImGui::SetCursorScreenPos(ImVec2(cx - linux_copy_buttons_width(a) * 0.5f, y));
        linux_copy_buttons(a);
    }
}

static std::string last_played_text(int64_t t)
{
    if (t <= 0) return "";
    int64_t ago = unix_now() - t;
    if (ago < 3600) return "played just now";
    if (ago < 86400) return "played today";
    if (ago < 2 * 86400) return "played yesterday";
    char b[64];
    snprintf(b, sizeof b, "played %d days ago", (int)(ago / 86400));
    return b;
}

void backdrop_draw(App &a, ImDrawList *dl, ImVec2 size, int g, float alpha)
{
    const Cover &b = a.backdrop[g];
    if (!b.tex || alpha <= 0) return;
    float s = std::max(size.x / b.w, size.y / b.h), w = b.w * s, h = b.h * s;
    ImVec2 p((size.x - w) * 0.5f, (size.y - h) * 0.5f);
    int v = (int)(255 * alpha);
    dl->AddImage((ImTextureID)(intptr_t)b.tex, p, ImVec2(p.x + w, p.y + h), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(150, 150, 150, v));
}

SDL_Texture *player_icon_texture(App &a, const std::string &rel);   // player_icon.cpp
bool player_icon_picker(App &a, const std::string &letter);
void player_icon_rescan();

// 0.4.6 (Shagg 6 Nov): the player plate on the front screen - an initial in a crimson ring, PLAYER over the name.
// Click (or Back / View) opens a small box to change the name: CogBox.ini [Profile] Gamertag, the same rules as the
// runtime's Player1Gamertag (ASCII letters, digits and spaces, 15 at most; empty means "User").
// 0.6.0 (Shagg 11 Nov): delete a profile (2..Count; profile 1 holds every old save and the shared downloaded content, so it
// stays). Nothing is erased: its saves in every game, its online identity folder and its name / icon go to
// <exe>\_old-files\deleted-profile-<id>-<stamp>. The profiles above it move down one number (folders + CogBox.ini), so the
// ids stay 1..Count. Only with no game running. Returns "" or what went wrong (nothing is renumbered after a failure).
// a directory junction (mount point) - never a symlink or a cloud placeholder - so removing it removes only the link
static bool is_junction(const std::string &path)
{
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(widen(path).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
}
static std::string profile_delete(App &a, int d)
{
    const int count = std::max<int>(1, (int)a.ini.geti("Profiles", "Count", 1));
    if (d < 2 || d > count) return "this profile can't be deleted";
    if (a.run.proc) return "close the game first";
    if (social_delete_busy()) return "wait until the online account delete has finished";
    const std::string aside = join(join(exe_dir(), "_old-files"), "deleted-profile-" + std::to_string(d) + "-" + now_stamp());
    if (dir_exists(aside)) return "try again in a second";
    auto gname = [](int g) { std::string r = game_root(g); return r.substr(r.find_last_of("\\/") + 1); };
    // every move, in order: the profile's own folders out of the way, then each higher profile down one number.
    // A missing source is skipped; an existing target stops everything before anything moves.
    std::vector<std::pair<std::string, std::string>> plan;
    for (int g = 0; g < G_COUNT; g++) {
        const std::string u = game_user_dir_for(g, d);
        plan.push_back({ u, join(join(aside, gname(g)), u.substr(u.find_last_of("\\/") + 1)) });
    }
    plan.push_back({ profile_dir(exe_dir(), std::to_string(d)), join(aside, "online-identity") });
    for (int k = d + 1; k <= count; k++) {
        for (int g = 0; g < G_COUNT; g++) plan.push_back({ game_user_dir_for(g, k), game_user_dir_for(g, k - 1) });
        plan.push_back({ profile_dir(exe_dir(), std::to_string(k)), profile_dir(exe_dir(), std::to_string(k - 1)) });
    }
    // the online worker uses the signed-in profile's identity folder: stopped while its folder moves
    if (!social_stop_wait(5000)) { social_restart(a); return "the online connection is busy - try again in a moment"; }
    std::vector<std::pair<std::string, std::string>> done;
    std::string err;
    for (auto &m : plan) {
        if (!dir_exists(m.first)) continue;
        if (dir_exists(m.second)) { err = "a folder is in the way: " + m.second; break; }
        make_dirs(m.second.substr(0, m.second.find_last_of("\\/")));
        if (!MoveFileExW(widen(m.first).c_str(), widen(m.second).c_str(), 0)) { err = "couldn't move " + m.first + " (is a file in it open?)"; break; }
        done.push_back(m);
    }
    if (!err.empty()) {   // put everything back, newest first; CogBox.ini is untouched
        std::string stuck;
        for (auto it = done.rbegin(); it != done.rend(); ++it)
            if (!MoveFileExW(widen(it->second).c_str(), widen(it->first).c_str(), 0)) stuck += it->second + "  ->  should be  " + it->first + "\r\n";
        social_restart(a);
        if (stuck.empty()) return err;
        make_dirs(join(exe_dir(), "_old-files"));
        const std::string note = join(join(exe_dir(), "_old-files"), "profile-delete-NOT-UNDONE-" + now_stamp() + ".txt");
        write_file(note, "Deleting a profile failed (" + err + ") and these folders could not be moved back.\r\nMove each one back by hand (with COGBox closed):\r\n" + stuck);
        return err + " - and some folders could not be moved back: see " + note;
    }
    // the moved-aside saves' links to the shared downloaded content: removed (only the link), so cleaning up _old-files
    // can never reach the shared content through them
    std::string linkLeft;
    for (int g = 0; g < G_COUNT; g++) {
        const std::string u = game_user_dir_for(g, d);
        const std::string l = join(join(join(aside, gname(g)), u.substr(u.find_last_of("\\/") + 1)), "0000000000000000");
        if (is_junction(l) && !RemoveDirectoryW(widen(l).c_str())) linkLeft = l;
    }
    const std::string sec = "Profile." + std::to_string(d);
    std::string keep = "[" + sec + "]\r\n";
    for (auto &kv : a.ini.section(sec)) keep += kv.first + " = " + kv.second + "\r\n";
    make_dirs(aside); write_file(join(aside, "profile.ini"), keep);
    if (!linkLeft.empty()) write_file(join(aside, "READ ME - contains a link.txt"), "This folder still has a link to the shared downloaded content:\r\n" + linkLeft + "\r\nDelete only that link (it is not a real folder), never what it shows.\r\n");
    a.ini.clear_section(sec);
    for (int k = d + 1; k <= count; k++) {
        const std::string from = "Profile." + std::to_string(k), to = "Profile." + std::to_string(k - 1);
        a.ini.clear_section(to);
        for (auto &kv : a.ini.section(from)) a.ini.set(to, kv.first, kv.second);
        a.ini.clear_section(from);
    }
    const int cur = current_profile();
    const int now = cur == d ? 1 : cur > d ? cur - 1 : cur;
    a.ini.seti("Profiles", "Count", count - 1); a.ini.seti("Profiles", "Current", now); a.ini.save();
    set_current_profile(now); social_restart(a);
    return "";
}

// 0.4.9 split-screen: `slot` 2-4 = the extra players' plates (shown when the game in front has Players 2+), [Profile]
// Gamertag2..4 (--user_gamertag2..4, SDK patch 71); empty means "Player N". Same look; no icon and no D-pad stop for them.
// Returns the plate's width.
static float player_plate(App &a, ImDrawList *dl, ImVec2 o, bool nav, int slot = 1)
{
    const std::string key = slot > 1 ? "Gamertag" + std::to_string(slot) : std::string("Gamertag");
    const std::string sec = slot > 1 ? std::string("Profile") : profile_section();   // 0.5.0: player 1 = the current profile
    const std::string sid = std::to_string(slot);
    std::string name = a.ini.get(sec, key);
    const bool unset = name.find_first_not_of(' ') == std::string::npos;
    const std::string pdef = std::string(tr("Player")) + " " + sid;   // the runtime's default name for players 2-4
    const std::string shown = unset ? (slot > 1 ? pdef : std::string(tr("Set your name"))) : name;
    const std::string plabel = slot > 1 ? std::string(tr("PLAYER")) + " " + sid : std::string(tr("PLAYER"));
    const float h = T(40), r = h * 0.5f - S(5);
    const float nameW = F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, shown.c_str()).x;
    const float lblW = F_SMALL->CalcTextSizeA(FS(F_SMALL), FLT_MAX, 0, plabel.c_str()).x;
    const float w = S(10) + r * 2 + S(12) + std::max(nameW, lblW) + S(18);
    ImGui::SetCursorScreenPos(o);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // the D-pad keeps turning the carousel
    const bool click = ImGui::InvisibleButton(("##playerplate" + sid).c_str(), ImVec2(w, h));
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopItemFlag();
    const bool psel = slot == 1 && a.padConnected && a.frontSel == 10;   // 0.4.6: chosen with the D-pad (top row)
    th_plate(dl, o, ImVec2(o.x + w, o.y + h), S(6), hov || psel);
    // GitHub #443 (Steam Deck tester: "no highlighting when hovered"): the lit plate only changed its edge and a shade -
    // lifted under the mouse as a button is (a lighter body; the edge and rivets stay)
    if (hov) th_plate_fill(dl, ImVec2(o.x + S(1.5f), o.y + S(1.5f)), ImVec2(o.x + w - S(1.5f), o.y + h - S(1.5f)), S(5), IM_COL32(255, 255, 255, 30));
    // the badge: a dark disc, a crimson ring, the first letter (or a head-and-shoulders mark when no name is set)
    const ImVec2 c(o.x + S(10) + r, o.y + h * 0.5f);
    dl->AddCircleFilled(c, r, U(ImVec4(0.05f, 0.05f, 0.06f, 1)), 32);
    // 0.4.6: the icon the player chose ([Profile] Icon, player_icon.cpp) in the ring; missing -> the letter as before
    SDL_Texture *icon = slot == 1 ? player_icon_texture(a, a.ini.get(profile_section(), "Icon")) : nullptr;
    const std::string letter = unset ? (slot > 1 ? sid : std::string("?")) : std::string(1, (char)toupper((unsigned char)name[name.find_first_not_of(' ')]));
    if (icon)
        dl->AddImageRounded((ImTextureID)(intptr_t)icon, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), ImVec2(0, 0), ImVec2(1, 1),
                            IM_COL32_WHITE, r);
    dl->AddCircle(c, r, U(hov || psel ? col::redHi : col::red), 32, S(2.2f));
    if (icon) {
    } else if (unset && slot == 1) {
        dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.22f), r * 0.30f, U(col::dim), 20);
        dl->PathArcTo(ImVec2(c.x, c.y + r * 0.62f), r * 0.52f, 3.14159f, 6.28318f, 20);
        dl->PathFillConvex(U(col::dim));
    } else {
        const ImVec2 ts = F_HEAD->CalcTextSizeA(FS(F_HEAD), FLT_MAX, 0, letter.c_str());
        dl->AddText(F_HEAD, FS(F_HEAD), ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), U(col::text), letter.c_str());
    }
    const float tx = c.x + r + S(12);
    const float ls = FS(F_SMALL), ns = FS(F_BOLD), ty = o.y + (h - ls - ns) * 0.5f;
    dl->AddText(F_SMALL, ls, ImVec2(tx, ty), U(col::red), plabel.c_str());
    dl->AddText(F_BOLD, ns, ImVec2(tx, ty + ls), U(unset ? col::dim : col::text), shown.c_str());
    const std::string popup = "##playername" + sid;
    if (hov && !ImGui::IsPopupOpen(popup.c_str())) hover_tip(o, ImVec2(o.x + w, o.y + h),
        slot > 1 ? tr("The name this split-screen player shows in game. Click to change it, or to sign this player out.")
                 : tr("Player 1's profile: its name, icon and saves. Click to rename it, or PROFILES to switch to someone else's or make a new one."));

    static char buf[16] = {};
    static bool iconView = false;   // the box shows the ICON grid in place of the name
    static bool profView = false;   // 0.5.0: the box shows the profile list
    static bool delAsk = false;     // 0.6.0: "Delete this profile" asked, waiting for the second press
    if (click || (slot == 1 && nav && (ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) ||
                          (psel && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))))) {
        std::snprintf(buf, sizeof(buf), "%s", name.c_str());
        iconView = false;
        profView = false;
        ImGui::OpenPopup(popup.c_str());
    }
    ImGui::SetNextWindowPos(ImVec2(o.x, o.y + h + S(8)), ImGuiCond_Appearing);
    if (ImGui::BeginPopup(popup.c_str(), ImGuiWindowFlags_NoMove)) {
      if (profView) {
        // 0.5.0 (Shagg): profiles - each person's own name, icon and saves (downloaded content is shared). Profile 1 is
        // the one from before (every old save). Switching changes player 1; players 2-4 stay.
        if (ImGui::IsWindowAppearing()) delAsk = false;   // a confirm left open last time isn't kept
        ImGui::PushFont(F_BOLD, FS(F_BOLD)); ImGui::TextUnformatted(tr("PROFILES")); ImGui::PopFont();
        ImGui::TextColored(col::dim, "%s", tr("Each profile has its own name, icon and saves in every game."));
        ImGui::Spacing();
        const int count = std::max<int>(1, (int)a.ini.geti("Profiles", "Count", 1)), cur = current_profile();
        for (int id = 1; id <= count; id++) {
            const std::string psec = id <= 1 ? std::string("Profile") : "Profile." + std::to_string(id);
            std::string pn = a.ini.get(psec, "Gamertag");
            if (pn.find_first_not_of(' ') == std::string::npos) pn = std::string(tr("Profile")) + " " + std::to_string(id);
            const std::string lbl = pn + (id == cur ? std::string("   ") + tr("(signed in)") : std::string()) + "###prof" + std::to_string(id);
            if (id == 1 && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            if (th_button(lbl.c_str(), ImVec2(S(300), T(30)), id != cur, F_BOLD)) {
                a.ini.seti("Profiles", "Current", id); a.ini.save(); set_current_profile(id); social_restart(a);
                set_message(a, std::string(tr("Signed in:")) + " " + pn, false);
                profView = false; ImGui::CloseCurrentPopup();
            }
        }
        ImGui::Spacing();
        if (count < 8 && th_button("NEW PROFILE##profnew", ImVec2(S(170), T(28)), true, F_BOLD)) {
            const int id = count + 1;
            a.ini.seti("Profiles", "Count", id); a.ini.seti("Profiles", "Current", id); a.ini.save(); set_current_profile(id); social_restart(a);
            buf[0] = 0; profView = false;   // straight to its name
        }
        ImGui::SameLine(0, S(10));
        if (th_button("BACK##profback", ImVec2(S(120), T(28)), true, F_BOLD) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) { profView = false; delAsk = false; }
        // 0.6.0: delete the signed-in profile (not profile 1), after a second press on a red confirm button
        if (cur > 1) {
            ImGui::Spacing();
            if (!delAsk) {
                if (th_button("DELETE THIS PROFILE##profdel", ImVec2(S(300), T(28)), !a.run.proc, F_BOLD)) delAsk = true;
            } else {
                std::string cn = a.ini.get("Profile." + std::to_string(cur), "Gamertag");
                if (cn.find_first_not_of(' ') == std::string::npos) cn = std::string(tr("Profile")) + " " + std::to_string(cur);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + S(300));
                ImGui::TextColored(col::bad, "%s %s", tr("Delete this profile?"), cn.c_str());
                ImGui::TextColored(col::dim, "%s", tr("Its saves in every game, name and icon move to COGBox's _old-files folder. Downloaded content stays. If it has an online account, delete that first on the Social tab."));
                ImGui::PopTextWrapPos();
                if (th_button_red("DELETE##profdelyes", ImVec2(S(140), T(28)), !a.run.proc, F_BOLD)) {
                    const std::string err = profile_delete(a, cur);
                    if (err.empty()) set_message(a, std::string(tr("Profile deleted:")) + " " + cn, false);
                    else set_message(a, std::string(tr("Couldn't delete the profile:")) + " " + err, true);
                    delAsk = false; profView = false; ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0, S(10));
                if (th_button("CANCEL##profdelno", ImVec2(S(140), T(28)), true, F_BOLD)) delAsk = false;
            }
        }
      } else if (iconView) {
        // 0.4.6: the icon grid (player_icon.cpp). D-pad moves, A picks, B closes (Dear ImGui's own nav cancel).
        if (player_icon_picker(a, letter)) { iconView = false; social_send_icon(a); }
        ImGui::TextColored(col::dim, "%s", tr("D-pad choose   A pick   B close"));
        ImGui::Spacing();
        if (th_button("BACK##iconback", ImVec2(S(140), T(28)), true, F_BOLD)) iconView = false;
      } else {
        static const char *k_tip = "Up to 15 letters, digits or spaces. Empty: \"User\".";
        static const char *k_tipN = "Up to 15 letters, digits or spaces. Empty: \"Player N\".";
        ImGui::PushFont(F_BOLD, FS(F_BOLD));
        ImGui::TextUnformatted(slot > 1 ? (std::string(tr("PLAYER NAME")) + " " + sid).c_str() : tr("PLAYER NAME"));
        ImGui::PopFont();
        ImGui::TextColored(col::dim, "%s", tr(slot > 1 ? k_tipN : k_tip));
        auto filter = [](ImGuiInputTextCallbackData *d) -> int {   // Xbox gamertags: letters, digits, spaces
            const ImWchar ch = d->EventChar;
            return (ch < 128 && (std::isalnum(static_cast<int>(ch)) || ch == ' ')) ? 0 : 1;
        };
        // 0.4.6 (Shagg 6 Nov): with a controller an on-screen keyboard - D-pad to a key, A types it; X deletes, Y adds a
        // space, START saves, B closes. With no controller the text box takes the keyboard as before.
        const bool pad = a.padConnected;
        if (!pad && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(S(260));
        const bool enter = ImGui::InputText("##gamertag", buf, sizeof(buf),
                                            ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_EnterReturnsTrue, filter);
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())   // GitHub #443: the box showed no hover highlight
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), U(col::red), S(3), 0, S(1.5f));
        bool save = enter;
        if (pad) {
            static bool upper = true;
            auto put = [&](char ch) { const size_t n = strlen(buf); if (n < sizeof(buf) - 1) { buf[n] = ch; buf[n + 1] = 0; } };
            auto del = [&]() { const size_t n = strlen(buf); if (n) buf[n - 1] = 0; };
            static const char *rows[] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
            const float k = T(30), g = S(4);
            ImGui::Spacing();
            for (int r = 0; r < 4; r++) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + r * (k + g) * 0.5f * (r > 1 ? 1.0f : float(r)));
                for (const char *c = rows[r]; *c; c++) {
                    char ch = (upper || !isalpha((unsigned char)*c)) ? *c : (char)tolower((unsigned char)*c);
                    char lbl[8]; std::snprintf(lbl, sizeof lbl, "%c###k%c", ch, *c);
                    if (c != rows[r]) ImGui::SameLine(0, g);
                    if (r == 0 && c == rows[0] && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                    if (th_button(lbl, ImVec2(k, k), true, F_BOLD)) put(ch);
                    if (r == 0 && c == rows[0] && ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
                }
            }
            if (th_button(upper ? "abc###kcase" : "ABC###kcase", ImVec2(k * 2 + g, k), true, F_BOLD)) upper = !upper;
            ImGui::SameLine(0, g);
            if (th_button("SPACE###kspace", ImVec2(k * 4 + g * 3, k), true, F_BOLD)) put(' ');
            ImGui::SameLine(0, g);
            if (th_button("DEL###kdel", ImVec2(k * 2 + g, k), true, F_BOLD)) del();
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) del();
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) put(' ');
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false)) save = true;
            ImGui::TextColored(col::dim, "%s", tr("X delete   Y space   START save   B close"));
        }
        ImGui::Spacing();
        if (th_button("SAVE NAME", ImVec2(S(140), T(28)), true, F_BOLD)) save = true;
        ImGui::SameLine(0, S(10));
        if (slot == 1) {
            if (th_button("ICON##playericon", ImVec2(S(100), T(28)), true, F_BOLD)) { iconView = true; player_icon_rescan(); }   // 0.4.6: the picture in the ring
            ImGui::SameLine(0, S(10));
            if (th_button("PROFILES##playerprofiles", ImVec2(S(130), T(28)), true, F_BOLD)) profView = true;   // 0.5.0: switch / new
            ImGui::SameLine(0, S(10));
        }
        if (slot > 1) {   // 0.5.0 (Shagg): sign this player (and any after them) out of the game in front
            if (th_button("SIGN OUT##playerout", ImVec2(S(130), T(28)), true, F_BOLD)) {
                const int g = a.front;
                if (g >= 0 && g < G_COUNT && game_is_port(g)) {
                    a.cur[g].set("Players", slot - 2);   // Players = extra players; slot 2 out -> 0 (one player)
                    a.dirty[g] = true;
                    settings_save(a, g);
                    set_message(a, std::string(tr("Signed out:")) + " " + shown + (slot < 4 ? std::string(" ") + tr("(and any players after them)") : std::string()), false);
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0, S(10));
        }
        if (th_button("CANCEL", ImVec2(S(140), T(28)), true, F_BOLD) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            ImGui::CloseCurrentPopup();   // 0.4.6 review: B / Esc close it too
        if (save) { a.ini.set(sec, key, buf); a.ini.save(); if (slot == 1) social_rename(a, buf); ImGui::CloseCurrentPopup(); }
      }
        ImGui::EndPopup();
    }
    return w;
}

// COGBOX_PADLOG=1: one line per frame (only while something changes or a pad / arrow key is held) in padlog.txt next
// to the exe - every input the front screen's `nav` gate and Dear ImGui's routing depend on, plus SDL's own D-pad
// state, so a pad that SDL sees but the carousel ignores shows where it stops.
int g_padlogFrontOwn = -1;   // main.cpp sets it each frame
static void pad_log(App &a, bool nav)
{
    static int on = -1;
    if (on < 0) on = getenv("COGBOX_PADLOG") && atoi(getenv("COGBOX_PADLOG")) ? 1 : 0;
    if (!on) return;
    static FILE *f = nullptr;
    if (!f) {
        f = _wfopen((exe_dir_w() + L"\\padlog.txt").c_str(), L"w");
        if (!f) { on = 0; return; }
        fprintf(f, "COGBox %s pad log\n", COGBOX_VERSION);
    }
    ImGuiContext &g = *GImGui;
    ImGuiIO &io = ImGui::GetIO();
    auto kd = [](ImGuiKey k) { return ImGui::IsKeyDown(k) ? 1 : 0; };
    auto kp = [](ImGuiKey k) { return ImGui::IsKeyPressed(k) ? 1 : 0; };
    auto own = [](ImGuiKey k) { return (unsigned)ImGui::GetKeyOwner(k); };
    auto rawd = [&](ImGuiKey k) { return ImGui::GetKeyData(k)->Down ? 1 : 0; };   // ignores ownership
    int sdlN = 0, sdlL = 0, sdlR = 0, sdlX = 0;
    if (SDL_JoystickID *ids = SDL_GetGamepads(&sdlN)) {
        for (int i = 0; i < sdlN; i++)
            if (SDL_Gamepad *gp = SDL_GetGamepadFromID(ids[i])) {
                sdlL |= SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_LEFT) ? 1 << i : 0;
                sdlR |= SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ? 1 << i : 0;
                if (i == 0) sdlX = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX);
            }
        SDL_free(ids);
    }
    std::string popups;
    for (auto &p : g.OpenPopupStack) { popups += p.Window ? p.Window->Name : "?"; popups += ";"; }
    char line[1024];
    std::snprintf(line, sizeof line,
        "nav=%d modal=%d job=%d popupAny=%d popups=[%s] frontOwn=%d screen=%d zoomTo=%d cfg=%x hasPad=%d padConn=%d lastPad=%d "
        "kbFocus=%d navWin=%s active=%x wantKb=%d | ImGui down L/R/sL/sR=%d%d%d%d raw=%d%d%d%d pressed=%d%d%d%d A=%d LB=%d RB=%d "
        "own L/R=%x/%x | SDL pads=%d dpadL=%x dpadR=%x lx=%d",
        nav, a.modal.open, a.job.state.load(), ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), popups.c_str(), g_padlogFrontOwn,
        (int)a.screen, (int)a.zoomTo, (unsigned)io.ConfigFlags, (io.BackendFlags & ImGuiBackendFlags_HasGamepad) ? 1 : 0,
        a.padConnected, a.lastPad, SDL_GetKeyboardFocus() ? 1 : 0, g.NavWindow ? g.NavWindow->Name : "-", (unsigned)g.ActiveId,
        io.WantCaptureKeyboard,
        kd(ImGuiKey_GamepadDpadLeft), kd(ImGuiKey_GamepadDpadRight), kd(ImGuiKey_GamepadLStickLeft), kd(ImGuiKey_GamepadLStickRight),
        rawd(ImGuiKey_GamepadDpadLeft), rawd(ImGuiKey_GamepadDpadRight), rawd(ImGuiKey_GamepadLStickLeft), rawd(ImGuiKey_GamepadLStickRight),
        kp(ImGuiKey_GamepadDpadLeft), kp(ImGuiKey_GamepadDpadRight), kp(ImGuiKey_GamepadLStickLeft), kp(ImGuiKey_GamepadLStickRight),
        kd(ImGuiKey_GamepadFaceDown), kd(ImGuiKey_GamepadL1), kd(ImGuiKey_GamepadR1),
        own(ImGuiKey_GamepadDpadLeft), own(ImGuiKey_GamepadDpadRight), sdlN, sdlL, sdlR, sdlX);
    static std::string last;
    const bool held = sdlL || sdlR || rawd(ImGuiKey_GamepadDpadLeft) || rawd(ImGuiKey_GamepadDpadRight) || abs(sdlX) > 8000;
    if (line != last || held) {
        fprintf(f, "%d %.3f %s\n", ImGui::GetFrameCount(), ImGui::GetTime(), line);
        fflush(f);
        last = line;
    }
}

void front_draw(App &a, ImVec2 size)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGuiIO &io = ImGui::GetIO();
    double now = ImGui::GetTime();
    // input: arrows / D-pad / stick / wheel turn it (not while a box or menu has the keyboard)
    bool nav = !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !a.modal.open && a.job.state.load() != 1 &&
               a.zoomTo == SCR_FRONT;   // not while zooming into a page
    pad_log(a, nav);   // COGBOX_PADLOG=1 (0.4.6 pad diagnostic)
    if (nav) {
        // Shagg 21:44: the D-pad (and left stick, arrow keys, mouse wheel, a click on a side box) turns the carousel; LB / RB
        // choose between Play, Settings and the Achievements side button under the box (a.frontSel), A presses the chosen one
        // 0.4.6 (Shagg 6 Nov): D-pad / stick up goes to the top row (PLAYER, MUSIC, UPDATE ART, EXIT = frontSel 10-13; UPDATE TO = 14, #445),
        // where left / right (and LB / RB) move along it; down goes back to the buttons under the box
        const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft);
        const bool right = ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight);
        const bool up = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp, false);
        const bool down = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown, false);
        const bool musicItem = music_any_source(a) && !library_games(a).empty();
        // #445 (0.6.9): the red UPDATE TO button in the top row is frontSel 14, between PLAYER and MUSIC (its place on screen)
        const bool updateItem = (!update_newer().empty() || getenv("COGBOX_SHOW_UPDATE")) && a.st[a.front].ready != R_NO_PORT;
        auto topStep = [&](int dir) {
            std::vector<int> row{ 10 };
            if (updateItem) row.push_back(14);
            if (musicItem) row.push_back(11);
            row.push_back(12); row.push_back(13);
            size_t i = 0; while (i < row.size() && row[i] != a.frontSel) ++i;
            if (i == row.size()) i = 0;
            const int j = std::max(0, std::min(int(row.size()) - 1, int(i) + dir));
            a.frontSel = row[j];
        };
        if (a.frontSel >= 10) {
            if (!musicItem && a.frontSel == 11) a.frontSel = 12;
            if (!updateItem && a.frontSel == 14) a.frontSel = 10;
            if (left || ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) topStep(-1);
            if (right || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) topStep(1);
            if (down) a.frontSel = 0;
        } else {
            if (left) turn(a, -1);
            if (right) turn(a, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) a.frontSel = std::max(0, a.frontSel - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) a.frontSel = std::min(4, a.frontSel + 1);   // achievements part 4: 3; social step 3: 4; the Fabricator: 5 buttons, frontSel 0-4
            if (up) a.frontSel = 10;
        }
        if (ImGui::IsWindowHovered() && io.MouseWheel != 0) turn(a, io.MouseWheel > 0 ? -1 : 1);
    }
    // Shagg 1 Nov: only the added games are on the carousel. When that set changes (a copy added, a drive unplugged),
    // the carousel jumps to the box in front instead of turning through slots that moved.
    const std::vector<int> lib = library_games(a);
    const int nLib = (int)lib.size();
    {
        static unsigned shown = ~0u;
        unsigned mask = 0;
        for (int g : lib) mask |= 1u << g;
        if (nLib > 0 && library_slot(a, a.front) < 0) {
            a.front = lib[0];
            shown = ~0u;
        }
        if (mask != shown) { shown = mask; a.carPos = (float)std::max(0, library_slot(a, a.front)); a.restSince = now; }
    }
    // ease the short way round
    float target = (float)std::max(0, library_slot(a, a.front)), d = wrap_d(target - a.carPos, nLib);
    float step = std::min(1.0f, io.DeltaTime * 9.0f);
    if (fabsf(d) < 0.002f) { if (a.carPos != target) a.restSince = now; a.carPos = target; }
    else a.carPos += d * step;
    a.carPos = fmodf(a.carPos + std::max(1, nLib), (float)std::max(1, nLib));

    // the corner mark
    {
        ImVec2 m(S(26), S(20));
        th_cog(dl, ImVec2(m.x + S(16), m.y + S(18)), S(16), 10, (float)now * 0.15f, U(col::redHi), U(ImVec4(0.03f, 0.03f, 0.035f, 1)));
        dl->AddText(F_TITLE, FS(F_TITLE), ImVec2(m.x + S(42), m.y), U(col::text), "COGBOX");
    }

    // 0.4.6 (Shagg 6 Nov): the player plate, top left beside the mark - the name every game shows (GitHub #119; it
    // was in the About tab). Click it, or press Back / View, to change it.
    {
        ImVec2 po(S(26) + S(42) + F_TITLE->CalcTextSizeA(FS(F_TITLE), FLT_MAX, 0, "COGBOX").x + S(22), S(18));
        po.x += player_plate(a, dl, po, nav) + S(10);
        // 0.4.9 split-screen: one more plate per extra player of the game in front (its Players setting)
        // (GitHub #443: as played - a saved 4 in Gears 3 is 2 players, one extra plate)
        const int extra = nLib > 0 && game_is_port(a.front) ? std::min(3, gs::played_players((gs::Game)a.front, a.cur[a.front])) : 0;
        for (int p = 2; p <= extra + 1; p++) po.x += player_plate(a, dl, po, nav, p) + S(10);
    }

    if (nLib == 0) empty_draw(a, size, nav);
    else {
        // the boxes, farthest first
        // the box gives up height to the bigger text under it (name, status line, buttons, hint line)
        float under = FS(F_HEAD) * 1.25f + FS(F_BODY) + T(36) + FS(F_SMALL) * 2 + S(70);   // Shagg 1 Nov: + the drop tip
        float H = std::min(std::min(size.y * 0.56f, size.y - under - S(100)), size.x * 0.33f / kCoverAspect);
        float cx = size.x * 0.5f, cy = S(90) + H * 0.5f, spacing = H * kCoverAspect * 1.25f;
        std::vector<int> order(lib.begin(), lib.end());
        auto dist = [&](int g) { return fabsf(wrap_d(library_slot(a, g) - a.carPos, nLib)); };
        std::sort(order.begin(), order.end(), [&](int x, int y) { return dist(x) > dist(y); });
        for (int g : order) {
            float dd = wrap_d(library_slot(a, g) - a.carPos, nLib), ad = std::min(1.0f, fabsf(dd));
            // 0.4.6 (Shagg 4 Nov): at most three whole covers - the front one and one each side; a fourth fades out
            // while the carousel turns and is not drawn at all once it would be past the side ones
            const float away = fabsf(dd);
            if (away >= 1.5f) continue;
            const float edgeFade = away > 1.0f ? std::max(0.0f, 1.0f - (away - 1.0f) * 2.0f) : 1.0f;
            float scale = 1.0f - 0.30f * ad, h = H * scale;
            float yaw = std::max(-1.0f, std::min(1.0f, dd)) * 35.0f;
            float light = 1.0f - 0.45f * ad;
            bool ready = a.st[g].ready == R_READY;
            if (!ready) light *= 0.55f;
            ImVec2 c(cx + dd * spacing, cy + (H - h) * 0.5f);
            // a click on a side box turns to it; on the front box, plays (when ready) or opens the page
            ImVec2 r0(c.x - h * kCoverAspect * 0.5f, c.y - h * 0.5f), r1(c.x + h * kCoverAspect * 0.5f, c.y + h * 0.5f);
            bool hov = nav && ImGui::IsMouseHoveringRect(r0, r1) && ImGui::IsWindowHovered();
            if (hov && ad < 0.1f) light = std::min(1.0f, light * 1.12f + 0.04f);
            int v0 = ImGui::GetWindowDrawList()->VtxBuffer.Size;
            draw_box(a, g, c, h, yaw, light, true);
            // boxes not in front: see-through (Shagg 18:41), more so the further round they are
            float alpha = (1.0f - 0.45f * ad) * edgeFade;
            ImDrawList *bdl = ImGui::GetWindowDrawList();
            for (int vi = v0; alpha < 0.999f && vi < bdl->VtxBuffer.Size; vi++) {
                ImU32 &c32 = bdl->VtxBuffer[vi].col;
                c32 = (c32 & 0x00FFFFFF) | ((ImU32)(((c32 >> 24) & 0xFF) * alpha) << 24);
            }
            if (hov && ImGui::IsMouseClicked(0)) {
                if (ad > 0.5f) turn(a, dd > 0 ? 1 : -1);
            }
            if (hov && ad < 0.1f && ImGui::IsMouseDoubleClicked(0) && ready) play_start(a, g);
        }

        // under the front box: what the player has, play time, then Play and Settings
        int g = a.front;
        const GameDef &gd = game_def(g);
        GameState &st = a.st[g];
        float y = cy + H * 0.5f + S(14);
        auto centred = [&](ImFont *f, float fs, ImVec4 c, const std::string &t, float yy) {
            ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, t.c_str());
            dl->AddText(f, fs, ImVec2(cx - ts.x * 0.5f, yy), U(c), t.c_str());
            return ts.y;
        };
        y += centred(F_HEAD, FS(F_HEAD) * 1.25f, col::text, gd.name, y) + S(2);
        std::string line, lineTip;
        switch (st.ready) {
        case R_READY:
            line = st.useUpdate ? std::string(gd.updateName) : "Disc version";
            if (st.playSeconds > 0) line += "   |   " + human_duration(st.playSeconds) + " " + tr("played");   // GitHub #499: one word is never a piece
            if (st.lastPlayed > 0) line += ", " + last_played_text(st.lastPlayed);
            // Shagg 29 Oct 18:07: an untested game version or title update (or an update made for another disc) still plays,
            // with a warning - unless the player said that exact file works
            // 0.4.6: two words on the line, the advice in its tooltip
            if ((st.xexKnown && !st.xexMatch && !st.xexConfirmed) || (st.useUpdate && st.xexpKnown && !st.xexpMatch && !st.xexpConfirmed)) {
                line += "   |   untested version";
                lineTip = "an untested version - it may not work as it should. Please don't report problems you get with it; use the expected one first";
            }
            break;
        case R_NO_COPY: line = gd.tagline; break;
        case R_COPY_MISSING: line = "Your copy isn't where it was - is its drive connected?"; break;
        case R_NEED_UPDATE: line = std::string(tr("Needs")) + " " + gd.updateName + tr(" - add it from your console or its package file"); break;
        // Discord 24 Nov (Norseus: Gears 2 and 3 suddenly "Not in this release" on 0.6.7): all four games ship now, so this
        // means the game's program is missing from its port folder (an antivirus quarantine or a partial unzip)
        case R_NO_PORT: line = std::string(gd.exeName) + " is missing - unzip COGBox again; check your antivirus"; break;
        }
        {
            const std::string shown = tr(line);   // 0.2.0
            const float lw = F_BODY->CalcTextSizeA(FS(F_BODY), FLT_MAX, 0, shown.c_str()).x, y0 = y;
            y += centred(F_BODY, FS(F_BODY), st.ready == R_READY && lineTip.empty() ? col::dim : col::amber, shown, y) + S(14);
            if (!lineTip.empty()) hover_tip(ImVec2(cx - lw * 0.5f, y0), ImVec2(cx + lw * 0.5f, y), tr(lineTip.c_str()));
        }

        float bw = T(140), bh = T(36), gap = S(14);
        bool running = a.run.proc != nullptr, busy = a.job.state.load() == 1;
        // the controller's choice shows only while a controller is connected; A presses it
        bool sel0 = a.padConnected && a.frontSel == 0, sel1 = a.padConnected && a.frontSel == 1;
        bool sel2 = a.padConnected && a.frontSel == 2;   // achievements part 4
        bool sel3 = a.padConnected && a.frontSel == 3;   // social step 3
        bool sel4 = a.padConnected && a.frontSel == 4;   // FABRICATOR
        bool padA = nav && a.padConnected && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
        // 0.4.6 (Shagg 6 Nov): ACHIEVEMENTS is a third button like the other two, and the row is centred
        const bool achShown = st.ready != R_NO_PORT;
        const float aw = std::max(bw, F_HEAD->CalcTextSizeA(FS(F_HEAD), FLT_MAX, 0, tr("ACHIEVEMENTS")).x + S(36));
        const float sw = std::max(bw, F_HEAD->CalcTextSizeA(FS(F_HEAD), FLT_MAX, 0, tr("SOCIAL")).x + S(36));   // social step 3
        const float fw = std::max(bw, F_HEAD->CalcTextSizeA(FS(F_HEAD), FLT_MAX, 0, tr("FABRICATOR")).x + S(36));
        const float rowW = bw * 2 + gap + (achShown ? gap + aw + gap + sw + gap + fw : 0);
        ImGui::SetCursorScreenPos(ImVec2(cx - rowW * 0.5f, y));
        if (st.ready == R_READY) {
            // A presses the choice LB / RB made (a.frontSel); Enter plays
            if (th_button_red(running ? "RUNNING" : "PLAY", ImVec2(bw, bh), !running && !busy, F_HEAD, sel0) ||
                (nav && !running && !busy && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || (padA && a.frontSel == 0))))
                play_start(a, g);
        } else if (st.ready != R_NO_PORT) {
            // 0.4.6 (Shagg 5 Nov): drag and drop is the only way to add a copy, update or DLC
            th_button_red(st.ready == R_NEED_UPDATE ? "DROP THE UPDATE HERE" : "DROP YOUR COPY HERE", ImVec2(bw, bh), false, F_HEAD, sel0);
        } else {
            th_button_red("PLAY", ImVec2(bw, bh), false, F_HEAD, sel0);
        }
        ImGui::SameLine(0, gap);
        if (th_button("SETTINGS", ImVec2(bw, bh), st.ready != R_NO_PORT, F_HEAD, sel1) ||
            (nav && st.ready != R_NO_PORT && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) || (padA && a.frontSel == 1)))) {
            a.page = g; a.zoomTo = SCR_PAGE; a.zoomStart = now; a.tab = 0; a.barSel = -1;
        }
        // achievements part 4 (0.4.6 style): a small side button right of SETTINGS, not a third big one; it opens the
        // ACHIEVEMENTS tab on All. LB / RB reach it as the third choice.
        if (achShown) {
            ImGui::SameLine(0, gap);
            const bool hit = th_button("ACHIEVEMENTS", ImVec2(aw, bh), true, F_HEAD, sel2);
            hover_tip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), tr("Your achievements in all four games."));
            if (hit || (nav && padA && a.frontSel == 2)) {
                a.page = g; a.zoomTo = SCR_PAGE; a.zoomStart = now; a.tab = (int)gs::Tab::Achievements; a.barSel = -1;
                achievements_tab_open_all();
            }
            // social step 3: SOCIAL, right of ACHIEVEMENTS, opens the SOCIAL tab (friends, invites, the multiplayer server)
            ImGui::SameLine(0, gap);
            const bool socialPressed = th_button("SOCIAL", ImVec2(sw, bh), true, F_HEAD, sel3);
            hover_tip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), tr("Friends, invites and online play."));
            if (socialPressed || (nav && padA && a.frontSel == 3)) {
                a.page = g; a.zoomTo = SCR_PAGE; a.zoomStart = now; a.tab = kTabSocial; a.barSel = -1;
            }
            // FABRICATOR, right of SOCIAL: the local mod manager (LIBRARY, STORE, CREATOR). While it adds or packs a mod,
            // the figure shows in the button's corner and a thin bar along its bottom.
            ImGui::SameLine(0, gap);
            const bool fabPressed = th_button("FABRICATOR", ImVec2(fw, bh), true, F_HEAD, sel4);
            const ImVec2 fb0 = ImGui::GetItemRectMin(), fb1 = ImGui::GetItemRectMax();
            hover_tip(fb0, fb1, tr("Manage your mods and package your own."));
            const int pct = fab_job_percent();
            if (pct != -1) {
                const std::string t = pct >= 0 ? std::to_string(pct) + "%" : std::string("...");
                const float tw = F_SMALL->CalcTextSizeA(FS(F_SMALL) * 0.8f, FLT_MAX, 0, t.c_str()).x;
                ImDrawList *fd = ImGui::GetWindowDrawList();
                fd->AddText(F_SMALL, FS(F_SMALL) * 0.8f, ImVec2(fb1.x - tw - S(10), fb0.y + S(2)), U(col::amber), t.c_str());
                const float x0 = fb0.x + S(10), x1 = fb1.x - S(10);
                fd->AddRectFilled(ImVec2(x0, fb1.y - S(5)), ImVec2(x1, fb1.y - S(3)), U(col::faint, 0.6f));
                if (pct >= 0) fd->AddRectFilled(ImVec2(x0, fb1.y - S(5)), ImVec2(x0 + (x1 - x0) * pct / 100.0f, fb1.y - S(3)), U(col::amber));
            }
            if (fabPressed || (nav && padA && a.frontSel == 4)) {
                a.zoomTo = SCR_FABRICATOR; a.zoomStart = now; a.barSel = -1;   // (on the tab it was left on)
            }
        }
        // Shagg 1 Nov: the drop tip, under the buttons (and the folder button when it shows)
        {
            // 0.4.6: the empty screen's short line; the full list of what can be dropped is its tooltip
            const std::string tip = tr("Drag and drop your game, Title Update or DLC files here to install them.");
            const float ty = y + bh + S(14), tw = F_SMALL->CalcTextSizeA(FS(F_SMALL), FLT_MAX, 0, tip.c_str()).x;
            const float th = centred(F_SMALL, FS(F_SMALL), col::dim, tip, ty);
            hover_tip(ImVec2(cx - tw * 0.5f, ty), ImVec2(cx + tw * 0.5f, ty + th),
                      tr("Tip: drag and drop a disc image, Games on Demand copy, title update, DLC package or game folder onto this window to add it."));
        }
    }   // the carousel (nLib > 0)

    // 0.4.6 (Shagg 4 Nov): one toolbar, top right, right to left: EXIT, box art, ADD GAME, MUSIC - the launcher's own
    // actions together (EXIT was alone at the bottom left); the same keys / pad buttons as before
    float artW = 0;   // the whole toolbar's width (the update notice sits left of it)
    {
        const float bh = T(28), gap = S(10), y = S(22);
        float right = size.x - S(24);
        auto place = [&](float w) { right -= w; ImGui::SetCursorScreenPos(ImVec2(right, y)); const float x = right; right -= gap; return x; };
        // EXIT (asks first, like Esc / Start; to-do 21)
        {
            const std::string lbl = tr("EXIT");
            ImVec2 es(F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, lbl.c_str()).x + S(36), bh);
            place(es.x);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // the D-pad keeps turning the carousel
            const bool can = !a.run.proc && !a.modal.open && a.job.state.load() != 1;
            if ((th_button((lbl + "##frontexit").c_str(), es, can, F_BOLD, a.padConnected && a.frontSel == 13) ||
                 (nav && a.padConnected && a.frontSel == 13 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))) && can)
                ask_quit(a);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("%s", a.run.proc ? tr("Close the game first.") : tr("Close COGBox."));
            ImGui::PopItemFlag();
        }
        // Get box art (Y)
        {
            const char *lbl = "GET BOX ART";
            bool any = false;
            for (int i = 0; i < G_ALL; i++) any |= a.cover[i].tex != nullptr;
            ImVec2 bs(F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, tr(any ? "UPDATE ART" : lbl)).x + S(36), bh);
            place(bs.x);
            if (th_button(any ? "UPDATE ART" : lbl, bs, true, F_BOLD, a.padConnected && a.frontSel == 12) ||
                (nav && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) ||
                (nav && a.padConnected && a.frontSel == 12 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))) {
                art_download_start();
                set_message(a, "Getting the box art and backgrounds from the x360db archive on GitHub...", false);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))   // GitHub #499: the lang files' key (wrapped, no line breaks)
                hover_tip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                          tr("Downloads each game's Xbox Marketplace box art and background from the x360db archive on GitHub (the one Xenia "
                             "Manager uses) into the covers folder. To use your own picture (.png / .jpg, e.g. 600x900), drag it onto this "
                             "window while that game is in front."));
        }
        // Shagg 1 Nov: ADD GAME (Back / View) - the carousel has no boxes for games not added yet (same import as a drop)
        if (nLib > 0) {
            const bool busy = a.job.state.load() == 1;
            ImVec2 as(F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, tr("ADD GAME")).x + S(36), bh);
            (void)as; (void)busy;   // 0.4.6: no ADD GAME - drop files on the window
            // Shagg 1 Nov: music on / off (music.cpp) - when a game in the library has a copy to read it from
            if (music_any_source(a)) {
                const char *ml = music_on(a) ? "MUSIC: ON" : "MUSIC: OFF";
                ImVec2 ms(F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, tr(ml)).x + S(36), bh);
                place(ms.x);
                if (th_button(ml, ms, true, F_BOLD, a.padConnected && a.frontSel == 11) || (nav && ImGui::IsKeyPressed(ImGuiKey_GamepadR3, false)) ||
                    (nav && a.padConnected && a.frontSel == 11 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) ||
                    (!ImGui::GetIO().WantTextInput && !a.modal.open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
                     ImGui::IsKeyPressed(ImGuiKey_M, false)))
                    music_set_on(a, !music_on(a));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                    ImGui::SetTooltip("%s", tr("Plays the chosen game's own menu music, read from your copy, in the library and on its settings page. M switches it."));
            }
        }
        // 27 Nov (Shagg: "the discord/github icons so users can click them to take them directly to wherever they need
        // to go"): COGBox's Discord and its GitHub page, two square buttons at the end of the toolbar (mouse only - the
        // D-pad keeps turning the carousel; the About tab has the same links for a controller)
        if (F_ICON) {
            struct Link { const char *label, *url, *tip; };
            static const Link links[] = {
                #ifdef COGBOX_WIN32_SHIM   // COGBox-linux: the fork's page (its releases and Linux tickets; COGBox itself is linked from there)
                { ICON_GITHUB "##frontgithub", "https://github.com/deadlynch/COGBox-linux", "COGBox-linux on GitHub: releases, the source and the Linux tickets. Opens in your web browser." },
#else
                { ICON_GITHUB "##frontgithub", "https://github.com/Shagg88/COGBox", "COGBox on GitHub: releases, the source and the tickets. Opens in your web browser." },
#endif
                { ICON_DISCORD "##frontdiscord", "https://discord.gg/Y6qGbzBKQZ", "The COGBox Discord: people to play with, help and news. Opens in your web browser." } };
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            for (const Link &l : links) {
                place(bh);
                if (th_button(l.label, ImVec2(bh, bh), true, F_ICON)) shell_open(l.url);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tr(l.tip));
            }
            ImGui::PopItemFlag();
        }
        artW = size.x - S(24) - (right + gap);
    }
    // a newer COGBox (SourceForge / GitHub, update.cpp): a small notice beside the box art button; it opens this game's About tab, where Update is
    // (Shagg 21:57). COGBOX_SHOW_UPDATE=<version> shows it without a release (test switch, off for players).
    {
        std::string newer = update_newer();
        if (newer.empty() && getenv("COGBOX_SHOW_UPDATE")) newer = getenv("COGBOX_SHOW_UPDATE");
        if (!newer.empty() && a.st[a.front].ready != R_NO_PORT) {
            // 0.2.2 (Shagg): one click updates - downloads, unpacks and restarts COGBox by itself
            float prog = 0; std::string uerr;
            const int us_state = update_install_state(&prog, &uerr);
            static bool restarting = false;
            if (us_state == 3 && !restarting) {
                restarting = true;
                if (update_restart()) a.quit = true;
                else {   // 0.6.6 (review #23): say so instead of showing RESTARTING for ever; the update stays in place
                    set_message(a, "The update is installed, but the new COGBox couldn't be started (error " + std::to_string(GetLastError()) +
                                       ") - close COGBox and start it again.", true);
                }
            }
            char pct[16];
            snprintf(pct, sizeof pct, "%d%%", int(prog * 100.0f + 0.5f));
            std::string lbl = us_state == 1 ? tr("DOWNLOADING") + std::string(" ") + pct
                            : us_state == 2 ? tr("INSTALLING") + std::string("...")
                            : us_state == 3 ? tr("RESTARTING") + std::string("...")
                                            : tr("UPDATE TO") + std::string(" ") + newer;
            ImVec2 us(F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, lbl.c_str()).x + S(36), T(28));
            ImGui::SetCursorScreenPos(ImVec2(size.x - artW - S(24) - S(12) - us.x, S(22)));
            const bool idle = us_state != 1 && us_state != 2 && us_state != 3;
            const bool usel = a.padConnected && a.frontSel == 14;   // #445: reachable with the controller (top row)
            const bool padPress = nav && usel && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);   // nav: no popup, job or zoom (as the other top-row buttons)
            if ((th_button_red(lbl.c_str(), us, idle, F_BOLD, usel) || padPress) && idle) {
                if (a.run.proc) set_message(a, "Close the game first, then update.", true);
                else { update_install_start(newer); set_message(a, "Updating COGBox - it restarts by itself when done.", false); }
            }
            if (us_state == -1 && !uerr.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", (tr("The update failed:") + std::string(" ") + tr(uerr)).c_str());
            else if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("%s", (std::string("COGBox ") + newer + " " + tr("is out. Click to download and install it; COGBox restarts by itself.")).c_str());
        }
    }
    // L-4: COGBox or a game's files inside a cloud-synced folder (OneDrive, Dropbox, Google Drive, iCloud) - a short
    // amber line, bottom left, with the advice as its tooltip. Checked every few seconds (a copy can be added any time).
    {
        static double checkedAt = -100;
        static bool cloud = false;
        if (now - checkedAt > 5) {
            checkedAt = now;
            auto lower = [](std::string x) { for (char &c : x) c = (char)tolower((unsigned char)c); return x; };
            std::vector<std::string> roots;   // the cloud folders this PC names, then the usual folder names
            for (const char *v : { "OneDrive", "OneDriveConsumer", "OneDriveCommercial" })
                if (const char *e = getenv(v)) if (*e) roots.push_back(lower(e));
            auto in_cloud = [&](const std::string &path) {
                if (path.empty()) return false;
                const std::string l = lower(path) + "\\";
                for (const std::string &r : roots) if (l.rfind(r + "\\", 0) == 0) return true;
                for (const char *m : { "\\onedrive\\", "\\onedrive - ", "\\dropbox\\", "\\google drive\\", "\\my drive\\",
                                       "\\icloud drive\\", "\\iclouddrive\\" })
                    if (l.find(m) != std::string::npos) return true;
                return false;
            };
            cloud = in_cloud(exe_dir());
            for (int g = 0; g < G_ALL && !cloud; g++) cloud = in_cloud(a.st[g].dataDir) || in_cloud(a.st[g].updateDir);
        }
        if (cloud) {
            const std::string t = tr("In a cloud folder");
            const ImVec2 ts = F_BODY->CalcTextSizeA(FS(F_BODY), FLT_MAX, 0, t.c_str());
            const ImVec2 p0(S(24), size.y - S(64) - ts.y);
            ImGui::GetWindowDrawList()->AddText(F_BODY, FS(F_BODY), p0, U(col::amber), t.c_str());
            hover_tip(p0, ImVec2(p0.x + ts.x, p0.y + ts.y),
                      tr("Install COGBox outside cloud-synced folders such as OneDrive, Dropbox or Google Drive - syncing can lock, move or partly update files while they are in use."));
        }
    }
    // Title updates required (0.4.0): once per session per game, when the carousel stops on a game that has no title
    // update yet (replaces 0.2.0's Judgment / Gears 1 "needed" and Gears 2 / 3 "recommended" notices)
    {
        bool *told = a.tuTold;   // 0.4.6: shared with the import notice (install.cpp), so it is said once
        for (int g = 0; g < G_COUNT; g++) {
            const GameState &st = a.st[g];
            if (told[g] || st.ready != R_NEED_UPDATE || a.front != g || a.carPos != (float)library_slot(a, g) || a.modal.open || a.zoomTo != SCR_FRONT) continue;
            told[g] = true;
            char tid[16];
            snprintf(tid, sizeof tid, "%08X", (unsigned)game_def(g).titleId);
            (void)tid;
            ask(a, "info", g, "Title update needed",   // 0.4.6 (Shagg 4 Nov): short - the steps are in the README
                std::string(game_def(g).updateName) + " " + tr("is required for the smoothest experience. See the README for details."), { "OK" });
        }
    }
    // the hint line - 0.4.6 (Shagg 4 Nov): a short legend with button / key pictures for the device in use (Xbox
    // colours, PlayStation shapes, key caps), only the main actions (no "press", no install text). GitHub #464: the
    // pictures follow the game's Button prompt style (App::padGlyphs): Switch letters by place, Steam Deck's dark buttons
    {
        struct Item { int kind; const char *key; std::string label; };   // kind 0 = pad button, 1 = keyboard key
        std::vector<Item> it;
        const bool pad = a.padConnected && a.lastPad;
        if (pad) {
            it.push_back({ 0, "D-pad", tr("choose") });
            it.push_back({ 0, "A", tr("play") });
            it.push_back({ 0, "X", tr("settings") });
            it.push_back({ 0, "Y", tr("box art") });
            if (music_any_source(a)) it.push_back({ 0, "RS", tr("music") });
            it.push_back({ 0, "LT+RT", tr("fullscreen") });   // drawn with the pad's own names (L2+R2 on PlayStation)
            it.push_back({ 0, "Start", tr("quit") });
        } else {
            it.push_back({ 1, "< >", tr("choose") });
            it.push_back({ 1, "Enter", tr("play") });
            it.push_back({ 1, "F11", tr("fullscreen") });
            it.push_back({ 1, "Esc", tr("quit") });
        }
        float fs = FS(F_SMALL);
        const float gap = S(22), pad_x = S(6);
        auto key_text = [&](const Item &x) -> std::string {
            if (x.kind != 0) return x.key;
            if (!strcmp(x.key, "LT+RT")) return std::string(pad_name(a, "LT")) + "+" + pad_name(a, "RT");
            return pad_name(a, x.key);
        };
        float ih = fs * 1.35f;
        auto icon_w = [&](const Item &x) {
            const std::string n = key_text(x);
            const bool face = x.kind == 0 && (!strcmp(x.key, "A") || !strcmp(x.key, "B") || !strcmp(x.key, "X") || !strcmp(x.key, "Y"));
            return face ? ih : F_BOLD->CalcTextSizeA(fs, FLT_MAX, 0, n.c_str()).x + pad_x * 2;
        };
        auto measure = [&] {
            float t = 0;
            for (const Item &x : it) t += icon_w(x) + S(6) + F_SMALL->CalcTextSizeA(fs, FLT_MAX, 0, x.label.c_str()).x + gap;
            return t - gap;
        };
        float total = measure();
        // review 0.4.6: a narrow window / long language - a smaller legend that fits instead of running off the edges
        if (total > size.x - S(32)) {
            fs *= std::max(0.6f, (size.x - S(32)) / total);
            ih = fs * 1.35f;
            total = measure();
        }
        float x0 = std::max(S(16), (size.x - total) * 0.5f);
        const float y0 = size.y - ih - S(10);
        for (const Item &x : it) {
            const float w = icon_w(x);
            const ImVec2 c(x0 + w * 0.5f, y0 + ih * 0.5f);
            const bool face = x.kind == 0 && (!strcmp(x.key, "A") || !strcmp(x.key, "B") || !strcmp(x.key, "X") || !strcmp(x.key, "Y"));
            if (face) {
                const float r = ih * 0.5f;
                if (a.padGlyphs == gs::PadGlyphs::Switch || a.padGlyphs == gs::PadGlyphs::SteamDeck) {
                    // GitHub #464: the letter on the button in that place (Switch: B at the bottom, A on the right) -
                    // Switch a light button with a dark letter, Steam Deck a dark button with a light letter
                    const bool sw = a.padGlyphs == gs::PadGlyphs::Switch;
                    dl->AddCircleFilled(c, r, sw ? IM_COL32(225, 225, 230, 255) : IM_COL32(40, 40, 46, 255), 24);
                    if (!sw) dl->AddCircle(c, r - S(0.5f), IM_COL32(110, 110, 118, 255), 24, S(1));
                    const char *l = pad_name(a, x.key);
                    const ImVec2 ts = F_BOLD->CalcTextSizeA(fs, FLT_MAX, 0, l);
                    dl->AddText(F_BOLD, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), sw ? IM_COL32(40, 40, 46, 255) : IM_COL32(235, 235, 235, 255), l);
                } else if (a.padGlyphs == gs::PadGlyphs::Xbox) {   // Xbox: the coloured face button with its letter
                    const ImU32 fill = !strcmp(x.key, "A") ? IM_COL32(80, 170, 60, 255) : !strcmp(x.key, "B") ? IM_COL32(200, 50, 50, 255)
                                     : !strcmp(x.key, "X") ? IM_COL32(40, 110, 200, 255) : IM_COL32(220, 180, 40, 255);
                    dl->AddCircleFilled(c, r, fill, 24);
                    const ImVec2 ts = F_BOLD->CalcTextSizeA(fs, FLT_MAX, 0, x.key);
                    dl->AddText(F_BOLD, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(255, 255, 255, 255), x.key);
                } else {          // PlayStation: the shape on a dark button
                    dl->AddCircleFilled(c, r, IM_COL32(40, 40, 46, 255), 24);
                    const float q = r * 0.48f;
                    if (!strcmp(x.key, "A")) {   // cross
                        const ImU32 k = IM_COL32(120, 160, 230, 255);
                        dl->AddLine(ImVec2(c.x - q, c.y - q), ImVec2(c.x + q, c.y + q), k, S(2));
                        dl->AddLine(ImVec2(c.x - q, c.y + q), ImVec2(c.x + q, c.y - q), k, S(2));
                    } else if (!strcmp(x.key, "B")) dl->AddCircle(c, q, IM_COL32(230, 90, 100, 255), 20, S(2));
                    else if (!strcmp(x.key, "X")) dl->AddRect(ImVec2(c.x - q, c.y - q), ImVec2(c.x + q, c.y + q), IM_COL32(220, 120, 200, 255), 0, 0, S(2));
                    else dl->AddTriangle(ImVec2(c.x, c.y - q), ImVec2(c.x + q, c.y + q * 0.8f), ImVec2(c.x - q, c.y + q * 0.8f), IM_COL32(60, 200, 170, 255), S(2));
                }
            } else {   // a key cap / shoulder, trigger, stick or menu button: its name in a rounded box
                const std::string ns = key_text(x);
                const char *n = ns.c_str();
                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + ih), IM_COL32(48, 48, 54, 255), S(4));
                dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + ih), IM_COL32(110, 110, 118, 255), S(4), 0, S(1));
                const ImVec2 ts = F_BOLD->CalcTextSizeA(fs, FLT_MAX, 0, n);
                dl->AddText(F_BOLD, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(235, 235, 235, 255), n);
            }
            x0 += w + S(6);
            const ImVec2 ls = F_SMALL->CalcTextSizeA(fs, FLT_MAX, 0, x.label.c_str());
            dl->AddText(F_SMALL, fs, ImVec2(x0, y0 + (ih - ls.y) * 0.5f), U(col::dim), x.label.c_str());
            x0 += ls.x + gap;
        }
    }
    {   // job 529 (Shagg 21:17): the maker's mark, bottom right, just above the hint line
        const char *mark = tr("Made by Shagg");   // GitHub #499
        ImVec2 ms = F_BOLD->CalcTextSizeA(FS(F_BOLD), FLT_MAX, 0, mark);
        ImVec2 mp(size.x - ms.x - S(24), size.y - FS(F_SMALL) * 1.35f - ms.y - S(20));   // review 0.4.6: above the legend's button pictures
        ImDrawList *wl = ImGui::GetWindowDrawList();
        wl->AddText(F_BOLD, FS(F_BOLD), ImVec2(mp.x + S(1), mp.y + S(1)), U(col::shadow, 0.8f), mark);
        wl->AddText(F_BOLD, FS(F_BOLD), mp, U(col::dim, 0.85f), mark);
        // 0.2.2 (Shagg): the version, just above the mark
        const char *ver = "v" COGBOX_VERSION;
        ImVec2 vs = F_SMALL->CalcTextSizeA(FS(F_SMALL), FLT_MAX, 0, ver);
        ImVec2 vp(size.x - vs.x - S(24), mp.y - vs.y - S(2));
        wl->AddText(F_SMALL, FS(F_SMALL), ImVec2(vp.x + S(1), vp.y + S(1)), U(col::shadow, 0.8f), ver);
        wl->AddText(F_SMALL, FS(F_SMALL), vp, U(col::faint, 0.9f), ver);
    }
}

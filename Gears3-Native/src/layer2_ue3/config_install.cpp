// Layer 2 (Unreal Engine 3): --ue3_ini_edits - engine settings changed through the game's own config bundle
// (ue3/config_bundle.h, notes/64). For each <game data>\<--ue3_ini_bundle_dir>\Coalesced_*.bin: read, edit, write to
// <user data>\ini-edits\, and show the game a view of the bundle folder in which those files are the edited copies.
//
// How the redirect works (job 256): the file system opens a file by resolving its *folder* through the symbolic links
// and then looking the name up among that folder's entries (VirtualFileSystem::OpenFile), so a link on a file's own
// path is never consulted - job 255's edits were written but never read. Instead the folder itself is linked to an
// overlay device: the same folder listing as the game's (every other file still the game's own, opened read-only from
// where it is), except that the edited bundles' entries point at our copies. The game's files are never written.
// Gears 3 (job 050, from Gears 2's 3af5654): the disc's table of contents (<bundle dir>\..\*TOC*.txt) lists each file's
// size and MD5, so the edited bundles' lines there are rewritten too and the overlay covers the parent folder (the TOC
// files and the bundle folder below it). Gears 3 also has Gears 2's start-up SHA-1 table (job 050: 9 entries updated;
// an earlier search of an incomplete image copy missed it), so both are updated.
// --ue3_package_patches (notes/25): patched script packages go through the same overlay (ue3/package_patch.h).
// Our code (MIT).
#include <chrono>
#include <thread>
#include <ue3/config_bundle.h>
#include <ue3/mod_extras.h>
#include <ue3/package_patch.h>
#include <ue3/main_menu_exit.h>
#include <ue3/playlist_names.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/devices/host_path_entry.h>
#include <rex/filesystem/vfs.h>
#include <rex/string/utf8.h>
#include <rex/logging/macros.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <sstream>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

// GitHub #153: Gears 2's package export reader (ue3/package_exports.h, PR #156), built from GN_LAYER0_HOME with that
// game's include folder (CMakeLists.txt), declared here so this game's own ue3/ headers are not shadowed.
namespace ue3 {
bool ReadPackageExportPaths(const std::filesystem::path& file, std::set<std::string>* out);
uint64_t WholeCompressedSize(const std::filesystem::path& file);  // 0.6.5 (#367): Gears 2's package_exports.cpp
}  // namespace ue3

REXCVAR_DEFINE_STRING(ue3_ini_edits, "", "Gears3",
                      "Engine config edits, 'file|section|key=value' or 'file|section|key*=factor', ';'-separated, e.g. "
                      "'Xe-GearEngine.ini|SystemSettings|MotionBlur=False' (ue3/config_bundle.h)");
REXCVAR_DEFINE_BOOL(gow3_horde_bots, false, "Gears3",
                    "GitHub #89 (from francoissubke-blip's tip): Back / View shows the scoreboard and, in a Horde game this "
                    "PC hosts, fills the team to five with bots (the game's Friends exec); they respawn every wave. "
                    "Nothing in Versus, the lobbies or on a client");
REXCVAR_DEFINE_STRING(ue3_mods, "", "Gears3",
                      "Mods (0.2.0): host folders, ';'-separated in load order (a later one wins), each laid out like the game "
                      "data folder; their files replace or add to the game's, read-only, through a folder overlay");
// GitHub #87: the spoken language apart from the text. UE3 loads voices (and other localised assets) from
// <package>_LOC_<LANG>.xxx in the game's language; with --ue3_voice_language=INT (or FRA, ESM, ...) every
// *_LOC_<other>.xxx that has a <voice language> twin in the same folder is served as that twin through the mods'
// folder overlay - which also gives its table-of-contents line the twin's size and MD5 and fixes the start-up hash
// table. Menus and Coalesced text stay in the game's language; subtitles stored in the packages may follow the voices.
REXCVAR_DEFINE_STRING(ue3_voice_language, "", "Gears3",
                      "GitHub #87: the voices' language as the packages name it (INT, FRA, DEU, ITA, ESN, ESM, ...); "
                      "empty = the game's language");
// Linux port: folders written with Windows separators ("GearGame\\CookedXbox360"); on the host file system they
// must be '/' (guest-side comparisons keep the backslashes).
static std::string HostRel(std::string s) {
#ifndef _WIN32
  for (char& c : s) if (c == '\\') c = '/';
#endif
  return s;
}
REXCVAR_DEFINE_STRING(ue3_ini_bundle_dir, "GearGame\\CookedXbox360", "Gears3",
                      "Folder of the Coalesced_*.bin config bundles, relative to the game data root");
REXCVAR_DEFINE_STRING(ue3_package_patches, "", "Gears3",
                      "Script package byte patches, '<file>@<offset>:<old hex>><new hex>', ';'-separated (set by the "
                      "game's own switches; ue3/package_patch.h)");
REXCVAR_DEFINE_BOOL(gow_main_menu_exit, true, "ui", "Add Exit Game to the main menu; restart");
REXCVAR_DEFINE_BOOL(gow3_playlist_names, true, "ui",
                    "Name the Forces of Nature Guardian playlist, which no shipped text names (ue3/playlist_names.h); restart");

namespace {
// Review A (R1): the 25 Nov fix for "the game stopped at start when the update folder went away mid-scan" covered one
// loop. A range-for over fs::directory_iterator throws from its increment, and directory_entry::is_regular_file() /
// is_directory() without an error code throw when an entry's status cannot be read (a junction or cloud placeholder
// whose target is gone, a network or USB folder that drops). Every scan here now reads the folder with error codes:
// what could be read is returned, an unreadable entry counts as neither a file nor a folder.
static std::vector<std::filesystem::directory_entry> ReadFolder(const std::filesystem::path& dir) {
  std::vector<std::filesystem::directory_entry> entries;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(*it);
  return entries;
}
static bool IsFileEntry(const std::filesystem::directory_entry& e) {
  std::error_code ec;
  return e.is_regular_file(ec) && !ec;
}
static bool IsFolderEntry(const std::filesystem::directory_entry& e) {
  std::error_code ec;
  return e.is_directory(ec) && !ec;
}

// 0.7.0 (28 Nov reviews): every file this writes for the game's view is written whole - to <name>.new, closed and
// checked, then renamed over the old one; a failed write or close removes the .new and leaves the old file as it was.
static bool WriteWholeFile(const std::filesystem::path& path, const void* data, size_t size) {
  std::filesystem::path staging = path;
  staging += ".new";
  {
    std::ofstream w(staging, std::ios::binary | std::ios::trunc);
    w.write(static_cast<const char*>(data), std::streamsize(size));
    w.close();
    if (!w) {
      std::error_code ignored;
      std::filesystem::remove(staging, ignored);
      return false;
    }
  }
  // 0.7.0 (review A R6): an antivirus scanner can hold the fresh file for a moment - a few more tries (~1 s in all)
  // before this start goes without the edited ini
  std::error_code ec;
  for (int tries = 0; tries < 10; ++tries) {
    ec.clear();
    std::filesystem::rename(staging, path, ec);
    if (!ec) break;
    // review C: only a file held by someone else is worth waiting for (Windows: 5 access denied, 32 sharing violation)
    if (!(ec.value() == 5 || ec.value() == 32 || ec == std::errc::permission_denied ||
          ec == std::errc::device_or_resource_busy)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (ec) {
    std::error_code ignored;
    std::filesystem::remove(staging, ignored);
    return false;
  }
  return true;
}
constexpr const char* kGameDevice = "\\Device\\Harddisk0\\Partition1";
constexpr const char* kOverlayDevice = "\\Device\\Ue3IniOverlay";

using ue3::AsciiLower;

// A folder entry whose children we fill ourselves (Entry's child list is only reachable from an entry class).
class OverlayFolder : public rex::filesystem::HostPathEntry {
 public:
  OverlayFolder(rex::filesystem::Device* device, rex::filesystem::Entry* parent, std::string_view path,
                const std::filesystem::path& host_path)
      : HostPathEntry(device, parent, path, host_path) {
    attributes_ = rex::filesystem::kFileAttributeDirectory;
  }
  void SetTimes(const rex::filesystem::FileInfo& info) {
    create_timestamp_ = info.create_timestamp;
    access_timestamp_ = info.access_timestamp;
    write_timestamp_ = info.write_timestamp;
  }
  void Add(rex::filesystem::Entry* child) { children_.push_back(std::unique_ptr<rex::filesystem::Entry>(child)); }
};

// Read-only view of `game_dir` in which the files named in `replaced` (lower-case paths relative to `game_dir`, '/'
// separated) come from the same relative path in `edit_dir`. A
// HostPathDevice so that its file entries open the way the game's own do (HostPathEntry::Open expects one).
class OverlayDevice : public rex::filesystem::HostPathDevice {
 public:
  OverlayDevice(std::string_view mount, std::filesystem::path game_dir, std::filesystem::path edit_dir,
                std::set<std::string> replaced)
      : HostPathDevice(mount, game_dir, true),
        game_dir_(std::move(game_dir)),
        edit_dir_(std::move(edit_dir)),
        replaced_(std::move(replaced)) {}
  bool Initialize() override {
    std::error_code ec;
    if (!std::filesystem::is_directory(game_dir_, ec)) return false;
    root_ = std::make_unique<OverlayFolder>(this, nullptr, "", game_dir_);
    Fill(root_.get(), game_dir_, std::string());
    return true;
  }
  rex::filesystem::Entry* ResolvePath(const std::string_view path) override { return root_->ResolvePath(path); }
  void Dump(rex::string::StringBuffer* out) override { root_->Dump(out, 0); }
  uint32_t replaced_count() const { return replaced_hits_; }

 private:
  void Fill(OverlayFolder* folder, const std::filesystem::path& dir, const std::string& rel) {
    for (const rex::filesystem::FileInfo& info : rex::filesystem::ListFiles(dir)) {
      const std::filesystem::path game_path = dir / info.name;
      if (info.type == rex::filesystem::FileInfo::Type::kDirectory) {
        auto* sub = new OverlayFolder(this, folder,
                                      rex::string::utf8_join_guest_paths(folder->path(), rex::path_to_utf8(info.name)),
                                      game_path);
        sub->SetTimes(info);
        folder->Add(sub);
        Fill(sub, game_path, rel + rex::path_to_utf8(info.name) + "/");
        continue;
      }
      rex::filesystem::FileInfo use = info;
      std::filesystem::path host = game_path;
      const std::string rel_name = rel + rex::path_to_utf8(info.name);
      if (replaced_.count(AsciiLower(rel_name))) {
        rex::filesystem::FileInfo edited;
        const std::filesystem::path edited_path = edit_dir_ / std::filesystem::path(rel_name);
        if (rex::filesystem::GetInfo(edited_path, &edited)) {
          use.total_size = edited.total_size;
          use.write_timestamp = edited.write_timestamp;
          host = edited_path;
          ++replaced_hits_;
        }
      }
      folder->Add(rex::filesystem::HostPathEntry::Create(this, folder, host, use));
    }
  }
  std::filesystem::path game_dir_, edit_dir_;
  std::set<std::string> replaced_;
  std::unique_ptr<OverlayFolder> root_;
  uint32_t replaced_hits_ = 0;
};
// GitHub #116: the image's address range is not all readable (a 0x83xxxxxx page of the TU6 image faulted on one PC,
// 0xC0000005 at start-up right after the first bundle was edited). Only the pages the guest heap has readable are
// scanned, run by run, and a fault in a run is caught and that run skipped instead of taking the game down.
void ScanRunInto(const uint8_t* data, size_t size, const std::string* name, const ue3::Sha1Digest* hash,
                 std::vector<size_t>* out) {
  *out = ue3::FindFileHash(data, size, *name, *hash);
}
bool ScanRunGuarded(const uint8_t* data, size_t size, const std::string* name, const ue3::Sha1Digest* hash,
                    std::vector<size_t>* out) {
#if defined(_MSC_VER)
  __try {
    ScanRunInto(data, size, name, hash, out);
    return true;
  } __except (1) {
    return false;
  }
#else
  ScanRunInto(data, size, name, hash, out);
  return true;
#endif
}
std::vector<size_t> FindFileHashReadable(rex::Runtime* runtime, uint32_t base, uint32_t size, const std::string& name,
                                         const ue3::Sha1Digest& hash) {
  std::vector<size_t> found;
  const uint8_t* image = runtime->virtual_membase() + base;
  rex::memory::BaseHeap* heap = runtime->memory()->LookupHeap(base);
  const uint32_t page = heap ? heap->page_size() : 0;
  if (!heap || page == 0) return found;
  auto readable = [&](uint32_t a) {
    uint32_t p = 0;
    return heap->QueryProtect(a, &p) && (p & rex::memory::kMemoryProtectRead) != 0;
  };
  uint32_t off = 0, skipped = 0;
  while (off < size) {
    if (!readable(base + off)) { off += page; ++skipped; continue; }
    uint32_t end = off;
    while (end < size && readable(base + end)) end += page;
    end = std::min(end, size);
    std::vector<size_t> run;
    if (ScanRunGuarded(image + off, end - off, &name, &hash, &run)) {
      for (size_t r : run) found.push_back(off + r);
    } else {
      REXLOG_WARN("ue3 hash table: a fault reading image {:08X}-{:08X}; that part is skipped", base + off, base + end);
    }
    off = end;
  }
  static bool logged = false;
  if (skipped && !logged) {
    logged = true;
    REXLOG_INFO("ue3 hash table: {} unreadable page(s) of the image skipped (GitHub #116)", skipped);
  }
  return found;
}
// The game image's start-up file hash table (ue3/config_bundle.h): give each edited bundle its new hash, so the
// game's own check passes instead of showing the dirty-disc error (job 257). Image at 0x82000000, size from its PE
// header (as XenosDumpImageIfRequested). The table sits in read-only data: its page is made writable for the write
// and protected again after.
int UpdateHashTable(rex::Runtime* runtime, const std::string& name, const ue3::Sha1Digest& old_hash,
                    const ue3::Sha1Digest& new_hash) {
  constexpr uint32_t kBase = 0x82000000u;
  const uint8_t* image = runtime->virtual_membase() + kBase;
  uint32_t size = 0, pe = 0;
  if (image[0] != 'M' || image[1] != 'Z') return -1;
  std::memcpy(&pe, image + 0x3C, 4);
  if (pe == 0 || pe >= 0x1000 || std::memcmp(image + pe, "PE\0\0", 4) != 0) return -1;
  std::memcpy(&size, image + pe + 24 + 56, 4);
  if (size == 0 || size > 0x08000000u) return -1;
  int changed = 0;
  for (size_t off : FindFileHashReadable(runtime, kBase, size, AsciiLower(name), old_hash)) {
    const uint32_t addr = kBase + uint32_t(off);
    rex::memory::BaseHeap* heap = runtime->memory()->LookupHeap(addr);
    if (!heap) continue;
    const uint32_t page = heap->page_size();
    const uint32_t first = addr & ~(page - 1), last = (addr + 19) & ~(page - 1);
    const uint32_t span = last - first + page;
    uint32_t old_protect = 0;
    heap->QueryProtect(first, &old_protect);
    if (!heap->Protect(first, span, rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite)) continue;
    std::memcpy(runtime->memory()->TranslateVirtual<uint8_t*>(addr), new_hash.data(), new_hash.size());
    if (old_protect) heap->Protect(first, span, old_protect);
    ++changed;
  }
  return changed;
}
// Reads `name` from `dir` (exact name first, then a case-insensitive match among the folder's files).
bool ReadFileCi(const std::filesystem::path& dir, const std::string& name, std::string* found, std::vector<uint8_t>* out) {
  namespace fs = std::filesystem;
  std::error_code ec;
  std::string real;
  // #420: the name as the folder spells it (Windows finds "engine.xxx" too, but the overlay's lookup is by exact name).
  for (const auto& e : ReadFolder(dir))
    if (IsFileEntry(e) && AsciiLower(e.path().filename().string()) == AsciiLower(name)) real = e.path().filename().string();
  if (real.empty()) return false;
  std::ifstream in(dir / real, std::ios::binary);
  out->assign(std::istreambuf_iterator<char>(in), {});
  *found = real;
  return bool(in) || in.eof();
}

struct TocChange {
  std::string name;
  uint64_t size;
  std::string md5;
  int64_t uncompressed_size;  // -1: keep the line's own
  ue3::Sha1Digest old_sha1{}, new_sha1{};  // for the start-up hash table (patched packages)
};
std::string DigestHex(const ue3::Sha1Digest& d) {
  std::string s;
  for (uint8_t b : d) s += std::format("{:02x}", b);
  return s;
}
bool ParseDigest(const std::string& hex, ue3::Sha1Digest* d) {
  if (hex.size() != 40) return false;
  for (size_t i = 0; i < 20; ++i) (*d)[i] = uint8_t(std::strtoul(hex.substr(2 * i, 2).c_str(), nullptr, 16));
  return true;
}

// One patched package (ue3/package_patch.h) into `out_dir`. A cache note beside it (<name>.patch.txt: source size and
// time, the patch list, the result's size and MD5) lets later starts skip the decompress + MD5 of a large package.
bool MakePatchedPackage(const std::filesystem::path& src_dir, const std::filesystem::path& out_dir, const std::string& file,
                        const std::vector<ue3::PackagePatch>& patches, const std::string& spec, std::string* real_name,
                        TocChange* toc) {
  namespace fs = std::filesystem;
  std::error_code ec;
  std::vector<uint8_t> bytes;
  if (!ReadFileCi(src_dir, file, real_name, &bytes)) {
    REXLOG_WARN("ue3_package_patches: {} not found in {}", file, src_dir.string());
    return false;
  }
  const fs::path src = src_dir / *real_name, out = out_dir / *real_name, note = out_dir / (*real_name + ".patch.txt");
  const auto src_time = fs::last_write_time(src, ec).time_since_epoch().count();
  const std::string key = std::format("{} {} {}", bytes.size(), src_time, spec);
  {  // cache
    std::ifstream in(note);
    std::string k, md5, sha_old, sha_new;
    uint64_t size = 0;
    int64_t usize = -1;
    if (std::getline(in, k) && k == key && in >> size >> usize >> md5 >> sha_old >> sha_new &&
        fs::file_size(out, ec) == size && !ec) {
      *toc = {*real_name, size, md5, usize};
      ParseDigest(sha_old, &toc->old_sha1);
      ParseDigest(sha_new, &toc->new_sha1);
      REXLOG_INFO("ue3_package_patches: {}: patched copy from an earlier start ({} bytes)", *real_name, size);
      return true;
    }
  }
  const ue3::Sha1Digest old_sha1 = ue3::Sha1(bytes.data(), bytes.size());
  const bool compressed = ue3::IsFullyCompressed(bytes);
  if (compressed) {
    std::vector<uint8_t> plain;
    std::string err;
    if (!ue3::DecompressFully(bytes, plain, &err)) {
      REXLOG_WARN("ue3_package_patches: {}: can't decompress ({}) - left as it is", *real_name, err);
      return false;
    }
    bytes = std::move(plain);
  }
  std::vector<std::string> log;
  const int applied = ue3::ApplyPackagePatches(bytes, *real_name, patches, &log);
  for (const std::string& l : log) REXLOG_INFO("ue3_package_patches: {}", l);
  if (applied <= 0) {
    if (applied < 0) REXLOG_WARN("ue3_package_patches: {} left as it is", *real_name);
    return false;
  }
  fs::create_directories(out_dir, ec);
  if (!WriteWholeFile(out, bytes.data(), bytes.size())) {
    REXLOG_WARN("ue3_package_patches: could not write {}", out.string());
    return false;
  }
  *toc = {*real_name, bytes.size(), ue3::Md5Hex(bytes.data(), bytes.size()), compressed ? 0 : -1};
  toc->old_sha1 = old_sha1;
  toc->new_sha1 = ue3::Sha1(bytes.data(), bytes.size());
  // 0.7.0 (whole-project review N9): the note is written whole too (.new + rename, as the package beside it), so a
  // torn note can never pair this package with another's sizes
  std::ostringstream nt;
  nt << key << "\n" << toc->size << " " << toc->uncompressed_size << " " << toc->md5 << " " << DigestHex(toc->old_sha1)
     << " " << DigestHex(toc->new_sha1) << "\n";
  const std::string note_text = nt.str();
  if (!WriteWholeFile(note, note_text.data(), note_text.size()))
    REXLOG_WARN("ue3_package_patches: could not write {} (the patch is made again next start)", note.string());
  REXLOG_INFO("ue3_package_patches: {}: {} patch(es){}, {} bytes", *real_name, applied,
              compressed ? " (decompressed, stored plain)" : "", bytes.size());
  return true;
}

// ---- 0.2.0: mods ------------------------------------------------------------------------------------------------
// --ue3_mods: each mod folder mirrors the game data folder (e.g. <mod>\GearGame\CookedXenon\SomePackage.xxx). Every file
// in it replaces the game's file of the same path, or is added beside the game's; a later mod wins. Nothing is written
// into the game's folder: each top-level game folder a mod touches (e.g. GearGame) is shown to the game through an
// overlay device (the same mechanism as the config edits above, but replacing at any depth). Programs (.xex, .xexp,
// .dll, .exe) are never taken from a mod. Each replaced or added file also gets its line in the game's table of
// contents (<top folder>\*TOC*.txt: size, uncompressed size, path, MD5 - Gears 2: also a sector) - a copy, in <user data>\mod-overlay.

// MD5 (RFC 1321), for the table of contents.
std::string Md5Hex(const std::filesystem::path& file) {
  static const uint32_t K[64] = {
      0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8,
      0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
      0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87,
      0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
      0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039,
      0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
      0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
      0xeb86d391};
  static const uint32_t R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                                 14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  auto block = [&](const uint8_t* p) {
    uint32_t w[16];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) | uint32_t(p[i * 4 + 1]) << 8 | uint32_t(p[i * 4 + 2]) << 16 | uint32_t(p[i * 4 + 3]) << 24;
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; ++i) {
      uint32_t f, g;
      if (i < 16) f = (b & c) | (~b & d), g = i;
      else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
      else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) % 16;
      else f = c ^ (b | ~d), g = (7 * i) % 16;
      const uint32_t t = d;
      d = c;
      c = b;
      const uint32_t x = a + f + K[i] + w[g];
      b = b + ((x << R[i]) | (x >> (32 - R[i])));
      a = t;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d;
  };
  std::ifstream in(file, std::ios::binary);
  std::vector<uint8_t> buf(1 << 20);
  uint64_t total = 0;
  size_t carry = 0;
  while (in) {
    in.read(reinterpret_cast<char*>(buf.data() + carry), std::streamsize(buf.size() - carry));
    const size_t n = carry + size_t(in.gcount());
    total += uint64_t(in.gcount());
    size_t off = 0;
    for (; off + 64 <= n; off += 64) block(buf.data() + off);
    carry = n - off;
    std::memmove(buf.data(), buf.data() + off, carry);
    if (in.gcount() == 0) break;
  }
  uint8_t tail[128] = {};
  std::memcpy(tail, buf.data(), carry);
  tail[carry] = 0x80;
  const size_t len = carry < 56 ? 64 : 128;
  const uint64_t bits = total * 8;
  for (int i = 0; i < 8; ++i) tail[len - 8 + i] = uint8_t(bits >> (8 * i));
  block(tail);
  if (len == 128) block(tail + 64);
  static const char* hx = "0123456789abcdef";
  std::string out;
  for (uint32_t v : h)
    for (int i = 0; i < 4; ++i) out += hx[(v >> (8 * i) >> 4) & 15], out += hx[(v >> (8 * i)) & 15];
  return out;
}

std::string ModLower(std::string s) {
  for (char& c : s) c = char(std::tolower(uint8_t(c)));
  return s;
}

std::string RelKey(std::string rel) {
  for (char& c : rel) c = c == '/' ? '\\' : char(std::tolower(uint8_t(c)));
  return rel;
}

// A read-only view of one top-level game folder in which `files` (lower-case path relative to that folder ->
// host file) replace or add to the game's files, at any depth; `dirs` (same keys) are folders that only a mod has.
class ModOverlayDevice : public rex::filesystem::HostPathDevice {
 public:
  ModOverlayDevice(std::string_view mount, std::filesystem::path game_dir, std::map<std::string, std::filesystem::path> files,
                   std::map<std::string, std::filesystem::path> dirs)
      : HostPathDevice(mount, game_dir, true), game_dir_(std::move(game_dir)), files_(std::move(files)), dirs_(std::move(dirs)) {}
  bool Initialize() override {
    std::error_code ec;
    if (!std::filesystem::is_directory(game_dir_, ec)) return false;
    root_ = std::make_unique<OverlayFolder>(this, nullptr, "", game_dir_);
    Fill(root_.get(), game_dir_, "");
    return true;
  }
  rex::filesystem::Entry* ResolvePath(const std::string_view path) override { return root_->ResolvePath(path); }
  void Dump(rex::string::StringBuffer* out) override { root_->Dump(out, 0); }
  uint32_t replaced() const { return replaced_; }
  uint32_t added() const { return added_; }

 private:
  static std::string Join(const std::string& rel, const std::string& name) { return rel.empty() ? name : rel + "\\" + name; }
  void Fill(OverlayFolder* folder, const std::filesystem::path& dir, const std::string& rel) {
    std::set<std::string> seen;
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec))
      for (const rex::filesystem::FileInfo& info : rex::filesystem::ListFiles(dir)) {
        const std::string name = rex::path_to_utf8(info.name);
        const std::string key = Join(rel, ModLower(name));
        seen.insert(ModLower(name));
        if (info.type == rex::filesystem::FileInfo::Type::kDirectory) {
          auto* sub = new OverlayFolder(this, folder, rex::string::utf8_join_guest_paths(folder->path(), name), dir / info.name);
          sub->SetTimes(info);
          folder->Add(sub);
          Fill(sub, dir / info.name, key);
          continue;
        }
        rex::filesystem::FileInfo use = info;
        std::filesystem::path host = dir / info.name;
        auto it = files_.find(key);
        rex::filesystem::FileInfo modinfo;
        if (it != files_.end() && rex::filesystem::GetInfo(it->second, &modinfo)) {
          use.total_size = modinfo.total_size;
          use.write_timestamp = modinfo.write_timestamp;
          host = it->second;
          ++replaced_;
        }
        folder->Add(rex::filesystem::HostPathEntry::Create(this, folder, host, use));
      }
    // what only the mods have, directly in this folder
    const std::string prefix = rel.empty() ? "" : rel + "\\";
    for (const auto& [key, host] : dirs_) {
      if (key.compare(0, prefix.size(), prefix) != 0 || key.find('\\', prefix.size()) != std::string::npos) continue;
      const std::string lname = key.substr(prefix.size());
      if (seen.count(lname)) continue;
      seen.insert(lname);
      rex::filesystem::FileInfo info;
      if (!rex::filesystem::GetInfo(host, &info)) continue;
      const std::string name = rex::path_to_utf8(host.filename());
      auto* sub = new OverlayFolder(this, folder, rex::string::utf8_join_guest_paths(folder->path(), name), host);
      sub->SetTimes(info);
      folder->Add(sub);
      Fill(sub, dir / host.filename(), key);
    }
    for (const auto& [key, host] : files_) {
      if (key.compare(0, prefix.size(), prefix) != 0 || key.find('\\', prefix.size()) != std::string::npos) continue;
      if (seen.count(key.substr(prefix.size()))) continue;
      rex::filesystem::FileInfo info;
      if (!rex::filesystem::GetInfo(host, &info)) continue;
      folder->Add(rex::filesystem::HostPathEntry::Create(this, folder, host, info));
      ++added_;
    }
  }
  std::filesystem::path game_dir_;
  std::map<std::string, std::filesystem::path> files_, dirs_;
  std::unique_ptr<OverlayFolder> root_;
  uint32_t replaced_ = 0, added_ = 0;
};

// rel (lower case, '\\', from the game data root) -> host file; later mods win. Programs are refused.
// GitHub #87 (see ue3_voice_language): adds "<rel of *_LOC_<lang>.xxx>" -> its <voice> twin to the mods' files (a real
// mod's own copy of a file wins). Returns how many were added.
int AddVoiceLanguage(const std::filesystem::path& game, std::map<std::string, std::filesystem::path>* files) {
  namespace fs = std::filesystem;
  std::string voice = REXCVAR_GET(ue3_voice_language);
  for (char& c : voice) c = char(std::toupper(uint8_t(c)));
  if (voice.size() != 3) return 0;
  std::error_code ec;
  if (!fs::is_directory(game, ec)) return 0;
  // folder -> lower-case name -> real path, for the twin lookup
  std::map<fs::path, std::map<std::string, fs::path>> byDir;
  for (auto it = fs::recursive_directory_iterator(game, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    std::error_code fec;   // review C: its own code - an error here must not end the folder walk (the loop tests ec)
    if (!it->is_regular_file(fec)) continue;
    std::string n = rex::path_to_utf8(it->path().filename());
    for (char& c : n) c = char(std::tolower(uint8_t(c)));
    if (n.size() > 12 && n.find("_loc_") != std::string::npos && n.ends_with(".xxx")) byDir[it->path().parent_path()][n] = it->path();
  }
  std::string lv = voice;
  for (char& c : lv) c = char(std::tolower(uint8_t(c)));
  int added = 0, langs = 0, kept = 0;
  std::set<std::string> seenLangs;
  std::map<fs::path, std::pair<bool, std::set<std::string>>> twinExports;
  for (const auto& [dir, names] : byDir)
    for (const auto& [n, p] : names) {
      const size_t at = n.rfind("_loc_");
      if (at == std::string::npos || n.size() != at + 12) continue;   // <base>_loc_<xxx>.xxx
      const std::string lang = n.substr(at + 5, 3);
      if (lang == lv) continue;
      const auto twin = names.find(n.substr(0, at + 5) + lv + ".xxx");
      if (twin == names.end()) continue;
      const fs::path relp = fs::relative(p, game, ec);
      if (ec || relp.empty()) continue;
      const std::string key = RelKey(rex::path_to_utf8(relp));
      if (files->count(key)) continue;
      // GitHub #145 / #153: only a twin with every object this package exports. GearGame_LOC_ESM lacks one sound the other
      // languages' GearGame_LOC have; given it, the game read a null object at start-up. When either table cannot be
      // read, the package keeps its own language.
      std::set<std::string> mine;
      auto theirs = twinExports.find(twin->second);   // one twin serves every other language: read it once
      if (theirs == twinExports.end()) {
        std::set<std::string> paths;
        const bool ok = ue3::ReadPackageExportPaths(twin->second, &paths);
        theirs = twinExports.emplace(twin->second, std::make_pair(ok, std::move(paths))).first;
      }
      if (!theirs->second.first || !ue3::ReadPackageExportPaths(p, &mine) ||
          !std::includes(theirs->second.second.begin(), theirs->second.second.end(), mine.begin(), mine.end())) {
        ++kept;
        continue;
      }
      (*files)[key] = twin->second;
      ++added;
      if (seenLangs.insert(lang).second) ++langs;
    }
  REXLOG_INFO("ue3_voice_language: {} - {} localised package(s) in {} other language(s) now give the {} voices (GitHub #87); "
              "{} kept their own: their {} twin lacks objects they export, or a table could not be read (GitHub #145)",
              voice, added, langs, voice, kept, voice);
  return added;
}
std::map<std::string, std::filesystem::path> CollectMods(std::map<std::string, std::filesystem::path>* dirs) {
  namespace fs = std::filesystem;
  std::map<std::string, fs::path> out;
  // the folders with their mod.ini rules applied (requires, game, enabled; ue3/mod_extras.h)
  const std::string bundle_rel = REXCVAR_GET(ue3_ini_bundle_dir);
  for (const fs::path& root : ue3::ActiveModFolders(REXCVAR_GET(ue3_mods))) {
    const std::string one = rex::path_to_utf8(root);
    std::error_code ec;
    int n = 0;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (it->is_symlink(ec)) {   // never follow links out of the mod
        // (said, though: a mod whose GearGame folder was a junction served no files, and its chapter never loaded)
        REXLOG_WARN("ue3_mods: {}: {} is a link (junction or symlink) - not followed, its files are not used", one,
                    rex::path_to_utf8(fs::relative(it->path(), root, ec)));
        it.disable_recursion_pending();
        continue;
      }
      const fs::path relp = fs::relative(it->path(), root, ec);
      if (ec || relp.empty() || relp.is_absolute() || *relp.begin() == "..") continue;
      const std::string rel = RelKey(rex::path_to_utf8(relp));
      if (it->is_directory(ec)) {
        if (rel == "config" || rel.rfind("config\\", 0) == 0) { it.disable_recursion_pending(); continue; }   // fragments
        (*dirs)[rel] = it->path();
        continue;
      }
      // files at the mod's top (mod.ini, readme) are its own, except bare Xbox 360 files (packages, Coalesced bundles,
      // texture caches, movies), which go where the game keeps them (ue3/mod_extras.h)
      const std::string key = ue3::ModGameKey(rel, bundle_rel);
      if (key.empty()) continue;
      const std::string ext = ModLower(rex::path_to_utf8(it->path().extension()));   // review r369 F5: string() throws on a name outside the code page
      if (ext == ".xex" || ext == ".xexp" || ext == ".dll" || ext == ".exe") {
        REXLOG_WARN("ue3_mods: {}: programs are not taken from mods - skipped", rex::path_to_utf8(it->path()));
        continue;
      }
      // A mod's own table of contents (<top folder>\*TOC*.txt, e.g. a fonts mod's whole WarGame\Xbox360TOC.txt) is not
      // used: it was made from the modder's copy of the game (other title update / DLC / language files), and every other
      // line in it would replace this game's. The game's own table is the base and InstallModOverlay rewrites the lines
      // of the files the mods replace or add (size + MD5 from the mod's files), which is all a mod's table could change.
      {
        const size_t cut = key.find('\\');
        const std::string leaf = cut == std::string::npos ? key : key.substr(cut + 1);
        if (cut != std::string::npos && leaf.find('\\') == std::string::npos && leaf.find("toc") != std::string::npos &&
            leaf.size() > 4 && leaf.compare(leaf.size() - 4, 4, ".txt") == 0) {
          REXLOG_INFO("ue3_mods: {}: its own table of contents is not used - the game's is, with this mod's files' lines updated",
                      rex::path_to_utf8(it->path()));
          continue;
        }
      }
      out[key] = it->path();
      ++n;
    }
    REXLOG_INFO("ue3_mods: {}: {} file(s)", one, n);
  }
  return out;
}

// Puts the mod files (and the config edits' copies, when both are on) in front of the game's. `game` is the game data
// root; `files` keys are relative to it.
void InstallModOverlay(rex::Runtime* runtime, std::map<std::string, std::filesystem::path> files,
                       std::map<std::string, std::filesystem::path> dirs) {
  namespace fs = std::filesystem;
  const fs::path game = runtime->game_data_root();
  const fs::path out_dir = runtime->user_data_root() / "mod-overlay";
  std::error_code ec;
  fs::create_directories(out_dir, ec);
  // the start-up hash table: a replaced file named there gets its new hash
  int hashed = 0;
  for (const auto& [key, host] : files) {
    const fs::path orig = game / rex::to_path(key);
    if (!fs::is_regular_file(orig, ec) || rex::path_to_utf8(host).rfind(rex::path_to_utf8(runtime->user_data_root() / "ini-edits"), 0) == 0) continue;
    if (fs::file_size(orig, ec) > (64u << 20) || fs::file_size(host, ec) > (64u << 20)) continue;
    auto read = [](const fs::path& p) {
      std::ifstream in(p, std::ios::binary);
      return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
    };
    const std::vector<uint8_t> a = read(orig), b = read(host);
    const std::string name = ModLower(rex::path_to_utf8(orig.filename()));   // the game's name (GitHub #87: a voice twin is named otherwise)
    const int n = UpdateHashTable(runtime, name, ue3::Sha1(a.data(), a.size()), ue3::Sha1(b.data(), b.size()));
    if (n > 0) hashed += n;
  }
  // by top-level folder
  std::map<std::string, std::map<std::string, fs::path>> byTop, dirsByTop;
  for (const auto& [key, host] : files) {
    const size_t s = key.find('\\');
    byTop[key.substr(0, s)][key.substr(s + 1)] = host;
  }
  for (const auto& [key, host] : dirs) {
    const size_t s = key.find('\\');
    if (s != std::string::npos) dirsByTop[key.substr(0, s)][key.substr(s + 1)] = host;
  }
  int devices = 0;
  for (auto& [top, map] : byTop) {
    fs::path topdir;
    for (const auto& e : ReadFolder(game))
      if (IsFolderEntry(e) && ModLower(rex::path_to_utf8(e.path().filename())) == top) topdir = e.path();
    if (topdir.empty()) {
      REXLOG_WARN("ue3_mods: the game has no folder '{}' - {} file(s) there skipped", top, map.size());
      continue;
    }
    // the table of contents: replaced files get their new size and MD5, added files a new line
    for (const auto& e : ReadFolder(topdir)) {
      const std::string tname = rex::path_to_utf8(e.path().filename());
      const std::string tl = ModLower(tname);
      if (!IsFileEntry(e) || tl.find("toc") == std::string::npos || tl.size() < 4 || tl.substr(tl.size() - 4) != ".txt") continue;
      const auto edited = map.find(tl);   // the config edits' copy of this table of contents, when they made one
      std::ifstream in(edited != map.end() ? edited->second : e.path(), std::ios::binary);
      std::string text((std::istreambuf_iterator<char>(in)), {}), outText;
      std::set<std::string> listed;
      // GitHub #122 (KiltedKernel): Gears 1 / 3 / Judgment tables have 4 fields per line (<size> <usize> <path> <md5>),
      // Gears 2's 5 (<size> <usize> <sector> <path> <md5>). Each line keeps its own layout; added files take the
      // table's layout and go FIRST (the game stops reading at the table's own last line) and only into the main table
      // (Xbox360TOC.txt), not the language ones, when there is one.
      std::string added;
      int fields_seen = 0;
      size_t p = 0;
      int changed = 0;
      while (p < text.size()) {
        size_t nl = text.find('\n', p);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(p, nl - p);
        p = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::vector<std::string> tok;
        for (std::string t; ls >> t;) tok.push_back(t);
        if (tok.size() == 4 || tok.size() == 5) {
          if (!fields_seen) fields_seen = int(tok.size());
          const std::string& path = tok.size() == 5 ? tok[3] : tok[2];
          std::string k = RelKey(path);
          while (k.rfind("..\\", 0) == 0) k.erase(0, 3);
          listed.insert(k);
          auto it = files.find(k);
          if (it != files.end()) {
            line = std::to_string(fs::file_size(it->second, ec)) + " " + std::to_string(ue3::WholeCompressedSize(it->second)) + " " +  // 0.6.5 (#367): its own uncompressed size
                   (tok.size() == 5 ? tok[2] + " " : std::string()) + path + " " +
                   Md5Hex(it->second);
            ++changed;
          }
        }
        outText += line + "\r\n";
      }
      bool has_main = false;
      for (const auto& e2 : ReadFolder(topdir))
        if (ModLower(rex::path_to_utf8(e2.path().filename())) == "xbox360toc.txt") has_main = true;
      const bool add_here = !has_main || tl == "xbox360toc.txt";
      for (const auto& [k, host] : files) {
        if (!add_here || listed.count(k) || k.rfind(top + "\\", 0) != 0) continue;
        std::string rel = rex::path_to_utf8(host.filename());
        std::string guest = "..\\" + rex::path_to_utf8(topdir.filename()) + "\\" + k.substr(top.size() + 1);
        guest = guest.substr(0, guest.size() - rel.size()) + rel;   // keep the mod file's own name casing
        added += std::to_string(fs::file_size(host, ec)) + " " + std::to_string(ue3::WholeCompressedSize(host)) +  // 0.6.5 (#367)
                 (fields_seen == 5 ? " 0 " : " ") + guest + " " + Md5Hex(host) + "\r\n";
        ++changed;
      }
      outText = added + outText;
      if (!changed) continue;
      const fs::path tocOut = out_dir / tname;
      if (WriteWholeFile(tocOut, outText.data(), outText.size())) map[tl] = tocOut;  // 0.7.0: written whole
      REXLOG_INFO("ue3_mods: {}: {} line(s) changed or added", tname, changed);
    }
    const std::string devname = std::string("\\Device\\Ue3ModOverlay") + std::to_string(devices);
    auto dev = std::make_unique<ModOverlayDevice>(devname, topdir, map, dirsByTop[top]);
    ModOverlayDevice* view = dev.get();
    if (!dev->Initialize() || !runtime->file_system()->RegisterDevice(std::move(dev))) {
      REXLOG_WARN("ue3_mods: could not set up the view of {} - the game reads its own files there", top);
      continue;
    }
    runtime->file_system()->RegisterSymbolicLink(std::string(kGameDevice) + "\\" + rex::path_to_utf8(topdir.filename()), devname);
    ++devices;
    REXLOG_INFO("ue3_mods: {}: {} file(s) replaced, {} added", rex::path_to_utf8(topdir.filename()), view->replaced(), view->added());
  }
  REXLOG_INFO("ue3_mods: {} folder view(s); {} hash table entries updated", devices, hashed);
}
}  // namespace

void Ue3InstallConfigEditsIfRequested(rex::Runtime* runtime) {
  if (!runtime || !runtime->file_system()) return;
  // 0.2.0: mods. With mods on, the config edits' copies join the mods' overlay instead of their own folder view.
  std::map<std::string, std::filesystem::path> modDirs;
  std::map<std::string, std::filesystem::path> mods = CollectMods(&modDirs);
  AddVoiceLanguage(runtime->game_data_root(), &mods);  // GitHub #87
  // the mods' config fragments, merged into the config bundles (the mods' own copies, else the game's), join the mods'
  // files; the config edits below then edit those merged copies
  ue3::MergeModConfigFragments(runtime->game_data_root(), HostRel(REXCVAR_GET(ue3_ini_bundle_dir)),
                               runtime->user_data_root() / "mod-config", mods);
  struct ModsAtEnd {
    rex::Runtime* rt; std::map<std::string, std::filesystem::path>* files; std::map<std::string, std::filesystem::path>* dirs;
    ~ModsAtEnd() {   // a destructor must not throw: a file-system error here would end the game at start-up
      if (files->empty()) return;
      try {
        InstallModOverlay(rt, *files, *dirs);
      } catch (const std::exception& e) {
        REXLOG_WARN("ue3_mods: the mods could not be set up ({}) - the game reads its own files", e.what());
      }
    }
  } modsAtEnd{runtime, &mods, &modDirs};
  const std::string spec = REXCVAR_GET(ue3_ini_edits), pspec = REXCVAR_GET(ue3_package_patches);
  const bool exit_menu = REXCVAR_GET(gow_main_menu_exit);
  const bool playlist_names = REXCVAR_GET(gow3_playlist_names);
  if ((spec.empty() && pspec.empty() && !exit_menu && !playlist_names) || !runtime || !runtime->file_system()) return;
  std::string error;
  const std::vector<ue3::ConfigEdit> edits = spec.empty() ? std::vector<ue3::ConfigEdit>{} : ue3::ParseConfigEdits(spec, &error);
  if (!error.empty()) REXLOG_WARN("ue3_ini_edits: {}", error);
  error.clear();
  const std::vector<ue3::PackagePatch> patches = pspec.empty() ? std::vector<ue3::PackagePatch>{} : ue3::ParsePackagePatches(pspec, &error);
  if (!error.empty()) REXLOG_WARN("ue3_package_patches: {}", error);
  if (edits.empty() && patches.empty() && !exit_menu && !playlist_names) return;
  namespace fs = std::filesystem;
  std::string rel = REXCVAR_GET(ue3_ini_bundle_dir);
  const fs::path src_dir = runtime->game_data_root() / fs::path(HostRel(rel));
  const fs::path out_root = runtime->user_data_root() / "ini-edits";
  std::error_code ec;
  if (!fs::is_directory(src_dir, ec)) {
    REXLOG_WARN("ue3_ini_edits: {} is not a folder; nothing edited", src_dir.string());
    return;
  }
  // Gears 3: table-of-contents files beside the bundle folder -> the overlay covers that parent folder.
  std::vector<std::string> tocs;
  const fs::path parent_dir = src_dir.parent_path();
  for (const auto& e : ReadFolder(parent_dir)) {
    const std::string n = AsciiLower(e.path().filename().string());
    if (IsFileEntry(e) && n.find("toc") != std::string::npos && n.ends_with(".txt"))
      tocs.push_back(e.path().filename().string());
  }
  const bool with_toc = !tocs.empty();
  const fs::path overlay_dir = with_toc ? parent_dir : src_dir;
  const std::string bundle_rel = with_toc ? src_dir.filename().string() + "/" : std::string();  // inside the overlay
  const fs::path out_dir = out_root / fs::path(bundle_rel);
  fs::create_directories(out_dir, ec);
  std::vector<std::string> names;  // files we replace, in the bundle folder
  if (!edits.empty() || exit_menu || playlist_names)
    for (const auto& e : ReadFolder(src_dir)) {
      const std::string n = e.path().filename().string();
      if (IsFileEntry(e) && n.size() > 14 && n.rfind("Coalesced_", 0) == 0 && n.ends_with(".bin")) names.push_back(n);
    }
  if (!edits.empty() && names.empty()) REXLOG_WARN("ue3_ini_edits: no Coalesced_*.bin in {}", src_dir.string());
  int written = 0, hashed = 0;
  // 0.7.0 review S7: only bundles written in THIS run are shown to the game; a failed write must not leave last
  // launch's edited copy (still in the folder, without this run's hash entry) in use.
  std::set<std::string> written_now;
  std::vector<TocChange> new_entries;
  for (const std::string& n : names) {
    // 0.2.0: a mod's own copy of the bundle, if one has it, is the one edited; the start-up hash table still names the
    // game's original
    const auto modCopy = mods.find(RelKey(rel + "\\" + n));
    std::ifstream in(modCopy != mods.end() ? modCopy->second : src_dir / n, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    std::vector<uint8_t> original;
    if (modCopy != mods.end()) {
      std::ifstream gin(src_dir / n, std::ios::binary);
      original.assign(std::istreambuf_iterator<char>(gin), {});
    }
    ue3::ConfigBundle bundle;
    std::string perr;
    if (!ue3::ParseConfigBundle(bytes, bundle, &perr)) {
      REXLOG_WARN("ue3_ini_edits: {}: {} - left as it is", n, perr);
      continue;
    }
    if (ue3::WriteConfigBundle(bundle) != bytes) {  // our writer must reproduce the file exactly before we edit it
      REXLOG_WARN("ue3_ini_edits: {}: re-writing it does not reproduce the original - left as it is", n);
      continue;
    }
    std::vector<std::string> log;
    int changed = 0;
    if (!edits.empty()) {
      changed += ue3::ApplyConfigEdits(bundle, edits, &log);
    }
    if (REXCVAR_GET(gow3_horde_bots)) {  // GitHub #89: one more Back binding in the input settings
      // 0.6.3 fix: the game's own Back command (GBA_Scoreboard) first, so Back keeps the scoreboard, then the game's
      // unused developer exec GearGameHorde_Base.Friends (export 31947: AddBot until NumPlayers + NumBots = 5, spawned
      // at once mid-match). Only the Horde GameInfo has it, so in Versus, the lobbies and on a client it does nothing.
      // No NetMode change and no EnableCheats any more: "Set WorldInfo NetMode NM_Standalone | EnableCheats | AddBot 0 |
      // AddBot 0" took a hosted (listen-server) game offline and broke matchmaking; PC job 1906 showed AddBot and
      // Friends add bots in a listen-server Horde without either.
      static const char kBind[] =
          "(Name=\"XboxTypeS_Back\",Command=\"GBA_Scoreboard | Friends\")";
      ue3::ConfigFile* target = nullptr;
      for (ue3::ConfigFile& f : bundle.files) {
        const std::string fn = ue3::AsciiLower(f.name.Utf8());
        // the disc bundle names it Xbox360-GearInput.ini (job 1313 log: no "Xe-" file); the game itself asks for
        // UPDATE:\TU__xbox360-gearinput.ini_us, so names may carry a region suffix after ".ini" ("_us") - match
        // "gearinput.ini" anywhere rather than only at the end
        if (fn.find("tu_xbox360-gearinput.ini") != std::string::npos) { target = &f; break; }
        if (!target && fn.find("gearinput.ini") != std::string::npos) target = &f;
        if (!target && fn.find("input.ini") != std::string::npos) target = &f;  // e.g. DefaultInput.ini
      }
      if (target && AsciiLower(n) == "coalesced_int.bin") {
        // GitHub #89 follow-up: show how the bundle spells the input sections and every existing Back binding (key
        // name "Bindings" vs "+Bindings", which class's section) so the next log tells us where Gears 3 reads them
        for (const ue3::ConfigFile& f : bundle.files)
          for (const ue3::ConfigSection& c : f.sections) {
            const std::string sl = ue3::AsciiLower(c.name.Utf8());
            const bool inputish = sl.find("input") != std::string::npos;
            if (&f == target || inputish)
              REXLOG_INFO("gow3_horde_bots:   [{}] in {} ({} keys)", c.name.Utf8(), f.name.Utf8(), c.keys.size());
            for (const ue3::ConfigKey& k : c.keys) {
              const std::string v = k.value.Utf8();
              if (ue3::AsciiLower(v).find("xboxtypes_back") != std::string::npos)
                REXLOG_INFO("gow3_horde_bots:     {} [{}] {}={}", f.name.Utf8(), c.name.Utf8(), k.key.Utf8(), v);
            }
          }
      }
      if (target) {
        ue3::ConfigSection* sec = nullptr;
        for (ue3::ConfigSection& c : target->sections)
          if (ue3::AsciiLower(c.name.Utf8()) == "engine.playerinput") sec = &c;
        const bool wide = target->name.wide;
        if (!sec) {
          target->sections.push_back({});
          sec = &target->sections.back();
          sec->name = ue3::ConfigString::FromUtf8("Engine.PlayerInput", wide);
        }
        sec->keys.push_back({ue3::ConfigString::FromUtf8("Bindings", wide), ue3::ConfigString::FromUtf8(kBind, wide)});
        ++changed;
        if (AsciiLower(n) == "coalesced_int.bin" || written == 0)
          REXLOG_INFO("gow3_horde_bots: {}: Back shows the scoreboard and fills a hosted Horde team with bots ({})", n, target->name.Utf8());
      } else if (AsciiLower(n) == "coalesced_int.bin") {
        REXLOG_WARN("gow3_horde_bots: {}: no GearInput.ini in the bundle - not added ({} files)", n, bundle.files.size());
        for (const ue3::ConfigFile& f : bundle.files)  // candidates, for the next fix
          REXLOG_WARN("gow3_horde_bots:   bundle file: {}", f.name.Utf8());
      }
    }
    if (playlist_names) {
      const int named = ue3::AddMissingPlaylistNames(bundle);
      changed += named;
      if (named > 0 && (AsciiLower(n) == "coalesced_int.bin" || written == 0))
        REXLOG_INFO("playlist_names: {}: added {} Guardian playlist string(s)", n, named);
    }
    if (exit_menu) {
      const int exit_changed = ue3::ApplyMainMenuExitToBundle(ue3::GameId::Gears3, n, bundle);
      if (exit_changed > 0) {
        changed += exit_changed;
        if (AsciiLower(n) == "coalesced_int.bin" || written == 0) {
          REXLOG_INFO("main_menu_exit: {}: applied Exit Game to {} key(s)", n, exit_changed);
        }
      }
    }
    // Log the English bundle's changes (Coalesced_int.bin on Gears 2, Coalesced_INT.bin on Gears 3), or the first one.
    const bool log_this = AsciiLower(n) == "coalesced_int.bin" || written == 0;
    if (log_this)
      for (const std::string& l : log) REXLOG_INFO("ue3_ini_edits: {}: {}", n, l);
    const std::vector<uint8_t> edited = ue3::WriteConfigBundle(bundle);
    if (!WriteWholeFile(out_dir / n, edited.data(), edited.size())) {
      REXLOG_WARN("ue3_ini_edits: could not write {}", (out_dir / n).string());
      continue;
    }
    if (changed == 0) REXLOG_WARN("ue3_ini_edits: {}: no edit matched anything", n);
    new_entries.push_back({n, edited.size(), ue3::Md5Hex(edited.data(), edited.size()), -1});
    const std::vector<uint8_t>& before = original.empty() ? bytes : original;
    const int table = UpdateHashTable(runtime, n, ue3::Sha1(before.data(), before.size()),
                                      ue3::Sha1(edited.data(), edited.size()));
    if (table > 0) ++hashed;
    else if (table == 0 && !with_toc && log_this)
      REXLOG_WARN("ue3_ini_edits: {}: not in the game's start-up hash table - it may refuse the edited copy", n);
    written_now.insert(n);
    ++written;
  }
  // Script packages (ue3/package_patch.h): one patched copy per named file.
  std::set<std::string> package_files;
  for (const ue3::PackagePatch& p : patches) package_files.insert(AsciiLower(p.file));
  for (const std::string& f : package_files) {
    std::string real;
    TocChange toc;
    if (!MakePatchedPackage(src_dir, out_dir, f, patches, pspec, &real, &toc)) continue;
    // If the start-up hash table lists this package too (job 124b: TU6 showed the dirty-disc error with it patched),
    // give it the patched copy's hash, as for the config bundles.
    const int table = UpdateHashTable(runtime, real, toc.old_sha1, toc.new_sha1);
    ue3::RememberPatchedPackageHash(toc.new_sha1.data());   // #420: a game-side whole-file check may accept it
    REXLOG_INFO("ue3_package_patches: {}: {} start-up hash table entr{} updated", real, table, table == 1 ? "y" : "ies");
    if (table > 0) ++hashed;
    names.push_back(real);
    new_entries.push_back(toc);
    written_now.insert(real);
    ++written;
  }
  if (!written) return;
  std::set<std::string> replaced;
  for (const std::string& n : names)
    if (written_now.count(n)) replaced.insert(AsciiLower(bundle_rel + n));
  int toc_lines = 0;
  for (const std::string& t : tocs) {
    std::ifstream in(parent_dir / t, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    int changed = 0;
    for (const TocChange& e : new_entries) changed += ue3::UpdateTocEntry(text, e.name, e.size, e.md5, e.uncompressed_size);
    if (!changed) continue;
    if (!WriteWholeFile(out_root / t, text.data(), text.size())) {
      REXLOG_WARN("ue3_ini_edits: could not write {}", (out_root / t).string());
      continue;
    }
    replaced.insert(AsciiLower(t));
    toc_lines += changed;
    REXLOG_INFO("ue3_ini_edits: {}: {} line(s) given the edited files' size and MD5", t, changed);
  }
  if (with_toc && !toc_lines) REXLOG_WARN("ue3_ini_edits: no table-of-contents line names an edited file");
  if (!mods.empty()) {   // 0.2.0: the edited copies (and table of contents) go into the mods' overlay instead
    std::string orel = rel;
    for (char& c : orel) if (c == '/') c = '\\';
    while (!orel.empty() && orel.back() == '\\') orel.pop_back();
    if (with_toc) { const size_t cut = orel.find_last_of('\\'); orel = cut == std::string::npos ? std::string() : orel.substr(0, cut); }
    for (const std::string& r : replaced) mods[RelKey(orel.empty() ? r : orel + "\\" + r)] = out_root / std::filesystem::path(r);
    REXLOG_INFO("ue3_ini_edits: {} file(s) edited; shown through the mods' folder view", replaced.size());
    return;
  }
  auto overlay = std::make_unique<OverlayDevice>(kOverlayDevice, overlay_dir, out_root, replaced);
  OverlayDevice* view = overlay.get();
  if (!overlay->Initialize() || !runtime->file_system()->RegisterDevice(std::move(overlay))) {
    REXLOG_WARN("ue3_ini_edits: could not set up the folder view; the game reads its own files");
    return;
  }
  std::string guest_dir = rel;
  for (char& c : guest_dir) if (c == '/') c = '\\';
  while (!guest_dir.empty() && guest_dir.back() == '\\') guest_dir.pop_back();
  if (with_toc) {  // the overlay is the bundle folder's parent
    const size_t cut = guest_dir.find_last_of('\\');
    guest_dir = cut == std::string::npos ? std::string() : guest_dir.substr(0, cut);
  }
  const std::string game_folder = std::string(kGameDevice) + "\\" + guest_dir;
  runtime->file_system()->RegisterSymbolicLink(game_folder, kOverlayDevice);
  // Check it the way the game's open will go: resolve the folder, look the name up there.
  int verified = 0;
  const std::string bundle_folder = with_toc ? game_folder + "\\" + src_dir.filename().string() : game_folder;
  rex::filesystem::Entry* const folder = runtime->file_system()->ResolvePath(bundle_folder);
  rex::filesystem::Entry* const top = with_toc ? runtime->file_system()->ResolvePath(game_folder) : folder;
  for (const std::string& n : names) {
    auto* e = folder ? dynamic_cast<rex::filesystem::HostPathEntry*>(folder->GetChild(n)) : nullptr;
    if (e && e->host_path() == out_dir / n) ++verified;
    else if (replaced.count(AsciiLower(bundle_rel + n))) REXLOG_WARN("ue3_ini_edits: {} still resolves to the game's own copy", n);
  }
  for (const std::string& t : tocs) {
    if (!replaced.count(AsciiLower(t))) continue;
    auto* e = top ? dynamic_cast<rex::filesystem::HostPathEntry*>(top->GetChild(t)) : nullptr;
    if (e && e->host_path() == out_root / t) ++verified;
    else REXLOG_WARN("ue3_ini_edits: {} still resolves to the game's own copy", t);
  }
  REXLOG_INFO("ue3_ini_edits: {} edit(s), {} package patch(es); {} file(s) in {}; the game's {} now shows them ({} "
              "entries replaced, {} checked through the file system; {} hash table entries updated, {} "
              "table-of-contents lines)",
              edits.size(), patches.size(), written, out_dir.string(), game_folder, view->replaced_count(), verified,
              hashed, toc_lines);
}

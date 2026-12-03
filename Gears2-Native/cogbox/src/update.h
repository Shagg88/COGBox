// The newest COGBox release, asked for once at start in the background, so the launcher can say when a newer version
// than this one is out. 0.4.9: from SourceForge first, GitHub as the fallback (update_logic.h kSources). Only the
// public file lists / release page are fetched; nothing is sent but the requests. What it did: logs\update.txt.
#pragma once
#include <string>

// CogBox.exe --check-update-only <log>: the check plus a dry run of the download path (the .sha256 and the archive's
// first bytes, through the same redirects); nothing is installed. Writes <log>; returns 0 no update, 1 update, 2 no source.
int update_check_only(const std::string &current, const std::wstring &logPath);

// true when RecompLauncher started COGBox (RECOMPLAUNCHER=1) or installed it (a recompdata folder beside CogBox.exe): it
// installs and updates COGBox, so ours stays off
bool update_managed_elsewhere();
// true when the recompdata folder is beside CogBox.exe (the About page tells the player how to update COGBox themselves)
bool update_managed_by_folder();
// starts the check (once; again only after update_check_reset); current = this launcher's version, "0.1.0"
void update_check_start(const std::string &current);
// the newer version's number when one is out ("1.0.2"), else empty: not known yet, no newer one, or no connection
std::string update_newer();
// whether the check has finished (found a version or failed)
bool update_checked();
bool update_unreached();   // 0.7.2: the check ran but no update source answered
// the page players download it from
const char *update_page();

// Installing it: the release's COGBox-<version>.7z (or .zip) and its .sha256 are downloaded, the archive checked against
// it (SourceForge's md5 if there is no .sha256) and unpacked over this folder (settings, saves and the game files are not in it, so they stay). Then update_restart.
void update_install_start(const std::string &version);
// 0 idle, 1 downloading, 2 unpacking, 3 done (restart), -1 failed (error says why); progress 0 to 1
int update_install_state(float *progress, std::string *error);
// at start: removes what the last update left behind. to-do list 25 Nov (P0): returns 2 when an update didn't finish and the
// release here isn't whole - the files it replaced (*.old-cogbox) are kept (those whose file is gone are put back) and
// the player is told to unpack the release over the folder; 1 when such an update is found whole after all; else 0.
// 0.7.0: before giving 2 it puts the earlier release back (every *.old-cogbox over its file): 3 = done and whole,
// 4 = done and whole but the running CogBox.exe was the new one (the caller restarts COGBox, update_restart).
int update_tidy();
// starts COGBox again (the new one); the caller then quits
bool update_restart(bool keep_args = false);   // keep_args: the roll-back restart (--play, #374)

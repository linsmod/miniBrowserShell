/* build_info.h - what a report/support page needs to identify this build.
 *
 * Shared by minishell://settings (About) and the crash report, so both answer
 * the same questions: which project, which engine DLL and hash, and how was
 * this instance launched. The launch summary is deliberately sanitized: URLs,
 * profile/download paths and proxy values are reduced to "(set)", matching the
 * crash page's "no browsing data" promise.
 */
#ifndef BUILD_INFO_H
#define BUILD_INFO_H

/* https://github.com/linsmod/miniBrowserShell */
const char* buildInfoProjectUrl(void);

/* "Nov 13 2026 11:16:35" (compile time) */
const char* buildInfoShellBuild(void);

/* Git tag on HEAD, or the first 6 chars of the commit, plus -dirty when the
 * tree had changes. Generated at build time into shell_version.h. */
const char* buildInfoShellVersion(void);

/* Where the About row links to: this commit on GitHub when the version is a
 * short hash (a "-dirty" build still links to its commit), the project page
 * otherwise (tag or "unknown"). */
const char* buildInfoCommitUrl(void);

/* File version of the loaded mb132_x64.dll, or "-". */
const char* buildInfoEngineVersion(void);

/* SHA-256 of the mb132_x64.dll file, 64 lowercase hex chars, or "-".
 * Computed once on first use (the DLL is ~75 MB, so keep it cached). */
const char* buildInfoEngineSha256(void);

/* SHA-256 of an arbitrary file given as a UTF-8 path (cached for the last path
 * asked), or "-". Used to identify a backend DLL that is actually serving
 * pages instead of the built-in engine module. */
const char* buildInfoFileSha256(const char* utf8Path);

/* Sanitized switch list, e.g. "--zoom 110 --userdata (set)".
 * Never contains URLs or paths. */
const char* buildInfoLaunchArgs(void);

/* Sanitized AGB_/MBV_ environment, e.g. "AGB_NAV_GUARD_MS=4000
 * AGB_USERDATA=(set)". Never contains paths or URLs. */
const char* buildInfoLaunchEnv(void);

#endif /* BUILD_INFO_H */

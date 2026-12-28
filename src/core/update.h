// The updater's decisions, kept pure for tests: version order, which GitHub release to offer,
// the changelog the dialog shows, the installer's checksum, the state file, and the helper
// script that runs the installer once the game has closed. The Windows side is src/update/.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace e33::core::update {

// MAJOR.MINOR.PATCH[-pre], semantic-versioning order. A leading "v" (a tag) is accepted.
struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
    std::string pre;  // pre-release suffix without the '-'; empty for a release

    std::string str() const;
    bool stable() const { return pre.empty(); }
    // A local build ("0.0.0-dev"): never updated.
    bool dev() const { return pre == "dev" || pre.starts_with("dev."); }
};
std::optional<Version> parse_version(std::string_view text);
// <0, 0 or >0, semantic-versioning precedence (a pre-release sorts before its release).
int compare(const Version& a, const Version& b);

// How the version is said when the mod loads: "0.1" for 0.1.0, "0.1.2", "0.2 beta 1", and for a dev
// build "test build" with its number, if GitHub built it.
std::string spoken_version(const Version& v);

struct Asset {
    std::string name;
    std::string url;  // browser_download_url
};
struct Release {
    Version version;
    bool prerelease = false;  // GitHub's flag
    std::string notes;        // the release body (CHANGES.md section, Markdown)
    std::vector<Asset> assets;
    const Asset* asset(std::string_view name) const;
};

// GitHub's GET /repos/{owner}/{repo}/releases. Drafts and tags that aren't versions are left out.
// Nothing if the text isn't a JSON array; `error` says why.
std::optional<std::vector<Release>> parse_releases(std::string_view json_text, std::string* error = nullptr);

struct Offer {
    Release release;        // the newest stable release
    std::string changelog;  // every newer release's notes, newest first, as plain text with \r\n
};
// The newest stable release above `installed`, unless the player skipped that version (or a
// later one). Pre-releases are never offered.
std::optional<Offer> choose(const std::vector<Release>& releases, const Version& installed,
                            const std::optional<Version>& skipped);

// Markdown release notes as plain text for a text box: bullets become paragraphs (their wrapped
// lines joined), headings lose their '#'s. Lines end in \r\n.
std::string plain_notes(std::string_view markdown);

std::string installer_name(const Version& v);  // PaintedAccess-Setup-1.2.3.exe
inline constexpr std::string_view kSumsName = "SHA256SUMS.txt";
// The lowercase hex SHA-256 listed for `file` in a sha256sum-style list ("<hex>  <name>").
std::optional<std::string> sha256_for(std::string_view sums, std::string_view file);

// paintedaccess-update.txt in the mod's folder: what the updater remembers between launches.
// Not settings (those live in the ini), so the player never needs to edit it.
struct State {
    std::optional<Version> skipped;     // "Skip this version"
    std::optional<Version> installing;  // the version an update was started for
    // Found by "Check for updates now": the next start asks about it even if checking is off.
    std::optional<Version> requested;
    std::optional<int> april;  // the last year the April 1st notes were shown
};
// Whether to show the April 1st notes: on that day, once a year.
bool april_fools(int year, int month, int day, const State& s);
State parse_state(std::string_view text);
std::string state_text(const State& s);

// The PowerShell script the helper runs after the game exits: wait for it, run the installer
// elevated and silently into `game_root` (logging to `install_log`), delete the installer, and
// start the game again (`relaunch`: a URL such as steam://rungameid/..., or an exe path with
// `relaunch_args`). Paths are UTF-8.
struct HelperPlan {
    uint32_t pid = 0;
    std::string installer;
    std::string game_root;
    std::string install_log;
    std::string relaunch;
    std::string relaunch_args;
};
std::string helper_script(const HelperPlan& p);

// Base64 of raw bytes (PowerShell's -EncodedCommand takes UTF-16LE bytes in base64).
std::string base64(std::string_view bytes);

}  // namespace e33::core::update

#include <doctest/doctest.h>

#include <ostream>
#include <string>

#include "core/json.h"
#include "core/strings.h"
#include "core/update.h"

using namespace e33::core;
using namespace e33::core::update;

namespace {
Version v(std::string_view s) { return *parse_version(s); }

// Two stable releases, a pre-release and a draft, as GitHub lists them (newest first).
constexpr std::string_view kReleases = R"([
  {"tag_name": "v0.5.0-beta.1", "draft": false, "prerelease": true, "body": "- Beta thing", "assets": []},
  {"tag_name": "v0.4.0", "draft": false, "prerelease": false,
   "body": "- Shops read prices.\r\n- Routes jump gaps\r\n  and climb ledges.",
   "assets": [{"name": "PaintedAccess-Setup-0.4.0.exe", "browser_download_url": "https://example.test/s.exe"},
              {"name": "SHA256SUMS.txt", "browser_download_url": "https://example.test/sums"}]},
  {"tag_name": "v0.6.0", "draft": true, "prerelease": false, "body": "", "assets": []},
  {"tag_name": "nightly", "draft": false, "prerelease": false, "body": "", "assets": []},
  {"tag_name": "v0.3.1", "draft": false, "prerelease": false, "body": "## Fixes\n\n- Doors say )" "\\u201c" R"(locked)" "\\u201d" R"(.", "assets": []},
  {"tag_name": "v0.3.0", "draft": false, "prerelease": false, "body": "- First.", "assets": []}
])";
}  // namespace

TEST_CASE("json: values, escapes and errors") {
    const auto doc = json::parse("{\"a\": [1, -2.5e1, true, null], \"s\": \"x\\\"\\\\\\n\\u00e9\\ud83d\\ude00\", \"o\": {}}");
    REQUIRE(doc);
    CHECK((*doc)["a"].items().size() == 4);
    CHECK((*doc)["a"].items()[1].number() == -25.0);
    CHECK((*doc)["a"].items()[2].boolean());
    CHECK((*doc)["s"].str() == "x\"\\\n\xC3\xA9\xF0\x9F\x98\x80");
    CHECK((*doc)["missing"]["deeper"].str("none") == "none");
    std::string err;
    CHECK_FALSE(json::parse(R"({"a": 1,})", &err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(json::parse("[1] 2"));
    CHECK_FALSE(json::parse("\"\\ud83d\""));
}

TEST_CASE("update: the version as said when the mod loads") {
    CHECK(spoken_version(v("0.1.0")) == "0.1");
    CHECK(spoken_version(v("0.1.2")) == "0.1.2");
    CHECK(spoken_version(v("1.0.0")) == "1.0");
    CHECK(spoken_version(v("0.2.0-beta.1")) == "0.2 beta 1");
    CHECK(spoken_version(v("0.0.0-dev")) == "test build");
    CHECK(spoken_version(v("0.0.0-dev.7")) == "test build 7");
    CHECK(e33::strings::mod_loaded(spoken_version(v("0.1.0"))) == "Painted Access 0.1 loaded.");
}

TEST_CASE("update: version parsing and order") {
    CHECK(parse_version("v1.2.3")->str() == "1.2.3");
    CHECK(parse_version("0.0.0-dev")->dev());
    CHECK_FALSE(parse_version("1.2.3")->dev());
    CHECK_FALSE(parse_version("1.2"));
    CHECK_FALSE(parse_version("01.2.3"));
    CHECK_FALSE(parse_version("1.2.3-"));
    CHECK_FALSE(parse_version("1.2.3-a..b"));
    CHECK(compare(v("1.2.3"), v("1.2.3")) == 0);
    CHECK(compare(v("1.2.3"), v("1.10.0")) < 0);
    CHECK(compare(v("1.0.0-beta.1"), v("1.0.0")) < 0);
    CHECK(compare(v("1.0.0-beta.2"), v("1.0.0-beta.10")) < 0);
    CHECK(compare(v("1.0.0-1"), v("1.0.0-alpha")) < 0);
    CHECK(compare(v("1.0.0-alpha"), v("1.0.0-alpha.1")) < 0);
}

TEST_CASE("update: releases list leaves out drafts and non-version tags") {
    const auto rels = parse_releases(kReleases);
    REQUIRE(rels);
    REQUIRE(rels->size() == 4);
    CHECK((*rels)[0].prerelease);
    CHECK((*rels)[1].asset("SHA256SUMS.txt")->url == "https://example.test/sums");
    CHECK((*rels)[1].asset("nothing") == nullptr);
    CHECK_FALSE(parse_releases(R"({"message": "Not Found"})"));
}

TEST_CASE("update: the offer is the newest stable release, with every newer release's notes") {
    const auto rels = *parse_releases(kReleases);
    const auto offer = choose(rels, v("0.3.0"), std::nullopt);
    REQUIRE(offer);
    CHECK(offer->release.version.str() == "0.4.0");
    CHECK(offer->changelog ==
          "Version 0.4.0\r\nShops read prices.\r\nRoutes jump gaps and climb ledges.\r\n\r\n"
          "Version 0.3.1\r\nFixes\r\nDoors say \xE2\x80\x9Clocked\xE2\x80\x9D.");

    CHECK_FALSE(choose(rels, v("0.4.0"), std::nullopt));       // up to date; the beta isn't offered
    CHECK_FALSE(choose(rels, v("0.3.0"), v("0.4.0")));         // skipped
    CHECK(choose(rels, v("0.3.0"), v("0.3.1")));               // skipped an older one
    CHECK(choose(rels, v("0.4.0-beta.1"), std::nullopt));      // a beta tester gets the release
}

TEST_CASE("update: plain notes") {
    CHECK(plain_notes("# Title\n\nIntro line\n- one\n  two\n* three\n\n  loose") == "Title\r\nIntro line\r\none two\r\nthree\r\nloose");
    CHECK(plain_notes("###\n") == "");
}

TEST_CASE("update: installer checksum from the sums file") {
    const std::string hex(64, 'A');
    const std::string sums = hex + "  PaintedAccess-Setup-0.4.0.exe\n" + std::string(64, 'b') + " *PaintedAccess-0.4.0.zip\n";
    CHECK(installer_name(v("0.4.0")) == "PaintedAccess-Setup-0.4.0.exe");
    CHECK(sha256_for(sums, "PaintedAccess-Setup-0.4.0.exe") == std::string(64, 'a'));
    CHECK(sha256_for(sums, "PaintedAccess-0.4.0.zip") == std::string(64, 'b'));
    CHECK_FALSE(sha256_for(sums, "other.exe"));
    CHECK_FALSE(sha256_for("abc  short.exe", "short.exe"));
}

TEST_CASE("update: state file round trip") {
    State s;
    s.skipped = v("0.4.0");
    s.installing = v("0.5.0");
    s.requested = v("0.6.0");
    const auto back = parse_state(state_text(s));
    CHECK(back.skipped->str() == "0.4.0");
    CHECK(back.installing->str() == "0.5.0");
    CHECK(back.requested->str() == "0.6.0");
    const auto empty = parse_state("# nothing\nskipped = nonsense\n");
    CHECK_FALSE(empty.skipped);
    CHECK_FALSE(empty.installing);
}

TEST_CASE("update: April 1st notes come once a year") {
    State s;
    CHECK(april_fools(2027, 4, 1, s));
    CHECK_FALSE(april_fools(2027, 3, 31, s));
    CHECK_FALSE(april_fools(2027, 4, 2, s));
    CHECK_FALSE(april_fools(2027, 1, 4, s));
    s.april = 2027;
    CHECK_FALSE(april_fools(2027, 4, 1, s));
    s = parse_state(state_text(s));
    REQUIRE(s.april);
    CHECK(*s.april == 2027);
    CHECK(april_fools(2028, 4, 1, s));
}

TEST_CASE("update: helper script quotes paths and relaunches") {
    HelperPlan p;
    p.pid = 42;
    p.installer = "C:\\Users\\O'Brien\\Temp\\PaintedAccess-Setup-0.4.0.exe";
    p.game_root = "D:\\Steam\\steamapps\\common\\Expedition 33";
    p.install_log = "D:\\Steam\\steamapps\\common\\Expedition 33\\Sandfall\\Binaries\\Win64\\paintedaccess-install.log";
    p.relaunch = "steam://rungameid/1903340";
    const auto s = helper_script(p);
    CHECK(s.find("Wait-Process -Id 42\n") != std::string::npos);
    CHECK(s.find("-FilePath 'C:\\Users\\O''Brien\\Temp\\PaintedAccess-Setup-0.4.0.exe'") != std::string::npos);
    CHECK(s.find("/DIR=\"D:\\Steam\\steamapps\\common\\Expedition 33\"") != std::string::npos);
    CHECK(s.find("-Verb RunAs -Wait") != std::string::npos);
    CHECK(s.find("Start-Process 'steam://rungameid/1903340'\n") != std::string::npos);
    p.relaunch = "D:\\Game\\game.exe";
    p.relaunch_args = "-dx12";
    CHECK(helper_script(p).find("Start-Process -FilePath 'D:\\Game\\game.exe' -ArgumentList '-dx12'\n") != std::string::npos);
}

TEST_CASE("update: base64") {
    CHECK(base64("") == "");
    CHECK(base64("f") == "Zg==");
    CHECK(base64("fo") == "Zm8=");
    CHECK(base64("foo") == "Zm9v");
    CHECK(base64("foobar") == "Zm9vYmFy");
    CHECK(base64(std::string_view("\xff\x00", 2)) == "/wA=");
}

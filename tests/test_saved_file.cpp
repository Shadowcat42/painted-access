#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "core/saved_file.h"

using namespace e33::core;
namespace fs = std::filesystem;

namespace {
struct Folder {
    fs::path at = fs::temp_directory_path() / "paintedaccess_test_saved_file";
    Folder() {
        fs::remove_all(at);
        fs::create_directories(at);
    }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(at, ec);
    }
    void write(const fs::path& name, const std::string& text) const { std::ofstream(at / name, std::ios::binary) << text; }
    std::string read(const fs::path& name) const {
        std::ifstream in(at / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
};
}  // namespace

TEST_CASE("saved files: an old one is moved into data, once and whole") {
    const Folder f;
    std::string told;
    f.write("paintedaccess_marks.txt", "a\tb\r\n");
    CHECK(saved_file(f.at, "marks.txt", "paintedaccess_marks.txt", told) == f.at / "data" / "marks.txt");
    CHECK_FALSE(told.empty());
    CHECK(f.read("data/marks.txt") == "a\tb\r\n");
    CHECK_FALSE(fs::exists(f.at / "paintedaccess_marks.txt"));
    CHECK(saved_file(f.at, "marks.txt", "paintedaccess_marks.txt", told) == f.at / "data" / "marks.txt");
    CHECK(told.empty());
}

TEST_CASE("saved files: one already in data is never overwritten") {
    const Folder f;
    std::string told;
    fs::create_directories(f.at / "data");
    f.write("data/marks.txt", "new");
    f.write("paintedaccess_marks.txt", "old");
    CHECK(saved_file(f.at, "marks.txt", "paintedaccess_marks.txt", told) == f.at / "data" / "marks.txt");
    CHECK_FALSE(told.empty());
    CHECK(f.read("data/marks.txt") == "new");
    CHECK(f.read("paintedaccess_marks.txt") == "old");
}

TEST_CASE("saved files: one that can't be moved is used where it is") {
    const Folder f;
    std::string told;
    f.write("data", "a file where the folder should be");
    f.write("paintedaccess_marks.txt", "old");
    CHECK(saved_file(f.at, "marks.txt", "paintedaccess_marks.txt", told) == f.at / "paintedaccess_marks.txt");
    CHECK(f.read("paintedaccess_marks.txt") == "old");
}

TEST_CASE("saved files: with none yet there's a folder to write it in") {
    const Folder f;
    std::string told;
    CHECK(saved_file(f.at, "maps.txt", "", told) == f.at / "data" / "maps.txt");
    CHECK(told.empty());
    CHECK(fs::is_directory(f.at / "data"));
}

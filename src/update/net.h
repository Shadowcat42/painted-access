// HTTP(S) GETs for the updater, over WinHTTP. Redirects are followed (GitHub's release assets
// redirect to its download host). Plain http is refused unless the host is localhost (the
// dev-only test source, see update.cpp).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace e33::update::net {

struct Result {
    bool ok = false;
    int status = 0;      // HTTP status, 0 if the request never got an answer
    std::string error;   // why it failed, for the log and the dialog
};

// The whole body as bytes. `timeout_ms` bounds each step (resolve, connect, send, receive).
Result get(std::string_view url, std::string& body, int timeout_ms);
// Saves the body to `path` (overwritten), and its SHA-256 as lowercase hex in `sha256`.
Result download(std::string_view url, const std::filesystem::path& path, std::string& sha256, int timeout_ms);

}  // namespace e33::update::net

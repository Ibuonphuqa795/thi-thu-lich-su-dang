// Keeps the newest exam downloaded from the website, on top of the copy embedded in the .exe.
//
// A new exam is downloaded in the background into "next" and used from the next launch, so questions
// never change in the middle of an exam. A download that does not start is dropped (see main.cpp).
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>

class ExamStore {
    using Path = std::filesystem::path;

public:
    ExamStore(Path folder, std::string embeddedIndex, std::wstring source)
        : folder_(std::move(folder)), embedded_(std::move(embeddedIndex)), source_(std::move(source)), id_(Fingerprint(embedded_)) {
        std::error_code ignored;
        // A different .exe was installed: its embedded exam may be newer than the old download.
        if (ReadState().first != id_) std::filesystem::remove_all(folder_, ignored);
        std::filesystem::create_directories(folder_, ignored);
        if (std::filesystem::exists(folder_ / "next" / "index.html", ignored)) {
            std::filesystem::remove_all(folder_ / "current", ignored);
            std::filesystem::rename(folder_ / "next", folder_ / "current", ignored);
        }
    }

    bool HasDownload() const {
        std::error_code ignored;
        return std::filesystem::exists(folder_ / "current" / "index.html", ignored);
    }

    std::optional<std::string> Read(const std::string& name) const {
        if (name.find("..") != std::string::npos || name.find_first_of(":\\%") != std::string::npos) return std::nullopt;
        return ReadFile(folder_ / "current" / name);
    }

    void DropDownload() {
        std::error_code ignored;
        std::filesystem::remove_all(folder_ / "current", ignored);
    }

    // Asks the website at launch, then every 6 hours while the app stays open.
    void StartUpdates() {
        std::thread([this] {
            for (;;) {
                try { Update(); } catch (const std::exception&) {}  // offline or half-finished: ask again later
                Sleep(6 * 60 * 60 * 1000);
            }
        }).detach();
    }

private:
    struct Reply { DWORD status = 0; std::string body, etag; };
    struct Handle {
        HINTERNET value;
        explicit Handle(HINTERNET h) : value(h) { if (!h) throw std::runtime_error("winhttp"); }
        ~Handle() { WinHttpCloseHandle(value); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
    };

    void Update() {
        Reply page = Get("index.html", ReadState().second);
        if (page.status != 200) return;
        const std::string end = "</html>";
        const size_t last = page.body.find_last_not_of(" \r\n\t");
        if (page.body.size() < 100000 || page.body.find("lsd-bon-chang") == std::string::npos ||
            last == std::string::npos || last + 1 < end.size() || page.body.compare(last + 1 - end.size(), end.size(), end) != 0) return;

        std::error_code ignored;
        if (page.body != Read("index.html").value_or(embedded_)) {
            const Path fresh = folder_ / "download";
            std::filesystem::remove_all(fresh, ignored);
            WriteFile(fresh / "index.html", page.body);
            for (const std::string& name : VendorFiles(page.body)) {
                Reply file = Get(name, "");
                if (file.status != 200 || file.body.empty()) return;
                WriteFile(fresh / name, file.body);
            }
            std::filesystem::remove_all(folder_ / "next", ignored);
            std::filesystem::rename(fresh, folder_ / "next");
        } else {
            std::filesystem::remove_all(folder_ / "next", ignored);
        }
        WriteFile(folder_ / "state.txt", id_ + "\n" + page.etag);
    }

    static std::set<std::string> VendorFiles(const std::string& page) {
        std::set<std::string> names;
        const std::string mark = "./vendor/";
        for (size_t at = page.find(mark); at != std::string::npos; at = page.find(mark, at + 1)) {
            size_t stop = at + mark.size();
            while (stop < page.size() && (isalnum(static_cast<unsigned char>(page[stop])) || strchr("._-", page[stop]))) ++stop;
            const std::string file = page.substr(at + mark.size(), stop - at - mark.size());
            if (!file.empty() && file[0] != '.' && file.find("..") == std::string::npos) names.insert("vendor/" + file);
        }
        return names;
    }

    Reply Get(const std::string& name, const std::string& etag) const {
        const std::wstring url = source_ + std::wstring(name.begin(), name.end());
        URL_COMPONENTS parts = {sizeof parts};
        wchar_t host[256], path[1024];
        parts.lpszHostName = host;
        parts.dwHostNameLength = ARRAYSIZE(host);
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = ARRAYSIZE(path);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) throw std::runtime_error("url");

        Handle session(WinHttpOpen(L"ThiThuLSD", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
        WinHttpSetTimeouts(session.value, 15000, 15000, 30000, 30000);
        Handle connection(WinHttpConnect(session.value, host, parts.nPort, 0));
        Handle request(WinHttpOpenRequest(connection.value, L"GET", path, nullptr, nullptr, nullptr,
                                          parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
        DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
        const std::wstring header = etag.empty() ? L"" : L"If-None-Match: " + std::wstring(etag.begin(), etag.end());
        if (!WinHttpSendRequest(request.value, header.empty() ? nullptr : header.c_str(), static_cast<DWORD>(header.size()), nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.value, nullptr)) throw std::runtime_error("request");

        Reply reply;
        DWORD size = sizeof reply.status;
        WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &reply.status, &size, nullptr);
        wchar_t tag[256];
        size = sizeof tag;
        if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_ETAG, nullptr, tag, &size, nullptr))
            for (const wchar_t* c = tag; *c; ++c) reply.etag += static_cast<char>(*c);
        DWORD expected = 0;
        size = sizeof expected;
        const bool sized = WinHttpQueryHeaders(request.value, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &expected, &size, nullptr);
        char block[16384];
        for (DWORD got = 1; got;) {
            if (!WinHttpReadData(request.value, block, sizeof block, &got)) throw std::runtime_error("read");
            reply.body.append(block, got);
            if (reply.body.size() > 50u * 1024 * 1024) throw std::runtime_error("too large");
        }
        if (reply.status == 200 && sized && reply.body.size() != expected) throw std::runtime_error("incomplete");
        return reply;
    }

    // First line: the embedded exam these files belong to. Second line: ETag of the newest page seen.
    std::pair<std::string, std::string> ReadState() const {
        const std::string text = ReadFile(folder_ / "state.txt").value_or("");
        const size_t split = text.find('\n');
        return split == std::string::npos ? std::pair{text, std::string()} : std::pair{text.substr(0, split), text.substr(split + 1)};
    }

    static std::optional<std::string> ReadFile(const Path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return std::nullopt;
        return std::string(std::istreambuf_iterator<char>(file), {});
    }

    static void WriteFile(const Path& path, const std::string& data) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();
        if (!file) throw std::runtime_error("write");
    }

    static std::string Fingerprint(const std::string& data) {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned char c : data) hash = (hash ^ c) * 1099511628211ull;
        return std::to_string(hash);
    }

    Path folder_;
    std::string embedded_;
    std::wstring source_;
    std::string id_;
};

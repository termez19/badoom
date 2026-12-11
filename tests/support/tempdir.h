// A fresh temp directory, removed (with its content) when the object dies.
#pragma once

#include <cstdint>
#include <filesystem>
#include <random>
#include <string>

namespace bd::test {

class TempDir {
public:
    // The name is <prefix><random hex>_<counter>; keep the zz_ prefix so a stray one is easy to spot.
    explicit TempDir(const std::string& prefix = "zz_test_") {
        static int counter = 0;
        std::random_device rd;
        const std::uint64_t r = (static_cast<std::uint64_t>(rd()) << 32) ^ rd();
        path_ = std::filesystem::temp_directory_path() / (prefix + toHex(r) + "_" + std::to_string(counter++));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    static std::string toHex(std::uint64_t v) {
        static const char* digits = "0123456789abcdef";
        std::string s;
        for (int i = 60; i >= 0; i -= 4) s.push_back(digits[(v >> i) & 0xf]);
        return s;
    }
    std::filesystem::path path_;
};

}  // namespace bd::test

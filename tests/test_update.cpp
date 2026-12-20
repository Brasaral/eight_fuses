#include <doctest/doctest.h>

#include <string>

#include "update/update.hpp"

using namespace md::update;

TEST_CASE("update: SHA-256 test vectors") {
    CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    std::string million(1'000'000, 'a');
    CHECK(sha256_hex(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // fed in odd pieces
    Sha256 s;
    for (std::size_t i = 0; i < million.size(); i += 777) s.add(million.data() + i, std::min<std::size_t>(777, million.size() - i));
    CHECK(s.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("update: versions") {
    CHECK(parse_version("v1.2.3") == std::array<int, 3>{1, 2, 3});
    CHECK(parse_version("0.10.0") == std::array<int, 3>{0, 10, 0});
    CHECK_FALSE(parse_version("1.2"));
    CHECK_FALSE(parse_version("1.2.3-rc1"));
    CHECK_FALSE(parse_version("x1.2.3"));
    CHECK(is_newer("v0.2.0", "0.1.9"));
    CHECK(is_newer("0.10.0", "0.9.0"));
    CHECK_FALSE(is_newer("v0.1.0", "0.1.0"));
    CHECK_FALSE(is_newer("v0.0.9", "0.1.0"));
    CHECK_FALSE(is_newer("garbage", "0.1.0"));
}

TEST_CASE("update: the latest release and its checksums") {
    const std::string json = R"({"tag_name": "v0.2.0", "draft": false, "prerelease": false, "assets": [
        {"name": "eightfuses-linux-x86_64", "browser_download_url": "https://example.com/l"},
        {"name": "eightfuses-windows-x86_64.exe", "browser_download_url": "https://example.com/w"},
        {"name": "SHA256SUMS", "browser_download_url": "https://example.com/s"}]})";
    const auto r = parse_release(json, "eightfuses-windows-x86_64.exe");
    REQUIRE(r);
    CHECK(r->version == "0.2.0");
    CHECK(r->exe_url == "https://example.com/w");
    CHECK(r->sums_url == "https://example.com/s");
    CHECK_FALSE(parse_release(json, "eightfuses-mac"));
    CHECK_FALSE(parse_release("not json", "eightfuses-linux-x86_64"));
    CHECK_FALSE(parse_release(R"({"tag_name": "v0.3.0", "prerelease": true, "assets": []})", "x"));

    const std::string sums =
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  eightfuses-linux-x86_64\r\n"
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD *eightfuses-windows-x86_64.exe\n";
    CHECK(find_sum(sums, "eightfuses-linux-x86_64") ==
          std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK(find_sum(sums, "eightfuses-windows-x86_64.exe") ==
          std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_FALSE(find_sum(sums, "eightfuses"));
}

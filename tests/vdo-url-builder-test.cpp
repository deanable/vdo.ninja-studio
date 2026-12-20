/*
VDO.Ninja Studio
Copyright (C) 2025 Wednesday Solutions <hello@wednesday.is>

This program is free software; you can redistribute it and/or modify
it under the terms of the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>.
*/

#include <iostream>
#include <string>
#include <type_traits>

#include "core/VdoUrlBuilder.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

// Print any value to a string. std::string and string literals print as-is;
// arithmetic types print via to_string so both sides of a comparison read the
// same way.
template <typename T>
std::string render(const T& value) {
    using U = std::decay_t<T>;
    if constexpr (std::is_same_v<U, std::string> || std::is_convertible_v<U, const char*>) {
        return std::string(value);
    } else {
        return std::to_string(value);
    }
}

template <typename A, typename B>
void expectEqual(const A& actual, const B& expected, const char* what,
                 const char* file = "", int line = 0) {
    ++g_checks;
    if (actual != expected) {
        ++g_failures;
        std::cout << "FAIL: " << what << "\n  expected: " << render(expected)
                  << "\n  actual:   " << render(actual);
        if (file[0]) {
            std::cout << "\n  at " << file << ":" << line;
        }
        std::cout << "\n";
    }
}

void expectTrue(bool condition, const char* what, const char* label = "") {
    if (condition) {
        return;
    }
    ++g_failures;
    std::cout << "FAIL: " << what
              << (label[0] ? " [" : "") << label << (label[0] ? "]" : "")
              << " (expected true)\n";
}

void expectFalse(bool condition, const char* what, const char* label = "") {
    if (!condition) {
        return;
    }
    ++g_failures;
    std::cout << "FAIL: " << what
              << (label[0] ? " [" : "") << label << (label[0] ? "]" : "")
              << " (expected false)\n";
}

void testSanitizeRoomName() {
    expectEqual(vdoUrl::sanitizeRoomName("My Room!"), "My_Room_", "room name sanitizes non-alphanumerics");
    expectEqual(vdoUrl::sanitizeRoomName("abc123"), "abc123", "room name keeps alphanumerics");
    expectEqual(vdoUrl::sanitizeRoomName(""), "", "room name empty stays empty");
    expectEqual(vdoUrl::sanitizeRoomName("a/b c"), "a_b_c", "room name replaces slashes and spaces");
}

void testEncodeQueryValue() {
    expectEqual(vdoUrl::encodeQueryValue("hello"), "hello", "query value keeps safe chars");
    expectEqual(vdoUrl::encodeQueryValue("a b"), "a%20b", "query value encodes space");
    expectEqual(vdoUrl::encodeQueryValue("a&b=c"), "a%26b%3Dc", "query value encodes ampersand and equals");
    expectEqual(vdoUrl::encodeQueryValue("a-b_c.d~e"), "a-b_c.d~e", "query value keeps RFC 3986 unreserved chars");
    expectEqual(vdoUrl::encodeQueryValue("100%"), "100%25", "query value encodes percent");
}

void testNormalizeHostUrl() {
    expectEqual(vdoUrl::normalizeHostUrl("https://vdo.ninja/"), "https://vdo.ninja", "host url strips trailing slash");
    expectEqual(vdoUrl::normalizeHostUrl("https://vdo.ninja///"), "https://vdo.ninja", "host url strips repeated slashes");
    expectEqual(vdoUrl::normalizeHostUrl("vdo.ninja"), "https://vdo.ninja", "host url adds scheme");
    expectEqual(vdoUrl::normalizeHostUrl("http://selfhost.local"), "http://selfhost.local", "host url keeps explicit scheme");
    expectEqual(vdoUrl::normalizeHostUrl("vdo.ninja///"), "https://vdo.ninja", "host url normalizes scheme and slashes");
}

void testBuildDirectorUrl() {
    const std::string url = vdoUrl::buildDirectorUrl("https://vdo.ninja", "My Room!", "secret", "key1");
    expectTrue(url.find("https://vdo.ninja/?director=My_Room_") != std::string::npos, "director url has sanitized room", "dir");
    expectTrue(url.find("&password=secret") != std::string::npos, "director url has password", "dir");
    expectTrue(url.find("&cleanoutput") != std::string::npos, "director url has cleanoutput", "dir");
    expectTrue(url.find("&api=key1") != std::string::npos, "director url has api key", "dir");
    expectTrue(url.find("&slotmode=1&layouts=") != std::string::npos, "director url has layout params", "dir");

    const std::string noKey = vdoUrl::buildDirectorUrl("https://vdo.ninja", "room", "pw", "");
    expectTrue(noKey.find("api=") == std::string::npos, "director url omits api when empty", "dir");
}

void testBuildDirectorUrlWithCodec() {
    const std::string url = vdoUrl::buildDirectorUrl("https://vdo.ninja", "room", "", 2500, "vp9", true);
    expectTrue(url.find("&cleanoutput&bitrate=2500") != std::string::npos, "director codec url has bitrate", "dir");
    expectTrue(url.find("&codec=vp9") != std::string::npos, "director codec url has codec", "dir");

    const std::string noCodec = vdoUrl::buildDirectorUrl("https://vdo.ninja", "room", "", 2500, "", false);
    expectTrue(noCodec.find("&cleanoutput") == std::string::npos, "director url omits cleanoutput when disabled", "dir");
    expectTrue(noCodec.find("&codec=") == std::string::npos, "director url omits codec when empty", "dir");
}

void testBuildSceneUrl() {
    const std::string url = vdoUrl::buildSceneUrl("https://vdo.ninja", "room", "pw", 2000, "vp8", true, 0);
    expectTrue(url.find("/?scene=0&room=room") != std::string::npos, "scene url starts with scene param", "scene");
    expectTrue(url.find("&bitrate=2000") != std::string::npos, "scene url has bitrate", "scene");
    expectTrue(url.find("&codec=vp8") != std::string::npos, "scene url has codec", "scene");

    const std::string scene2 = vdoUrl::buildSceneUrl("https://vdo.ninja", "room", "", 1000, "", true, 2);
    expectTrue(scene2.find("/?scene=2&room=room") != std::string::npos, "scene url honors scene index", "scene");
    expectTrue(scene2.find("&codec=") == std::string::npos, "scene url omits codec when empty", "scene");
}

void testBuildGuestInviteUrl() {
    const std::string url = vdoUrl::buildGuestInviteUrl("https://vdo.ninja", "My Room!", "pw", "Alice", "streamId");
    expectTrue(url.find("/?room=My_Room_") != std::string::npos, "guest url has sanitized room", "guest");
    expectTrue(url.find("&label=Alice") != std::string::npos, "guest url has label", "guest");
    expectTrue(url.find("&push=streamId") != std::string::npos, "guest url has push id", "guest");

    const std::string bare = vdoUrl::buildGuestInviteUrl("https://vdo.ninja", "room", "pw");
    expectTrue(bare.find("&label=") == std::string::npos, "guest url omits label when empty", "guest");
    expectTrue(bare.find("&push=") == std::string::npos, "guest url omits push when empty", "guest");
}

void testBuildSoloViewUrl() {
    const std::string url = vdoUrl::buildSoloViewUrl("https://vdo.ninja", "stream1", "Alice", "room", "pw", 2500, "vp9", true);
    expectTrue(url.find("/?view=stream1&room=room") != std::string::npos, "solo url has view and room", "solo");
    expectTrue(url.find("&solo") != std::string::npos, "solo url has solo flag", "solo");
    expectTrue(url.find("&noaudio") == std::string::npos, "solo url keeps audio by default", "solo");

    const std::string noAudio = vdoUrl::buildSoloViewUrl("https://vdo.ninja", "s", "l", "r", "", 1000, "", false);
    expectTrue(noAudio.find("&noaudio") != std::string::npos, "solo url adds noaudio when disabled", "solo");
    expectTrue(noAudio.find("&password=") == std::string::npos, "solo url omits password when empty", "solo");
}

void testMaskUrlForLog() {
    expectEqual(vdoUrl::maskUrlForLog("https://vdo.ninja/?password=abc&api=xyz"),
                "https://vdo.ninja/?password=***&api=***", "mask hides password and api");
    expectEqual(vdoUrl::maskUrlForLog("https://vdo.ninja/?a=1&password=secret"),
                "https://vdo.ninja/?a=1&password=***", "mask hides trailing password");
    expectEqual(vdoUrl::maskUrlForLog("https://vdo.ninja/?a=1&api=key"),
                "https://vdo.ninja/?a=1&api=***", "mask hides trailing api");
    expectEqual(vdoUrl::maskUrlForLog("https://vdo.ninja/?room=r"),
                "https://vdo.ninja/?room=r", "mask leaves urls without secrets");
}

void testDefaultLayouts() {
    const auto& layouts = vdoUrl::defaultLayouts();
    expectEqual(layouts.size(), 8, "default layouts has 8 entries");
    const std::string json = vdoUrl::defaultLayoutsJson();
    expectTrue(json.front() == '[', "layout json is an array", "layouts");
    expectTrue(json.back() == ']', "layout json closes array", "layouts");
    expectTrue(json.find("\"c\":true") != std::string::npos, "layout json marks cover elements", "layouts");
}

int runTests() {
    testSanitizeRoomName();
    testEncodeQueryValue();
    testNormalizeHostUrl();
    testBuildDirectorUrl();
    testBuildDirectorUrlWithCodec();
    testBuildSceneUrl();
    testBuildGuestInviteUrl();
    testBuildSoloViewUrl();
    testMaskUrlForLog();
    testDefaultLayouts();

    std::cout << (g_failures == 0 ? "OK" : "FAILED") << ": " << g_checks
              << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    return runTests();
}

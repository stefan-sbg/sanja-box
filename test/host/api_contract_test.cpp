// Checks the box's HTTP API (components/http_api over a real Box Core with
// fake ports) against the shared contract in api/contract.json. The mock
// server of the Web App is checked against the same file by
// webapp/test/contract.test.js.

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "cJSON.h"
#include "fake_audio_output.hpp"
#include "fake_bridge.hpp"
#include "fake_firmware.hpp"
#include "fake_playback.hpp"
#include "fake_spotify.hpp"
#include "fakes.hpp"
#include "firmware_image.hpp"
#include "http_api/http_api.hpp"

namespace sanja {
namespace {

using namespace fakes;

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

const cJSON* loadContract() {
    static JsonPtr contract = [] {
        std::ifstream file(SANJA_API_CONTRACT);
        std::stringstream text;
        text << file.rdbuf();
        return JsonPtr(cJSON_Parse(text.str().c_str()));
    }();
    return contract.get();
}

std::vector<int> scenarioIndices() {
    std::vector<int> indices;
    const cJSON* contract = loadContract();
    if (contract == nullptr) return indices;
    const int count = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(contract, "scenarios"));
    for (int i = 0; i < count; ++i) indices.push_back(i);
    return indices;
}

const cJSON* scenario(int index) {
    return cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(loadContract(), "scenarios"), index);
}

std::string stringOf(const cJSON* object, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}

std::string print(const cJSON* json) {
    char* text = cJSON_PrintUnformatted(json);
    std::string result = text != nullptr ? text : "<null>";
    cJSON_free(text);
    return result;
}

// "a=1&b=x%20y" as a JSON object of decoded strings ("+" is a space).
cJSON* queryOf(const std::string& query) {
    const auto decoded = [](const std::string& text) {
        std::string value;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '%' && i + 2 < text.size()) {
                value += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                value += text[i] == '+' ? ' ' : text[i];
            }
        }
        return value;
    };
    cJSON* object = cJSON_CreateObject();
    std::size_t start = 0;
    while (start < query.size()) {
        std::size_t end = query.find('&', start);
        if (end == std::string::npos) end = query.size();
        const std::string pair = query.substr(start, end - start);
        const std::size_t equals = pair.find('=');
        cJSON_AddStringToObject(object, decoded(pair.substr(0, equals)).c_str(),
                                equals == std::string::npos ? "" : decoded(pair.substr(equals + 1)).c_str());
        start = end + 1;
    }
    return object;
}

// Does actual match the expected shape? Reports the first mismatch in why.
bool matches(const cJSON* expected, const cJSON* actual, const std::string& where, std::string& why) {
    if (cJSON_IsString(expected) && expected->valuestring[0] == '$') {
        const std::string type = expected->valuestring;
        const bool ok = (type == "$string" && cJSON_IsString(actual)) ||
                        (type == "$boolean" && cJSON_IsBool(actual)) ||
                        (type == "$number" && cJSON_IsNumber(actual));
        if (!ok) why = where + ": expected " + type + ", got " + print(actual);
        return ok;
    }
    if (cJSON_IsObject(expected)) {
        if (!cJSON_IsObject(actual)) {
            why = where + ": expected an object, got " + print(actual);
            return false;
        }
        if (cJSON_GetArraySize(expected) != cJSON_GetArraySize(actual)) {
            why = where + ": expected keys of " + print(expected) + ", got " + print(actual);
            return false;
        }
        const cJSON* item = nullptr;
        cJSON_ArrayForEach(item, expected) {
            const cJSON* other = cJSON_GetObjectItemCaseSensitive(actual, item->string);
            if (other == nullptr) {
                why = where + ": missing key '" + item->string + "' in " + print(actual);
                return false;
            }
            if (!matches(item, other, where + "." + item->string, why)) return false;
        }
        return true;
    }
    if (cJSON_IsArray(expected)) {
        if (!cJSON_IsArray(actual) || cJSON_GetArraySize(expected) != cJSON_GetArraySize(actual)) {
            why = where + ": expected " + print(expected) + ", got " + print(actual);
            return false;
        }
        for (int i = 0; i < cJSON_GetArraySize(expected); ++i) {
            if (!matches(cJSON_GetArrayItem(expected, i), cJSON_GetArrayItem(actual, i),
                         where + "[" + std::to_string(i) + "]", why)) {
                return false;
            }
        }
        return true;
    }
    if (!cJSON_Compare(expected, actual, true)) {
        why = where + ": expected " + print(expected) + ", got " + print(actual);
        return false;
    }
    return true;
}

// The value of the session cookie a Set-Cookie header sets, if it is one.
std::string sessionCookieValue(const std::string& setCookie) {
    const std::string prefix = "session=";
    if (setCookie.rfind(prefix, 0) != 0) return "";
    return setCookie.substr(prefix.size(), setCookie.find(';') - prefix.size());
}

class ApiContract : public ::testing::TestWithParam<int> {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    FakeSpotifyAccounts spotify;
    FakeSpotifyReceiver receiver;
    FakeSpotifyWebApi webApi;
    FakeBridge bridge;
    // A box with Spotify unless the scenario says "spotify": false (a box
    // built without CONFIG_SANJA_SPOTIFY), and with the Spotify Bridge only
    // if it says "bridge": true (CONFIG_SANJA_SPOTIFY_BRIDGE).
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto, nullptr,
                                withSpotify() ? std::optional<SpotifyPorts>{SpotifyPorts{spotify, receiver, webApi}}
                                              : std::nullopt,
                                withBridge() ? &bridge : nullptr},
                 {}};
    FakeFirmwareSlot firmwareSlot = [] {
        FakeFirmwareSlot slot;
        slot.capacityBytes = 0x400000;  // an OTA slot in partitions.csv
        return slot;
    }();
    FirmwareUpdate firmware{firmwareSlot, "1.0.0"};
    HttpApi api{core, &firmware};
    std::string sessionToken;
    std::string authorizationState;  // of the last authorization URL, for '{state}'

    void SetUp() override { core.handle(Booted{}); }

    bool withSpotify() const {
        return !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(scenario(GetParam()), "spotify"));
    }

    bool withBridge() const {
        return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(scenario(GetParam()), "bridge"));
    }

    static BridgeConnection bridgeConnectionOf(const std::string& state) {
        if (state == "connecting") return BridgeConnection::Connecting;
        if (state == "unreachable") return BridgeConnection::Unreachable;
        if (state == "wrong-code") return BridgeConnection::WrongCode;
        if (state == "incompatible") return BridgeConnection::Incompatible;
        if (state == "not-logged-in") return BridgeConnection::NotLoggedIn;
        if (state == "ready") return BridgeConnection::Ready;
        ADD_FAILURE() << "unknown bridgeConnection state " << state;
        return BridgeConnection::Unreachable;
    }

    // The SD card of the scenario: {"/Bobo": ["01.mp3"]}, parent folders included.
    void fillSd(const cJSON* folders) {
        const cJSON* folder = nullptr;
        cJSON_ArrayForEach(folder, folders) {
            const std::string path = folder->string;
            auto& entries = sd.folders[path];
            const cJSON* name = nullptr;
            cJSON_ArrayForEach(name, folder) entries.push_back(SdEntry{name->valuestring, false});
            for (std::size_t slash = path.rfind('/'); slash != std::string::npos && slash + 1 < path.size();) {
                const std::string parent = slash == 0 ? "/" : path.substr(0, slash);
                const std::string child = path.substr(slash + 1, path.find('/', slash + 1) - slash - 1);
                auto& siblings = sd.folders[parent];
                bool listed = false;
                for (const auto& entry : siblings) listed = listed || entry.name == child;
                if (!listed) siblings.push_back(SdEntry{child, true});
                if (slash == 0) break;
                slash = path.rfind('/', slash - 1);
            }
        }
    }

    static CardUid uidOf(const std::string& hex) {
        std::uint8_t bytes[CardUid::kMaxLength] = {};
        const std::size_t length = std::min(hex.size() / 2, CardUid::kMaxLength);
        for (std::size_t i = 0; i < length; ++i) {
            bytes[i] = static_cast<std::uint8_t>(std::stoi(hex.substr(2 * i, 2), nullptr, 16));
        }
        return CardUid(bytes, length);
    }

    void deliver(const std::string& boxEvent, const cJSON* step) {
        if (boxEvent == "batteryMeasured") {
            const cJSON* millivolts = cJSON_GetObjectItemCaseSensitive(step, "millivolts");
            core.handle(BatteryMeasured{static_cast<std::uint16_t>(millivolts->valueint)});
        } else if (boxEvent == "cardPlaced") {
            core.handle(CardPlaced{uidOf(stringOf(step, "uid"))});
        } else if (boxEvent == "cardRemoved") {
            core.handle(CardRemoved{});
        } else if (boxEvent == "networkConnected") {
            core.handle(NetworkConnected{});
        } else if (boxEvent == "networkConnectFailed") {
            core.handle(NetworkConnectFailed{});
        } else if (boxEvent == "networkDisconnected") {
            core.handle(NetworkDisconnected{});
        } else if (boxEvent == "bridgeConnection") {
            bridge.connection = bridgeConnectionOf(stringOf(step, "state"));
            const cJSON* daysLeft = cJSON_GetObjectItemCaseSensitive(step, "soloistDaysLeft");
            bridge.daysLeft = cJSON_IsNumber(daysLeft) ? std::optional<int>(daysLeft->valueint) : std::nullopt;
        } else if (boxEvent == "sdCardFull") {
            sd.free = 0;
        } else {
            FAIL() << "unknown boxEvent " << boxEvent;
        }
    }

    void send(const cJSON* request, const cJSON* response) {
        HttpRequest httpRequest;
        httpRequest.method = stringOf(request, "method");
        httpRequest.path = stringOf(request, "path");
        const std::size_t placeholder = httpRequest.path.find("{state}");
        if (placeholder != std::string::npos) httpRequest.path.replace(placeholder, 7, authorizationState);
        const std::string session = stringOf(request, "session");
        if (session == "invalid") {
            httpRequest.cookie = "session=ausgedacht";
        } else if (session != "none" && !sessionToken.empty()) {
            httpRequest.cookie = "theme=dunkel; session=" + sessionToken;
        }
        if (const cJSON* body = cJSON_GetObjectItemCaseSensitive(request, "body")) {
            httpRequest.body = print(body);
        } else if (const cJSON* image = cJSON_GetObjectItemCaseSensitive(request, "firmwareImage")) {
            httpRequest.body = firmwareImage(stringOf(image, "project"), stringOf(image, "version"),
                                             cJSON_GetObjectItemCaseSensitive(image, "size")->valueint);
        } else {
            httpRequest.body = stringOf(request, "rawBody");
        }

        // Uploads stream: the API sees only the length first, as on the box,
        // and takes the body from a stream once it has accepted the request.
        HttpResponse actual;
        if (HttpApi::streamsBody(httpRequest.method, httpRequest.path)) {
            const std::string body = std::move(httpRequest.body);
            httpRequest.body.clear();
            httpRequest.contentLength = body.size();
            actual = api.handle(httpRequest);
            if (actual.receiveBody) {
                StringSource source(body, 1436);  // about one TCP segment at a time
                actual = actual.receiveBody(source);
            }
        } else {
            actual = api.handle(httpRequest);
        }

        const int status = cJSON_GetObjectItemCaseSensitive(response, "status")->valueint;
        EXPECT_EQ(actual.status, status);

        const cJSON* body = cJSON_GetObjectItemCaseSensitive(response, "body");
        if (body == nullptr) {
            EXPECT_EQ(actual.body, "");
        } else {
            JsonPtr actualBody(cJSON_Parse(actual.body.c_str()));
            std::string why;
            EXPECT_TRUE(matches(body, actualBody.get(), "body", why)) << why << "\n  raw body: " << actual.body;
            const std::string url = stringOf(actualBody.get(), "url");
            const std::size_t state = url.find("state=");
            if (state != std::string::npos) {
                authorizationState = url.substr(state + 6, url.find('&', state) - state - 6);
            }
        }

        EXPECT_EQ(actual.location, stringOf(response, "location"));

        if (const cJSON* expected = cJSON_GetObjectItemCaseSensitive(response, "authorizationUrl")) {
            JsonPtr actualBody(cJSON_Parse(actual.body.c_str()));
            const std::string url = stringOf(actualBody.get(), "url");
            const std::size_t question = url.find('?');
            EXPECT_EQ(url.substr(0, question), stringOf(expected, "base"));
            JsonPtr query(queryOf(question == std::string::npos ? "" : url.substr(question + 1)));
            std::string why;
            EXPECT_TRUE(matches(cJSON_GetObjectItemCaseSensitive(expected, "query"), query.get(), "query", why)) << why;
        }

        const std::string cookie = stringOf(response, "session");
        if (cookie == "set") {
            const std::string token = sessionCookieValue(actual.setCookie);
            EXPECT_FALSE(token.empty()) << "Set-Cookie: " << actual.setCookie;
            EXPECT_NE(actual.setCookie.find("Max-Age=31536000"), std::string::npos) << actual.setCookie;
            sessionToken = token;
        } else if (cookie == "cleared") {
            EXPECT_EQ(actual.setCookie.rfind("session=;", 0), 0u) << actual.setCookie;
            EXPECT_NE(actual.setCookie.find("Max-Age=0"), std::string::npos) << actual.setCookie;
        } else {
            EXPECT_EQ(actual.setCookie, "");
        }
    }
};

TEST(ApiContractFile, Loads) {
    ASSERT_NE(loadContract(), nullptr) << "could not read " << SANJA_API_CONTRACT;
    EXPECT_GT(scenarioIndices().size(), 0u);
}

TEST_P(ApiContract, Scenario) {
    fillSd(cJSON_GetObjectItemCaseSensitive(scenario(GetParam()), "sd"));
    const cJSON* steps = cJSON_GetObjectItemCaseSensitive(scenario(GetParam()), "steps");
    int number = 0;
    const cJSON* step = nullptr;
    cJSON_ArrayForEach(step, steps) {
        ++number;
        if (const cJSON* boxEvent = cJSON_GetObjectItemCaseSensitive(step, "boxEvent")) {
            deliver(boxEvent->valuestring, step);
            continue;
        }
        const cJSON* request = cJSON_GetObjectItemCaseSensitive(step, "request");
        SCOPED_TRACE("step " + std::to_string(number) + ": " + stringOf(request, "method") + " " +
                     stringOf(request, "path"));
        send(request, cJSON_GetObjectItemCaseSensitive(step, "response"));
    }
}

std::string scenarioName(const ::testing::TestParamInfo<int>& info) {
    std::string name;
    for (char c : stringOf(scenario(info.param), "name")) {
        if (std::isalnum(static_cast<unsigned char>(c))) name += c;
    }
    return std::to_string(info.param) + "_" + name;
}

INSTANTIATE_TEST_SUITE_P(Contract, ApiContract, ::testing::ValuesIn(scenarioIndices()), scenarioName);

}  // namespace
}  // namespace sanja

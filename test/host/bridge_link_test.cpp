// The box's end of the link to the Spotify Bridge (docs/bridge-link.md),
// against the test vectors shared with the bridge service
// (api/bridge-link.json, also checked by bridge/tests/test_vectors.py).

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "bridge_link/box_link.hpp"
#include "bridge_link/frames.hpp"
#include "bridge_link/link_keeper.hpp"
#include "bridge_link/sound_stream.hpp"
#include "cJSON.h"

namespace sanja {
namespace {

const cJSON* vectors(const char* key) {
    struct Deleter {
        void operator()(cJSON* json) const { cJSON_Delete(json); }
    };
    static const std::unique_ptr<cJSON, Deleter> all = [] {
        std::ifstream file(SANJA_BRIDGE_LINK_VECTORS);
        std::stringstream text;
        text << file.rdbuf();
        return std::unique_ptr<cJSON, Deleter>(cJSON_Parse(text.str().c_str()));
    }();
    return cJSON_GetObjectItemCaseSensitive(all.get(), key);
}

std::string text(const cJSON* object, const char* key) {
    return cJSON_GetObjectItemCaseSensitive(object, key)->valuestring;
}

double number(const cJSON* object, const char* key) {
    return cJSON_GetObjectItemCaseSensitive(object, key)->valuedouble;
}

std::string bytes(const std::string& hex) {
    std::string result;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        result += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    return result;
}

std::string hexOf(const std::string& data) {
    static const char* kDigits = "0123456789abcdef";
    std::string hex;
    for (unsigned char c : data) {
        hex += kDigits[c >> 4];
        hex += kDigits[c & 15];
    }
    return hex;
}

void feed(LinkFrameReader& reader, const std::string& data) {
    reader.feed(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
}

// --- Frames ---

TEST(LinkFrames, AreWrittenAsTheBridgeReadsThem) {
    const cJSON* vector = nullptr;
    cJSON_ArrayForEach(vector, vectors("frames")) {
        const LinkFrame frame{static_cast<std::uint8_t>(number(vector, "type")),
                              static_cast<std::uint32_t>(number(vector, "stream")), bytes(text(vector, "payload"))};
        EXPECT_EQ(hexOf(encodeLinkFrame(frame)), text(vector, "bytes")) << text(vector, "name");
    }
}

// All frames of the vectors in one stream of bytes, cut into chunks of every
// size: TCP does not keep frames together.
TEST(LinkFrames, AreReadHoweverTcpSplitsThem) {
    std::string stream;
    const cJSON* vector = nullptr;
    cJSON_ArrayForEach(vector, vectors("frames")) stream += bytes(text(vector, "bytes"));

    for (std::size_t chunk = 1; chunk <= stream.size(); ++chunk) {
        SCOPED_TRACE("chunks of " + std::to_string(chunk));
        LinkFrameReader reader;
        std::vector<LinkFrame> frames;
        for (std::size_t at = 0; at < stream.size(); at += chunk) {
            feed(reader, stream.substr(at, chunk));
            while (auto frame = reader.next()) frames.push_back(*frame);
        }
        ASSERT_EQ(static_cast<int>(frames.size()), cJSON_GetArraySize(vectors("frames")));
        std::size_t i = 0;
        cJSON_ArrayForEach(vector, vectors("frames")) {
            EXPECT_EQ(frames[i].type, number(vector, "type"));
            EXPECT_EQ(frames[i].stream, number(vector, "stream"));
            EXPECT_EQ(hexOf(frames[i].payload), text(vector, "payload"));
            ++i;
        }
        EXPECT_FALSE(reader.broken());
    }
}

TEST(LinkFrames, TooLongOneBreaksTheReaderBeforeItsPayloadArrives) {
    LinkFrameReader reader;
    feed(reader, bytes("1100010000000000"));  // 256 bytes to come: allowed
    EXPECT_FALSE(reader.next());
    EXPECT_FALSE(reader.broken());

    LinkFrameReader strict;
    feed(strict, bytes("1100010100000000"));  // 257
    EXPECT_FALSE(strict.next());
    EXPECT_TRUE(strict.broken());

    LinkFrameReader open;
    open.setMaxPayload(4096);
    feed(open, bytes("1100100100000000"));  // 4097
    EXPECT_FALSE(open.next());
    EXPECT_TRUE(open.broken());
}

// --- One connection ---

class BridgeConnectionLink : public ::testing::Test {
protected:
    const cJSON* shared = vectors("handshake");
    std::uint32_t now = 0xFFFFF000;  // the clock wraps around during the tests
    BoxLink link = makeLink(text(shared, "code"));

    BoxLink makeLink(const std::string& code) {
        LinkNonce nonce;
        const std::string raw = bytes(text(shared, "boxNonce"));
        std::copy(raw.begin(), raw.end(), nonce.begin());
        return BoxLink(code, nonce, now);
    }

    void receive(BoxLink& to, const std::string& hex) {
        const std::string data = bytes(hex);
        to.received(reinterpret_cast<const std::uint8_t*>(data.data()), data.size(), now);
    }

    void open() {
        receive(link, text(shared, "challenge"));
        receive(link, text(shared, "welcome"));
        link.takeOutput();
        ASSERT_TRUE(link.isOpen());
    }

    void control(const std::string& json) {
        receive(link, hexOf(encodeLinkFrame(LinkFrame{kLinkControl, 0, json})));
    }
};

TEST_F(BridgeConnectionLink, ProvesTheCodeAndOpensOnceTheBridgeHasToo) {
    EXPECT_EQ(hexOf(link.takeOutput()), text(shared, "hello"));
    receive(link, text(shared, "challenge"));
    EXPECT_EQ(hexOf(link.takeOutput()), text(shared, "proof"));
    EXPECT_FALSE(link.isOpen());
    receive(link, text(shared, "welcome"));
    EXPECT_TRUE(link.isOpen());
    EXPECT_FALSE(link.end());
    EXPECT_EQ(link.takeOutput(), "");
}

TEST_F(BridgeConnectionLink, BridgeThatCannotProveTheCodeIsNotTrusted) {
    // The proof is right, but for another code than the box has.
    BoxLink other = makeLink("ZZZZZZZZZZZZ");
    receive(other, text(shared, "challenge"));
    receive(other, text(shared, "welcome"));
    EXPECT_FALSE(other.isOpen());
    EXPECT_EQ(other.end(), LinkEnd::WrongCode);

    // One that sends the box's own proof back.
    receive(link, text(shared, "challenge"));
    receive(link, "04" + text(shared, "proof").substr(2));
    EXPECT_FALSE(link.isOpen());
    EXPECT_EQ(link.end(), LinkEnd::WrongCode);

    // One that sends no proof at all.
    BoxLink empty = makeLink(text(shared, "code"));
    receive(empty, text(shared, "challenge"));
    receive(empty, "0400000000000000");
    EXPECT_EQ(empty.end(), LinkEnd::WrongCode);
}

TEST_F(BridgeConnectionLink, WelcomeWithoutAChallengeDoesNotOpen) {
    receive(link, text(shared, "welcome"));
    EXPECT_FALSE(link.isOpen());
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(BridgeConnectionLink, ProvesTheCodeOnlyOncePerConnection) {
    receive(link, text(shared, "challenge"));
    link.takeOutput();
    receive(link, text(shared, "challenge"));
    EXPECT_EQ(link.takeOutput(), "");
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(BridgeConnectionLink, SaysWhyTheBridgeRefused) {
    const LinkEnd expected[] = {LinkEnd::Incompatible, LinkEnd::WrongCode, LinkEnd::TooManyAttempts};
    const cJSON* vector = nullptr;
    cJSON_ArrayForEach(vector, vectors("refusals")) {
        BoxLink refused = makeLink(text(shared, "code"));
        receive(refused, text(vector, "bytes"));
        const int reason = static_cast<int>(number(vector, "reason"));
        EXPECT_EQ(refused.end(), expected[reason - 1]) << text(vector, "name");
        EXPECT_EQ(refused.retryAfterMs(), number(vector, "retryAfterS") * 1000);
    }
}

TEST_F(BridgeConnectionLink, BridgeOfAnotherVersionIsIncompatible) {
    std::string challenge = text(shared, "challenge");
    challenge.replace(24, 2, "02");  // the version byte
    receive(link, challenge);
    EXPECT_EQ(link.end(), LinkEnd::Incompatible);
}

TEST_F(BridgeConnectionLink, SomethingThatIsNotABridgeEndsTheConnection) {
    for (const char* data : {
             "485454502f312e3120343030",          // "HTTP/1.1 400": a frame far too long
             "0200002500000000585858580100",      // no magic, and incomplete
             "0200000500000000534e4a4201",        // a challenge without a nonce
             "0500000000000000",                  // an empty refusal
             "1100000200000000" "7b7d",           // a control message before the handshake
         }) {
        BoxLink strange = makeLink(text(shared, "code"));
        receive(strange, data);
        now += 6000;  // the incomplete one runs into the timeout
        strange.tick(now);
        EXPECT_EQ(strange.end(), LinkEnd::Lost) << data;
    }
}

TEST_F(BridgeConnectionLink, HandshakeHasToFinishWithinFiveSeconds) {
    receive(link, text(shared, "challenge"));
    now += 4900;
    link.tick(now);
    EXPECT_FALSE(link.end());
    now += 200;
    link.tick(now);
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(BridgeConnectionLink, LearnsWhetherTheBridgeIsLoggedInToSpotify) {
    open();
    EXPECT_EQ(link.spotifyLoggedIn(), std::nullopt);
    control(R"({"type":"spotify","loggedIn":false,"later":[1]})");
    EXPECT_EQ(link.spotifyLoggedIn(), false);
    control(R"({"type":"spotify","loggedIn":true})");
    EXPECT_EQ(link.spotifyLoggedIn(), true);
}

TEST_F(BridgeConnectionLink, UnderstandsWhatTheBridgeSaysAboutItself) {
    open();
    const cJSON* vector = nullptr;
    cJSON_ArrayForEach(vector, vectors("spotify")) {
        receive(link, text(vector, "bytes"));
        const cJSON* days = cJSON_GetObjectItemCaseSensitive(vector, "soloistDaysLeft");
        const bool loggedIn = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(vector, "loggedIn"));
        EXPECT_EQ(link.spotifyLoggedIn(), loggedIn) << text(vector, "name");
        EXPECT_EQ(link.soloistDaysLeft(), cJSON_IsNull(days) ? std::nullopt : std::optional<int>(days->valueint))
            << text(vector, "name");
    }
    EXPECT_EQ(cJSON_GetArraySize(vectors("spotify")), 3);
}

TEST_F(BridgeConnectionLink, LearnsHowManyDaysSoloistHasLeft) {
    open();
    EXPECT_EQ(link.soloistDaysLeft(), std::nullopt);
    control(R"({"type":"spotify","loggedIn":false,"soloistDaysLeft":14})");
    EXPECT_EQ(link.soloistDaysLeft(), 14);
    control(R"({"type":"spotify","loggedIn":false,"soloistDaysLeft":0})");
    EXPECT_EQ(link.soloistDaysLeft(), 0);
    control(R"({"type":"spotify","loggedIn":false})");
    EXPECT_EQ(link.soloistDaysLeft(), std::nullopt);
}

TEST_F(BridgeConnectionLink, DaysThatMakeNoSenseAreUnknown) {
    open();
    for (const char* days : {"-1", "\"3\"", "null", "1e30", "4000000000"}) {
        control(std::string(R"({"type":"spotify","loggedIn":true,"soloistDaysLeft":)") + days + "}");
        EXPECT_TRUE(link.isOpen()) << days;
        EXPECT_EQ(link.soloistDaysLeft(), std::nullopt) << days;
    }
}

TEST_F(BridgeConnectionLink, IgnoresWhatALaterBridgeMightSend) {
    open();
    control(R"({"type":"from-a-later-version","loggedIn":true})");
    control(R"({"type":"spotify"})");
    control("[]");
    receive(link, "7f0000010000000900");
    EXPECT_TRUE(link.isOpen());
    EXPECT_EQ(link.spotifyLoggedIn(), std::nullopt);
}

TEST_F(BridgeConnectionLink, BrokenInputEndsTheOpenConnection) {
    open();
    control("{\"type\":");
    EXPECT_FALSE(link.isOpen());
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(BridgeConnectionLink, LongerFramesAreAllowedOnceOpen) {
    open();
    receive(link, "2000100000000001" + std::string(2 * 4096, '0'));
    EXPECT_TRUE(link.isOpen());
    receive(link, "2000100100000001");
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(BridgeConnectionLink, SendsHeartbeatsAndStaysOpenWhileItHearsTheBridge) {
    open();
    int heartbeats = 0;
    for (int second = 0; second < 60; ++second) {
        now += 1000;
        if (second % 5 == 0) receive(link, "1000000000000000");
        link.tick(now);
        const std::string sent = hexOf(link.takeOutput());
        if (sent == "1000000000000000") ++heartbeats;
        else EXPECT_EQ(sent, "");
    }
    EXPECT_EQ(heartbeats, 12);
    EXPECT_TRUE(link.isOpen());
}

TEST_F(BridgeConnectionLink, SilentBridgeIsGivenUpAfterFifteenSeconds) {
    open();
    now += 14900;
    link.tick(now);
    EXPECT_TRUE(link.isOpen());
    now += 200;
    link.tick(now);
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

// --- Sound over the link ---

class SoundOverTheLink : public BridgeConnectionLink {
protected:
    const cJSON* messages = vectors("stream");
    std::vector<std::uint8_t> memory = std::vector<std::uint8_t>(99225 * 4);
    SoundStream sound{memory.data(), 99225};
    std::int16_t pcm[2 * 22050];

    void SetUp() override {
        link.setSoundReceiver(&sound);
        open();
        sound.linkOpened();
    }

    std::string sent() {
        for (const LinkFrame& frame : sound.takeFrames(now, -60)) link.send(frame);
        return hexOf(link.takeOutput());
    }

    void receiveSound(std::uint32_t stream, std::size_t frames) {
        receive(link, hexOf(encodeLinkFrame(LinkFrame{kLinkSound, stream, std::string(frames * 4, 'x')})));
    }
};

TEST_F(SoundOverTheLink, StreamIsAskedForPlayedReportedAndStopped) {
    EXPECT_EQ(sound.start(R"({"type":"tone"})", now), 1u);
    EXPECT_EQ(sent(), text(messages, "tone") + text(messages, "credit"));

    receive(link, text(messages, "track"));
    for (int i = 0; i < 21; ++i) receiveSound(1, 1024);
    receiveSound(1, 546);
    EXPECT_EQ(sound.read(pcm, 22050, 0, now), 22050u);
    sound.read(pcm, 512, 0, now);
    const auto track = sound.nextHeard();
    ASSERT_TRUE(track);
    EXPECT_EQ(track->track.index, 4u);
    EXPECT_EQ(track->track.offsetMs, 30000u);
    EXPECT_EQ(track->track.durationMs, 60000u);
    sent();

    now += 700;
    for (int i = 0; i < 21; ++i) receiveSound(1, 1024);
    receiveSound(1, 546);
    sound.read(pcm, 1, 0, now);
    EXPECT_EQ(sent(), text(messages, "stats"));

    sound.stop(now);
    EXPECT_EQ(sent(), text(messages, "stop"));
    EXPECT_TRUE(link.isOpen());
}

TEST_F(SoundOverTheLink, ContextIsAskedForPausedAndResumed) {
    sound.start(playRequest("spotify:album:4aawyAB9vmqN3uQ7FjRGTy", 4, 30000), now);
    EXPECT_EQ(sent(), text(messages, "play") + text(messages, "credit"));

    sound.pause(now);
    EXPECT_EQ(sent(), text(messages, "pause"));
    sound.pause(now);
    EXPECT_EQ(sent(), "");  // paused already

    sound.resume();
    EXPECT_EQ(sent(), text(messages, "resume"));
    sound.resume();
    EXPECT_EQ(sent(), "");
}

TEST_F(SoundOverTheLink, SkipTellsWhatWasHeardAndDoesNotStopTheContext) {
    sound.start(playRequest("spotify:album:4aawyAB9vmqN3uQ7FjRGTy", 4, 30000), now);
    sent();
    receive(link, text(messages, "track"));
    for (int i = 0; i < 22; ++i) receiveSound(1, 1024);
    EXPECT_EQ(sound.read(pcm, 22050, 0, now), 22050u);
    sound.read(pcm, 1, 0, now);
    sound.nextHeard();
    sent();

    EXPECT_TRUE(sound.skip("next", now));
    EXPECT_EQ(sent(), text(messages, "skip") + hexOf(encodeLinkFrame(LinkFrame{
                                                   kLinkCredit, 2, std::string("\x00\x06\x0e\x64", 4)})));
}

TEST_F(SoundOverTheLink, ContextThatIsLostWhilePausedIsNotAskedForAnyMore) {
    const auto lost = [this](std::uint32_t stream) {
        receive(link, hexOf(encodeLinkFrame(LinkFrame{kLinkControl, stream, R"({"type":"lost"})"})));
    };
    sound.start("{}", now);
    sound.stop(now);
    sound.start("{}", now);
    sent();
    receiveSound(2, 100);
    lost(1);  // about the stream before
    EXPECT_TRUE(sound.isPlaying());

    sound.pause(now);
    sent();
    lost(2);
    sound.resume();
    EXPECT_EQ(sent(), "");
    EXPECT_TRUE(sound.isPlaying());  // what is there already
    EXPECT_TRUE(link.isOpen());

    sound.start("{}", now);
    EXPECT_NE(sent(), "");
    lost(3);
    EXPECT_FALSE(sound.isPlaying());
}

TEST_F(SoundOverTheLink, TakeoverThrowsAwayWhatIsBufferedAndIsToldOnce) {
    const auto takenOver = [this](std::uint32_t stream) {
        const std::string json = R"({"type":"lost","reason":"takeover"})";
        receive(link, hexOf(encodeLinkFrame(LinkFrame{kLinkControl, stream, json})));
    };
    for (const bool paused : {false, true}) {
        const std::uint32_t stream = sound.start("{}", now);
        sent();
        receiveSound(stream, 1000);
        if (paused) sound.pause(now);
        takenOver(stream - 1);  // about the stream before
        EXPECT_FALSE(sound.nextHeard());

        takenOver(stream);
        EXPECT_FALSE(sound.isPlaying());
        EXPECT_EQ(sound.read(pcm, 512, 0, now), 0u);
        const auto marker = sound.nextHeard();
        ASSERT_TRUE(marker);
        EXPECT_TRUE(marker->takenOver);
        EXPECT_FALSE(sound.nextHeard());
        sound.resume();
        EXPECT_FALSE(sound.isPlaying());
    }
    EXPECT_TRUE(link.isOpen());
}

TEST_F(SoundOverTheLink, LostStreamSaysWhetherItWasATakeover) {
    const cJSON* vector = nullptr;
    cJSON_ArrayForEach(vector, vectors("lost")) {
        SoundStream fresh{memory.data(), 99225};
        link.setSoundReceiver(&fresh);
        fresh.linkOpened();
        fresh.start("{}", now);
        EXPECT_TRUE(fresh.canResume());
        receive(link, text(vector, "bytes"));
        EXPECT_FALSE(fresh.canResume()) << text(vector, "name");
        const auto told = fresh.nextHeard();
        EXPECT_EQ(told && told->takenOver, cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(vector, "takenOver")) != 0)
            << text(vector, "name");
    }
    EXPECT_EQ(cJSON_GetArraySize(vectors("lost")), 2);
}

TEST_F(SoundOverTheLink, TakeoverIsForgottenOnceTheBoxStartsAnew) {
    sound.start("{}", now);
    sound.lost(1, true);
    sound.start("{}", now);
    EXPECT_FALSE(sound.nextHeard());
}

TEST_F(SoundOverTheLink, EndArrivesInLineWithTheSound) {
    sound.start("{}", now);
    sent();
    receiveSound(1, 100);
    receive(link, text(messages, "end"));
    EXPECT_EQ(sound.read(pcm, 512, 0, now), 100u);
    EXPECT_FALSE(sound.nextHeard());
    sound.read(pcm, 512, 0, now);
    ASSERT_TRUE(sound.isPlaying() == false);
    EXPECT_TRUE(sound.nextHeard()->end);
}

TEST_F(SoundOverTheLink, SoundTheBoxHasNoRoomForEndsTheConnection) {
    sound.start("{}", now);
    receiveSound(1, 1);  // before any credit
    EXPECT_EQ(link.end(), LinkEnd::Lost);
}

TEST_F(SoundOverTheLink, UnknownMarkersAndFieldsAreIgnored) {
    sound.start("{}", now);
    sent();
    const auto marker = [this](const std::string& json) {
        receive(link, hexOf(encodeLinkFrame(LinkFrame{kLinkMarker, 1, json})));
    };
    marker(R"({"type":"from-a-later-version"})");
    marker("[]");
    marker(R"({"type":"track","index":2,"name":"later"})");  // neither offset nor duration: 0
    marker(R"({"type":"end"})");
    EXPECT_TRUE(link.isOpen());
    sound.read(pcm, 1, 0, now);
    const auto track = sound.nextHeard();
    ASSERT_TRUE(track);
    EXPECT_EQ(track->track.index, 2u);
    EXPECT_EQ(track->track.offsetMs, 0u);
    EXPECT_TRUE(sound.nextHeard()->end);
}

TEST_F(SoundOverTheLink, BrokenMarkersEndTheConnection) {
    for (const char* json : {R"({"type":"track")", "", R"({"type":"track"})", R"({"type":"track","index":-1})",
                             R"({"type":"track","index":"1"})", R"({"type":"track","index":1e30})",
                             R"({"type":"track","index":1,"offsetMs":-5})"}) {
        BoxLink fresh = makeLink(text(shared, "code"));
        fresh.setSoundReceiver(&sound);
        receive(fresh, text(shared, "challenge"));
        receive(fresh, text(shared, "welcome"));
        receive(fresh, hexOf(encodeLinkFrame(LinkFrame{kLinkMarker, 1, json})));
        EXPECT_EQ(fresh.end(), LinkEnd::Lost) << json;
    }
}

TEST_F(SoundOverTheLink, NothingIsSentBeforeTheLinkIsOpen) {
    BoxLink closed = makeLink(text(shared, "code"));
    closed.takeOutput();
    closed.send(LinkFrame{kLinkControl, 1, "{}"});
    EXPECT_EQ(closed.takeOutput(), "");
}

// --- Staying connected ---

class KeepingTheLink : public ::testing::Test {
protected:
    std::uint32_t now = 0xFFFFF000;
    LinkKeeper keeper;

    void SetUp() override { keeper.start(now); }

    // Milliseconds until the next attempt, to the second.
    std::uint32_t wait() const {
        std::uint32_t ms = 0;
        while (!keeper.isDue(now + ms)) ms += 1000;
        return ms;
    }
};

TEST_F(KeepingTheLink, NewCodeIsTriedAtOnce) {
    EXPECT_EQ(wait(), 0u);
    EXPECT_EQ(keeper.status(), BridgeConnection::Connecting);
}

TEST_F(KeepingTheLink, ShowsWhetherTheBridgeIsLoggedInToSpotify) {
    keeper.connected(false);
    EXPECT_EQ(keeper.status(), BridgeConnection::NotLoggedIn);
    keeper.connected(true);
    EXPECT_EQ(keeper.status(), BridgeConnection::Ready);
}

TEST_F(KeepingTheLink, KnowsTheDaysSoloistHasLeftOnlyWhileConnected) {
    EXPECT_EQ(keeper.soloistDaysLeft(), std::nullopt);
    keeper.connected(true, 14);
    EXPECT_EQ(keeper.soloistDaysLeft(), 14);
    keeper.ended(LinkEnd::Lost, 0, now);
    EXPECT_EQ(keeper.soloistDaysLeft(), std::nullopt);
    keeper.connected(false, 0);
    EXPECT_EQ(keeper.soloistDaysLeft(), 0);
    keeper.start(now);  // another bridge
    EXPECT_EQ(keeper.soloistDaysLeft(), std::nullopt);
}

TEST_F(KeepingTheLink, LostConnectionIsMadeAgainByItself) {
    keeper.connected(true);
    keeper.ended(LinkEnd::Lost, 0, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::Connecting);
    EXPECT_EQ(wait(), 1000u);
    now += 1000;
    keeper.ended(LinkEnd::NotFound, 0, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::Unreachable);
    EXPECT_EQ(wait(), 5000u);
    now += 5000;
    keeper.connected(true);
    EXPECT_EQ(keeper.status(), BridgeConnection::Ready);
}

TEST_F(KeepingTheLink, BridgeThatDoesNotFinishTheHandshakeIsUnreachable) {
    keeper.ended(LinkEnd::Lost, 0, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::Unreachable);
    EXPECT_EQ(wait(), 5000u);
}

TEST_F(KeepingTheLink, WrongCodeIsTriedAgainOnlyRarelySoTheBridgeForgetsIt) {
    keeper.ended(LinkEnd::WrongCode, 0, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::WrongCode);
    EXPECT_EQ(wait(), 300000u);
    keeper.start(now);  // the Parent enters another one
    EXPECT_EQ(keeper.status(), BridgeConnection::Connecting);
    EXPECT_EQ(wait(), 0u);
}

TEST_F(KeepingTheLink, WaitsAsLongAsTheBridgeAsksAndKeepsShowingTheSame) {
    keeper.ended(LinkEnd::TooManyAttempts, 4000, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::Connecting);
    EXPECT_EQ(wait(), 4000u);
    keeper.ended(LinkEnd::TooManyAttempts, 0, now);  // never without any pause
    EXPECT_EQ(wait(), 1000u);
    keeper.ended(LinkEnd::TooManyAttempts, 65535000, now);  // nor for hours: anyone can send a refusal
    EXPECT_EQ(wait(), 60000u);
}

TEST_F(KeepingTheLink, IncompatibleBridgeIsAskedAgainInCaseItWasUpdated) {
    keeper.ended(LinkEnd::Incompatible, 0, now);
    EXPECT_EQ(keeper.status(), BridgeConnection::Incompatible);
    EXPECT_EQ(wait(), 60000u);
}

}  // namespace
}  // namespace sanja

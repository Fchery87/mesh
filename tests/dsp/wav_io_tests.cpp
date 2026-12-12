#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "audio_buffer.h"
#include "wav_io.h"

namespace {

void appendU16(std::vector<unsigned char>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<unsigned char>(value & 0xFFu));
    bytes.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
}

void appendU32(std::vector<unsigned char>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<unsigned char>((value >> shift) & 0xFFu));
    }
}

void appendTag(std::vector<unsigned char>& bytes, const char* tag) {
    bytes.insert(bytes.end(), tag, tag + 4);
}

struct WavSpec {
    std::uint16_t format = 3;
    std::uint16_t channels = 2;
    std::uint16_t bits = 32;
    std::uint32_t rate = 48000;
    bool extensible = false;
    bool includeFormat = true;
    bool includeData = true;
    std::size_t truncateBy = 0;
};

std::vector<unsigned char> buildWav(const WavSpec& spec,
                                    const std::vector<unsigned char>& payload) {
    std::vector<unsigned char> chunks;

    if (spec.includeFormat) {
        appendTag(chunks, "fmt ");
        appendU32(chunks, spec.extensible ? 40u : 16u);
        appendU16(chunks, spec.extensible ? 0xFFFEu : spec.format);
        appendU16(chunks, spec.channels);
        appendU32(chunks, spec.rate);
        appendU32(chunks, spec.rate * spec.channels * (spec.bits / 8u));
        appendU16(chunks, static_cast<std::uint16_t>(spec.channels * (spec.bits / 8u)));
        appendU16(chunks, spec.bits);
        if (spec.extensible) {
            appendU16(chunks, 22);          // cbSize
            appendU16(chunks, spec.bits);   // valid bits
            appendU32(chunks, 0);           // channel mask
            appendU16(chunks, spec.format); // sub-format GUID, first two bytes
            const unsigned char guidTail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
            chunks.insert(chunks.end(), guidTail, guidTail + 14);
        }
    }

    if (spec.includeData) {
        appendTag(chunks, "data");
        appendU32(chunks, static_cast<std::uint32_t>(payload.size()));
        chunks.insert(chunks.end(), payload.begin(), payload.end());
    }

    std::vector<unsigned char> file;
    appendTag(file, "RIFF");
    appendU32(file, static_cast<std::uint32_t>(4u + chunks.size()));
    appendTag(file, "WAVE");
    file.insert(file.end(), chunks.begin(), chunks.end());

    if (spec.truncateBy > 0) {
        file.resize(file.size() - spec.truncateBy);
    }
    return file;
}

class TempWav {
public:
    explicit TempWav(const std::vector<unsigned char>& bytes) {
        static std::atomic<int> counter{0};
        const int id = counter.fetch_add(1);
        path_ = std::filesystem::temp_directory_path() /
                ("mesh_wav_test_" + std::to_string(id) + ".wav");
        std::ofstream file(path_, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
    }

    ~TempWav() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    TempWav(const TempWav&) = delete;
    TempWav& operator=(const TempWav&) = delete;

    [[nodiscard]] std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

bool readFails(const std::vector<unsigned char>& bytes, const std::string& expectedSubstring,
               std::string& message) {
    TempWav file(bytes);
    mesh_render::AudioBuffer audio;
    std::string error;
    if (mesh_render::readWav(file.path(), audio, error)) {
        message = "readWav unexpectedly succeeded";
        return false;
    }
    if (error.find(expectedSubstring) == std::string::npos) {
        message = "error '" + error + "' does not contain '" + expectedSubstring + "'";
        return false;
    }
    message = "ok";
    return true;
}

} // namespace

TEST_CASE("writeWav then readWav round-trips float32 samples exactly") {
    mesh_render::AudioBuffer source;
    source.sampleRate = 44100;
    source.channels = 2;
    source.interleaved = {0.5f, -0.25f, 0.0f, -0.0f, 0.125f, -1.0f};

    TempWav file(std::vector<unsigned char>{});
    std::string error;
    REQUIRE(mesh_render::writeWav(file.path(), source, error));

    mesh_render::AudioBuffer decoded;
    REQUIRE(mesh_render::readWav(file.path(), decoded, error));
    CHECK(decoded.sampleRate == 44100);
    CHECK(decoded.channels == 2);
    CHECK(decoded.frames() == 3);
    REQUIRE(decoded.interleaved.size() == source.interleaved.size());
    for (std::size_t i = 0; i < source.interleaved.size(); ++i) {
        REQUIRE(decoded.interleaved[i] == source.interleaved[i]);
    }
}

TEST_CASE("readWav decodes PCM16 and PCM24") {
    WavSpec pcm16;
    pcm16.format = 1;
    pcm16.bits = 16;
    const std::vector<unsigned char> pcm16Data = {0x00, 0x40, 0x00, 0xC0}; // +0.5, -0.5
    TempWav pcm16File(buildWav(pcm16, pcm16Data));

    mesh_render::AudioBuffer audio;
    std::string error;
    REQUIRE(mesh_render::readWav(pcm16File.path(), audio, error));
    REQUIRE(audio.frames() == 1);
    CHECK(*audio.sample(0, 0) == doctest::Approx(0.5f));
    CHECK(*audio.sample(0, 1) == doctest::Approx(-0.5f));

    WavSpec pcm24;
    pcm24.format = 1;
    pcm24.bits = 24;
    const std::vector<unsigned char> pcm24Data = {0x00, 0x00, 0x40, 0x00, 0x00, 0xC0};
    TempWav pcm24File(buildWav(pcm24, pcm24Data));
    REQUIRE(mesh_render::readWav(pcm24File.path(), audio, error));
    REQUIRE(audio.frames() == 1);
    CHECK(*audio.sample(0, 0) == doctest::Approx(0.5f));
    CHECK(*audio.sample(0, 1) == doctest::Approx(-0.5f));
}

TEST_CASE("readWav decodes WAVE_FORMAT_EXTENSIBLE float32") {
    WavSpec extensible;
    extensible.format = 3;
    extensible.bits = 32;
    extensible.extensible = true;
    const float value = 0.25f;
    std::vector<unsigned char> payload(sizeof(float));
    std::memcpy(payload.data(), &value, sizeof(float));
    payload.push_back(0x00); // second channel, 0.0f
    payload.push_back(0x00);
    payload.push_back(0x00);
    payload.push_back(0x00);
    TempWav file(buildWav(extensible, payload));

    mesh_render::AudioBuffer audio;
    std::string error;
    REQUIRE(mesh_render::readWav(file.path(), audio, error));
    REQUIRE(audio.frames() == 1);
    CHECK(*audio.sample(0, 0) == doctest::Approx(0.25f));
    CHECK(*audio.sample(0, 1) == doctest::Approx(0.0f));
}

TEST_CASE("readWav rejects malformed and unsupported files with a clear error") {
    const std::vector<unsigned char> payload(8, 0);

    std::string message;

    // Too small to be a WAV at all.
    REQUIRE(readFails(std::vector<unsigned char>(10, 0), "too small", message));
    INFO(message);
    CHECK(message == "ok");

    // Wrong container magic.
    {
        std::vector<unsigned char> bytes = buildWav(WavSpec{}, payload);
        bytes[0] = 'X';
        REQUIRE(readFails(bytes, "not a RIFF/WAVE", message));
        INFO(message);
    }

    // Missing fmt chunk (data present, so the file is a plausible WAV).
    {
        WavSpec spec;
        spec.includeFormat = false;
        REQUIRE(readFails(buildWav(spec, payload), "missing a fmt chunk", message));
        INFO(message);
    }

    // Missing data chunk.
    {
        WavSpec spec;
        spec.includeData = false;
        REQUIRE(readFails(buildWav(spec, payload), "missing a data chunk", message));
        INFO(message);
    }

    // Three channels.
    {
        WavSpec spec;
        spec.channels = 3;
        REQUIRE(readFails(buildWav(spec, payload), "3 channels", message));
        INFO(message);
    }

    // Out-of-range sample rates (0, below 8 kHz, above 384 kHz, high-bit uint32).
    for (const std::uint32_t badRate : {0u, 4000u, 768000u, 0x80000000u}) {
        WavSpec spec;
        spec.rate = badRate;
        REQUIRE(readFails(buildWav(spec, payload), "outside [8000, 384000]", message));
        INFO(message);
    }

    // 8-bit PCM is unsupported.
    {
        WavSpec spec;
        spec.format = 1;
        spec.bits = 8;
        REQUIRE(readFails(buildWav(spec, payload), "unsupported format", message));
        INFO(message);
    }

    // A chunk that claims more bytes than the file holds.
    {
        WavSpec spec;
        spec.truncateBy = 4;
        REQUIRE(readFails(buildWav(spec, payload), "truncated chunk", message));
        INFO(message);
    }

    // Data chunk that is not a whole number of stereo float frames.
    {
        const std::vector<unsigned char> partial(10, 0);
        REQUIRE(readFails(buildWav(WavSpec{}, partial), "not a whole number of frames", message));
        INFO(message);
    }
}

TEST_CASE("readWav rejects a missing file") {
    mesh_render::AudioBuffer audio;
    std::string error;
    const std::string path =
        (std::filesystem::temp_directory_path() / "mesh_wav_does_not_exist.wav").string();
    REQUIRE_FALSE(mesh_render::readWav(path, audio, error));
    REQUIRE(error.find("cannot open") != std::string::npos);
}

TEST_CASE("writeWav rejects invalid buffers") {
    mesh_render::AudioBuffer audio;
    audio.sampleRate = 48000;
    audio.channels = 0;
    audio.interleaved.clear();
    std::string error;
    REQUIRE_FALSE(mesh_render::writeWav("unused.wav", audio, error));
    REQUIRE(error.find("channel count") != std::string::npos);

    audio.channels = 3;
    audio.interleaved.assign(9, 0.0f);
    REQUIRE_FALSE(mesh_render::writeWav("unused.wav", audio, error));
    REQUIRE(error.find("channel count") != std::string::npos);

    audio.channels = 2;
    audio.interleaved.clear();
    REQUIRE_FALSE(mesh_render::writeWav("unused.wav", audio, error));
    REQUIRE(error.find("no audio frames") != std::string::npos);

    audio.interleaved.assign(4, 0.0f);
    audio.sampleRate = 4000;
    REQUIRE_FALSE(mesh_render::writeWav("unused.wav", audio, error));
    REQUIRE(error.find("[8000, 384000]") != std::string::npos);

    audio.sampleRate = 768000;
    REQUIRE_FALSE(mesh_render::writeWav("unused.wav", audio, error));
    REQUIRE(error.find("[8000, 384000]") != std::string::npos);
}

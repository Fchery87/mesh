#include "wav_io.h"

#include <cstring>
#include <fstream>
#include <limits>

namespace mesh_render {
namespace {

constexpr std::uint16_t kFormatPcm = 1;
constexpr std::uint16_t kFormatFloat = 3;
constexpr std::uint16_t kFormatExtensible = 0xFFFE;

std::uint16_t readU16(const unsigned char* bytes) {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

std::uint32_t readU32(const unsigned char* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

void appendU16(std::vector<unsigned char>& out, std::uint16_t value) {
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
}

void appendU32(std::vector<unsigned char>& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<unsigned char>((value >> shift) & 0xFFu));
    }
}

void appendTag(std::vector<unsigned char>& out, const char* tag) {
    out.insert(out.end(), tag, tag + 4);
}

std::int32_t readS24(const unsigned char* bytes) {
    std::uint32_t value = static_cast<std::uint32_t>(bytes[0]) |
                          (static_cast<std::uint32_t>(bytes[1]) << 8) |
                          (static_cast<std::uint32_t>(bytes[2]) << 16);
    if ((value & 0x800000u) != 0u) {
        value |= 0xFF000000u;
    }
    return static_cast<std::int32_t>(value);
}

bool fail(std::string& error, const std::string& message) {
    error = message;
    return false;
}

} // namespace

bool readWav(const std::string& path, AudioBuffer& out, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return fail(error, "cannot open '" + path + "' (missing or unreadable)");
    }

    const std::streamsize fileSize = file.tellg();
    if (fileSize < 12) {
        return fail(error, "'" + path + "' is too small to be a WAV file");
    }
    if (static_cast<unsigned long long>(fileSize) > kMaxAudioBytes) {
        return fail(error, "'" + path + "' exceeds the 512 MiB safety limit");
    }
    file.seekg(0, std::ios::beg);

    std::vector<unsigned char> bytes(static_cast<std::size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
        return fail(error, "failed reading '" + path + "'");
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        return fail(error, "'" + path + "' is not a RIFF/WAVE file");
    }

    bool haveFormat = false;
    std::uint16_t format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bitsPerSample = 0;
    std::uint32_t sampleRate = 0;
    const unsigned char* data = nullptr;
    std::uint32_t dataBytes = 0;

    std::size_t offset = 12;
    while (offset + 8 <= bytes.size()) {
        const unsigned char* header = bytes.data() + offset;
        const std::uint32_t chunkSize = readU32(header + 4);
        const std::size_t payload = offset + 8;
        if (payload + chunkSize > bytes.size()) {
            return fail(error, "'" + path + "' has a truncated chunk");
        }

        if (std::memcmp(header, "fmt ", 4) == 0) {
            if (chunkSize < 16) {
                return fail(error, "'" + path + "' has a malformed fmt chunk");
            }
            format = readU16(bytes.data() + payload);
            channels = readU16(bytes.data() + payload + 2);
            sampleRate = readU32(bytes.data() + payload + 4);
            bitsPerSample = readU16(bytes.data() + payload + 14);
            if (format == kFormatExtensible) {
                if (chunkSize < 40) {
                    return fail(error, "'" + path + "' has a malformed extensible fmt chunk");
                }
                format = readU16(bytes.data() + payload + 24);
            }
            haveFormat = true;
        } else if (std::memcmp(header, "data", 4) == 0) {
            data = bytes.data() + payload;
            dataBytes = chunkSize;
        }

        offset = payload + chunkSize + (chunkSize & 1u);
    }

    if (!haveFormat) {
        return fail(error, "'" + path + "' is missing a fmt chunk");
    }
    if (data == nullptr) {
        return fail(error, "'" + path + "' is missing a data chunk");
    }
    if (channels < 1 || channels > 2) {
        return fail(error, "'" + path + "' has " + std::to_string(channels) +
                               " channels; Mesh accepts mono or stereo");
    }
    if ((sampleRate < 8000u) || (sampleRate > 384000u)) {
        return fail(error, "'" + path + "' sample rate " + std::to_string(sampleRate) +
                               " Hz is outside [8000, 384000]");
    }
    if (dataBytes > kMaxAudioBytes) {
        return fail(error, "'" + path + "' is larger than the 512 MiB safety limit");
    }

    int bytesPerSample = 0;
    if (format == kFormatFloat && bitsPerSample == 32) {
        bytesPerSample = 4;
    } else if (format == kFormatPcm && bitsPerSample == 16) {
        bytesPerSample = 2;
    } else if (format == kFormatPcm && bitsPerSample == 24) {
        bytesPerSample = 3;
    } else {
        return fail(error, "'" + path + "' uses unsupported format " + std::to_string(format) +
                               "/" + std::to_string(bitsPerSample) +
                               " bits (expected float32, PCM16, or PCM24)");
    }

    const std::size_t frameBytes = static_cast<std::size_t>(bytesPerSample) * channels;
    if ((dataBytes % frameBytes) != 0u) {
        return fail(error, "'" + path + "' has a data chunk that is not a whole number of frames");
    }
    const std::uint32_t frames = dataBytes / static_cast<std::uint32_t>(frameBytes);
    if (frames == 0) {
        return fail(error, "'" + path + "' contains no audio frames");
    }
    const std::uint64_t decodedBytes =
        static_cast<std::uint64_t>(frames) * static_cast<std::uint64_t>(channels) * sizeof(float);
    if (decodedBytes > kMaxAudioBytes) {
        return fail(error, "'" + path + "' decoded float buffer exceeds the 512 MiB safety limit");
    }

    out.sampleRate = static_cast<int>(sampleRate);
    out.channels = static_cast<int>(channels);
    out.interleaved.assign(static_cast<std::size_t>(frames) * channels, 0.0f);

    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (std::uint16_t channel = 0; channel < channels; ++channel) {
            const unsigned char* sample = data + (static_cast<std::size_t>(frame) * frameBytes) +
                                          (static_cast<std::size_t>(channel) * bytesPerSample);
            float value = 0.0f;
            if (bytesPerSample == 4) {
                std::memcpy(&value, sample, sizeof(float));
            } else if (bytesPerSample == 2) {
                value = static_cast<float>(static_cast<std::int16_t>(readU16(sample))) / 32768.0f;
            } else {
                value = static_cast<float>(readS24(sample)) / 8388608.0f;
            }
            out.interleaved[static_cast<std::size_t>(frame) * channels + channel] = value;
        }
    }

    return true;
}

bool writeWav(const std::string& path, const AudioBuffer& in, std::string& error) {
    if (in.channels < 1 || in.channels > 2) {
        return fail(error, "cannot write WAV: channel count must be 1 or 2");
    }
    if ((in.sampleRate < 8000) || (in.sampleRate > 384000)) {
        return fail(error, "cannot write WAV: sample rate must be in [8000, 384000]");
    }
    if (in.frames() <= 0) {
        return fail(error, "cannot write WAV: no audio frames");
    }

    const std::size_t frames = static_cast<std::size_t>(in.frames());
    const std::size_t dataBytes = frames * static_cast<std::size_t>(in.channels) * sizeof(float);
    if (dataBytes > kMaxAudioBytes) {
        return fail(error, "cannot write WAV: audio exceeds the 512 MiB safety limit");
    }

    std::vector<unsigned char> header;
    header.reserve(44);
    appendTag(header, "RIFF");
    appendU32(header, static_cast<std::uint32_t>(36 + dataBytes));
    appendTag(header, "WAVE");
    appendTag(header, "fmt ");
    appendU32(header, 16);
    appendU16(header, kFormatFloat);
    appendU16(header, static_cast<std::uint16_t>(in.channels));
    const std::uint64_t byteRate =
        static_cast<std::uint64_t>(in.sampleRate) * static_cast<std::uint64_t>(in.channels) * 4u;
    appendU32(header, static_cast<std::uint32_t>(in.sampleRate));
    appendU32(header, static_cast<std::uint32_t>(byteRate));
    appendU16(header, static_cast<std::uint16_t>(in.channels * 4));
    appendU16(header, 32);
    appendTag(header, "data");
    appendU32(header, static_cast<std::uint32_t>(dataBytes));

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return fail(error, "cannot create '" + path + "'");
    }
    file.write(reinterpret_cast<const char*>(header.data()),
               static_cast<std::streamsize>(header.size()));
    file.write(reinterpret_cast<const char*>(in.interleaved.data()),
               static_cast<std::streamsize>(dataBytes));
    if (!file) {
        return fail(error, "failed writing '" + path + "'");
    }

    return true;
}

} // namespace mesh_render

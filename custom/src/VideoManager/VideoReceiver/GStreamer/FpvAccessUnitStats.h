/****************************************************************************
 * FPV diagnostics for H.264/H.265 compressed access units.
 ****************************************************************************/

#pragma once

#include <cstddef>
#include <cstdint>

struct FpvAccessUnitStats
{
    enum class Codec { H264, H265 };

    std::uint64_t units = 0;
    std::uint64_t malformed = 0;
    std::uint64_t keyframes = 0;
    std::uint64_t vps = 0, sps = 0, pps = 0;
    std::uint32_t configVps = 0, configSps = 0, configPps = 0;
    std::uint8_t lengthSize = 0;

    // A CAPS event replaces the out-of-band parameter sets. AU totals span
    // one receiver generation, including any renegotiations within it.
    bool setCaps(Codec codec, bool annexB, const std::uint8_t *codecData = nullptr, std::size_t size = 0)
    {
        _codec = codec;
        _annexB = annexB;
        _ready = false;
        configVps = configSps = configPps = lengthSize = 0;
        Counts config;
        if (size == 0) {
            _ready = annexB;
            return _ready;
        }
        if (!codecData) {
            return false;
        }
        if (annexB && codecData[0] == 0) {
            _ready = scanAnnexB(codecData, size, config);
        } else {
            _ready = readConfig(codecData, size, config);
        }
        if (_ready) {
            configVps = config.vps;
            configSps = config.sps;
            configPps = config.pps;
        }
        return _ready;
    }

    bool addAccessUnit(const std::uint8_t *data, std::size_t size)
    {
        if (!_ready) {
            return false;
        }
        Counts sample;
        std::size_t pos = 0;
        bool valid = data && size;
        if (valid && _annexB) {
            valid = scanAnnexB(data, size, sample);
        } else {
            while (valid && pos < size) {
                valid = readNal(data, size, pos, lengthSize, sample);
            }
        }
        if (!valid) {
            ++malformed;
            return false;
        }
        ++units;
        keyframes += sample.key; // One picture may contain multiple IDR slices.
        vps += sample.vps;
        sps += sample.sps;
        pps += sample.pps;
        return true;
    }

private:
    struct Counts {
        std::uint32_t vps = 0, sps = 0, pps = 0;
        bool key = false;
    };
    Codec _codec = Codec::H264;
    bool _annexB = false;
    bool _ready = false;

    // Validate framing and NAL headers. Parameter contents remain opaque.
    bool noteNal(const std::uint8_t *nal, std::size_t size, Counts &out, int expected = -1) const
    {
        const bool avc = _codec == Codec::H264;
        if (size < (avc ? 1u : 2u) || (nal[0] & 0x80) || (!avc && !(nal[1] & 7))) {
            return false;
        }
        const int type = avc ? nal[0] & 31 : (nal[0] >> 1) & 63;
        if (expected >= 0 && type != expected) {
            return false;
        }
        const bool key = avc ? type == 5 : type >= 16 && type <= 21;
        const bool isVps = !avc && type == 32;
        const bool isSps = type == (avc ? 7 : 33);
        const bool isPps = type == (avc ? 8 : 34);
        if ((key || isVps || isSps || isPps) && size == (avc ? 1u : 2u)) {
            return false;
        }
        out.key |= key;
        out.vps += isVps;
        out.sps += isSps;
        out.pps += isPps;
        return true;
    }

    bool scanAnnexB(const std::uint8_t *data, std::size_t size, Counts &out) const
    {
        std::size_t start = 0, zeros = 0;
        for (std::size_t i = 0; i < size; ++i) {
            if (data[i] == 0) {
                ++zeros;
                continue;
            }
            if (data[i] == 1 && zeros >= 2) {
                if (start && !noteNal(data + start, i - zeros - start, out)) {
                    return false;
                }
                start = i + 1;
            } else if (!start) {
                return false;
            }
            zeros = 0;
        }
        return start && noteNal(data + start, size - zeros - start, out);
    }

    bool readNal(const std::uint8_t *data, std::size_t size, std::size_t &pos, unsigned width,
                 Counts &out, int expected = -1) const
    {
        if (size - pos < width) {
            return false;
        }
        std::uint32_t length = 0;
        for (unsigned i = 0; i < width; ++i) {
            length = (length << 8) | data[pos++];
        }
        if (length > size - pos || !noteNal(data + pos, length, out, expected)) {
            return false;
        }
        pos += length;
        return true;
    }

    bool readConfig(const std::uint8_t *data, std::size_t size, Counts &out)
    {
        const bool avc = _codec == Codec::H264;
        if (size < (avc ? 7u : 23u) || data[0] != 1) {
            return false;
        }
        const auto width = (data[avc ? 4 : 21] & 3) + 1;
        std::size_t pos = avc ? 6 : 23;
        // Both avcC and hvcC use 16-bit lengths inside the configuration
        // record, independent of the length width declared for samples.
        const auto array = [&](int type, unsigned count) {
            for (unsigned i = 0; i < count; ++i) {
                if (!readNal(data, size, pos, 2, out, type)) {
                    return false;
                }
            }
            return true;
        };
        if (avc) {
            if (!array(7, data[5] & 31) || pos >= size || !array(8, data[pos++])) {
                return false;
            }
            if (pos < size) { // Optional AVC profile extensions.
                if (size - pos < 4) {
                    return false;
                }
                pos += 3;
                if (!array(13, data[pos++])) {
                    return false;
                }
            }
        } else {
            for (unsigned i = 0; i < data[22]; ++i) {
                if (size - pos < 3) {
                    return false;
                }
                const auto type = data[pos] & 63;
                const auto count = (data[pos + 1] << 8) | data[pos + 2];
                pos += 3;
                if (!array(type, count)) {
                    return false;
                }
            }
        }
        if (pos != size || width == 3) {
            return false;
        }
        lengthSize = _annexB ? 0 : static_cast<std::uint8_t>(width);
        return true;
    }
};

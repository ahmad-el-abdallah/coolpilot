#pragma once

#include <QRandomGenerator>

#include <cstring>
#include <memory>

// What CoolPilot's wipes stamp at the start of every 4 KiB of the file offset they write, so a
// scan of a deleted file can tell "overwritten by CoolPilot" from contents that are still there:
// random data alone looks like any other file. 16 bytes of text, and its complement. The rest of
// each block is random, so nothing about the old contents survives and nothing compresses away.
// The price: anyone who looks can see that the drive was wiped.
constexpr char WIPE_TAG_TEXT[9] = "COOLWIPE";
constexpr int WIPE_TAG_BLOCK = 4096;
constexpr int WIPE_TAG_SIZE = 16;
inline bool hasWipeTag(const char *bytes) {
    for (int i = 0; i < 8; ++i)
        if (bytes[i] != WIPE_TAG_TEXT[i] || char(~bytes[8 + i]) != WIPE_TAG_TEXT[i])
            return false;
    return true;
}

// Random bytes that can be made again for the comparison, from a secret seed
// and the place in the file: xoshiro256++, seeded through splitmix64.
class Noise {
public:
    Noise() { QRandomGenerator::system()->fillRange(m_seed); }

    // `offset` is where the bytes go in the file, which the tags follow; `place` only seeds the noise.
    void fill(quint64 *words, qint64 count, quint64 place) const { fill(words, count, place, place); }
    void fill(quint64 *words, qint64 count, quint64 place, quint64 offset) const {
        quint64 mix = m_seed[0] ^ (place * 0x9E3779B97F4A7C15ULL);
        quint64 s[4];
        for (int i = 0; i < 4; ++i) {
            mix += 0x9E3779B97F4A7C15ULL;
            quint64 z = mix;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            s[i] = (z ^ (z >> 31)) ^ m_seed[i];
        }
        const auto rotate = [](quint64 x, int k) { return (x << k) | (x >> (64 - k)); };
        for (qint64 i = 0; i < count; ++i) {
            words[i] = rotate(s[0] + s[3], 23) + s[0];
            const quint64 t = s[1] << 17;
            s[2] ^= s[0];
            s[3] ^= s[1];
            s[1] ^= s[2];
            s[0] ^= s[3];
            s[2] ^= t;
            s[3] = rotate(s[3], 45);
        }
        // A tag at every 4 KiB boundary of the file; the words that hold it are not random.
        quint64 text = 0;
        memcpy(&text, WIPE_TAG_TEXT, 8);
        for (qint64 i = 0; i + 1 < count; ++i)
            if ((offset + quint64(i) * 8) % WIPE_TAG_BLOCK == 0) {
                words[i] = text;
                words[i + 1] = ~text;
            }
    }

private:
    quint64 m_seed[4];
};

using Buffer = std::unique_ptr<quint64[]>;

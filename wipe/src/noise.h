#pragma once

#include <QRandomGenerator>

#include <memory>

// Random bytes that can be made again for the comparison, from a secret seed
// and the place in the file: xoshiro256++, seeded through splitmix64.
class Noise {
public:
    Noise() { QRandomGenerator::system()->fillRange(m_seed); }

    void fill(quint64 *words, qint64 count, quint64 place) const {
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
    }

private:
    quint64 m_seed[4];
};

using Buffer = std::unique_ptr<quint64[]>;

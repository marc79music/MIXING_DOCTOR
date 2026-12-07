#include "md/Uuid.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <random>

namespace md {

namespace {

int hexCharToNibble(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

constexpr char kHexDigits[] = "0123456789abcdef";

} // namespace

Uuid Uuid::generateV4() {
    thread_local std::mt19937_64 rng([] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }());

    const uint64_t hi = rng();
    const uint64_t lo = rng();

    Uuid out;
    for (std::size_t i = 0; i < 8; ++i) {
        out.bytes[i] = static_cast<uint8_t>((hi >> ((7u - i) * 8u)) & 0xFFu);
        out.bytes[8u + i] = static_cast<uint8_t>((lo >> ((7u - i) * 8u)) & 0xFFu);
    }

    // RFC 4122 version 4 (0100xxxx) and variant 1 (10xxxxxx)
    out.bytes[6] = static_cast<uint8_t>((out.bytes[6] & 0x0Fu) | 0x40u);
    out.bytes[8] = static_cast<uint8_t>((out.bytes[8] & 0x3Fu) | 0x80u);
    return out;
}

Uuid Uuid::fromBytes(const uint8_t (&src)[16]) noexcept {
    Uuid out;
    std::memcpy(out.bytes.data(), src, 16);
    return out;
}

std::optional<Uuid> Uuid::fromString(std::string_view text) {
    if (text.size() != 36) {
        return std::nullopt;
    }
    if (text[8] != '-' || text[13] != '-' || text[18] != '-' || text[23] != '-') {
        return std::nullopt;
    }

    Uuid out;
    std::size_t byteIdx = 0;
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] == '-') {
            ++i;
            continue;
        }
        if (i + 1 >= text.size() || byteIdx >= 16) {
            return std::nullopt;
        }
        const int hi = hexCharToNibble(text[i]);
        const int lo = hexCharToNibble(text[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        out.bytes[byteIdx++] = static_cast<uint8_t>((hi << 4) | lo);
        i += 2;
    }

    if (byteIdx != 16) {
        return std::nullopt;
    }
    return out;
}

bool Uuid::isNull() const noexcept {
    return std::all_of(bytes.begin(), bytes.end(), [](uint8_t b) { return b == 0; });
}

std::string Uuid::toString() const {
    std::string result;
    result.reserve(36);
    for (std::size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            result.push_back('-');
        }
        const uint8_t b = bytes[i];
        result.push_back(kHexDigits[(b >> 4) & 0x0Fu]);
        result.push_back(kHexDigits[b & 0x0Fu]);
    }
    return result;
}

std::string Uuid::toShortHex(std::size_t numHexChars) const {
    const std::size_t clamped = std::min<std::size_t>(numHexChars, 32);
    std::string result;
    result.reserve(clamped);
    for (std::size_t i = 0; i < 16 && result.size() < clamped; ++i) {
        const uint8_t b = bytes[i];
        result.push_back(kHexDigits[(b >> 4) & 0x0Fu]);
        if (result.size() < clamped) {
            result.push_back(kHexDigits[b & 0x0Fu]);
        }
    }
    return result;
}

void Uuid::copyTo(uint8_t (&dst)[16]) const noexcept {
    std::memcpy(dst, bytes.data(), 16);
}

} // namespace md

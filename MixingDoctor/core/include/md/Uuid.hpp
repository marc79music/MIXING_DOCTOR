#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace md {

struct Uuid {
    std::array<uint8_t, 16> bytes{};

    [[nodiscard]] static Uuid generateV4();
    [[nodiscard]] static Uuid fromBytes(const uint8_t (&src)[16]) noexcept;
    [[nodiscard]] static std::optional<Uuid> fromString(std::string_view text);

    [[nodiscard]] bool isNull() const noexcept;
    [[nodiscard]] std::string toString() const;
    [[nodiscard]] std::string toShortHex(std::size_t numHexChars = 8) const;
    void copyTo(uint8_t (&dst)[16]) const noexcept;

    [[nodiscard]] auto operator<=>(const Uuid&) const = default;
};

} // namespace md

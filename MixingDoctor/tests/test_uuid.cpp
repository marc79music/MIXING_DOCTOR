#include "md/Uuid.hpp"
#include "TestHarness.hpp"

#include <iostream>
#include <set>
#include <string>

int main() {
    using md::Uuid;

    Uuid empty{};
    MD_EXPECT_TRUE(empty.isNull());

    std::set<std::string> seen;
    for (int i = 0; i < 10000; ++i) {
        const Uuid id = Uuid::generateV4();
        MD_EXPECT_TRUE(!id.isNull());

        // Check RFC 4122 version 4 and variant bits
        MD_EXPECT_EQ(id.bytes[6] & 0xF0u, 0x40u);
        MD_EXPECT_EQ(id.bytes[8] & 0xC0u, 0x80u);

        const std::string str = id.toString();
        MD_EXPECT_EQ(str.size(), 36u);
        MD_EXPECT_TRUE(seen.insert(str).second);

        const auto parsed = Uuid::fromString(str);
        MD_EXPECT_TRUE(parsed.has_value());
        if (parsed.has_value()) {
            MD_EXPECT_TRUE(*parsed == id);
        }
    }

    const Uuid sample = Uuid::generateV4();
    MD_EXPECT_EQ(sample.toShortHex(8).size(), 8u);
    MD_EXPECT_TRUE(!Uuid::fromString("not-a-uuid").has_value());
    MD_EXPECT_TRUE(!Uuid::fromString("12345678-1234-1234-1234-12345678901z").has_value());

    uint8_t raw[16]{};
    sample.copyTo(raw);
    MD_EXPECT_TRUE(Uuid::fromBytes(raw) == sample);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_uuid\n";
        return 0;
    }
    return 1;
}

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

struct [[gnu::packed]] efi_guid_t
{
    uint32_t time_low;
    uint16_t time_mid;
    uint16_t time_hi_and_version;
    uint8_t clock_seq_hi_and_reserved;
    uint8_t clock_seq_low;
    std::array<uint8_t, 6> node;
    auto operator<=>(const efi_guid_t &right) const = default;
    [[nodiscard]] static constexpr auto from(const std::byte data[16]) noexcept -> efi_guid_t
    {
      return efi_guid_t{
          .time_low = std::to_integer<uint32_t>(data[0]) |
                      std::to_integer<uint32_t>(data[1]) << 8u |
                      std::to_integer<uint32_t>(data[2]) << 16u |
                      std::to_integer<uint32_t>(data[3]) << 24u,
          .time_mid =
              static_cast<uint16_t>(std::to_integer<uint16_t>(data[4]) |
                                    std::to_integer<unsigned>(data[5]) << 8u),
          .time_hi_and_version =
              static_cast<uint16_t>(std::to_integer<uint16_t>(data[6]) |
                                    std::to_integer<unsigned>(data[7]) << 8u),
          .clock_seq_hi_and_reserved = std::to_integer<uint8_t>(data[8]),
          .clock_seq_low             = std::to_integer<uint8_t>(data[9]),
          .node =
              {
                     std::to_integer<uint8_t>(data[10]),
                     std::to_integer<uint8_t>(data[11]),
                     std::to_integer<uint8_t>(data[12]),
                     std::to_integer<uint8_t>(data[13]),
                     std::to_integer<uint8_t>(data[14]),
                     std::to_integer<uint8_t>(data[15]),
                     },
      };
    }
};

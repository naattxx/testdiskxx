/*

    File: fat32.h

    Copyright (C) 2008 Christophe GRENIER <grenier@cgsecurity.org>

    This software is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with this program; if not, write the Free Software Foundation, Inc., 51
    Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

 */
#ifndef _FAT32_H
#define _FAT32_H
#include "src/common.hpp"
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

class fat32_boot_sectors
{
  enum class status : uint8_t
  {
    OK = 0,
    BAD,
    CANNOT_READ,
    OTHER_FAT,
  };
  class raw_bootsector
  {
    friend fat32_boot_sectors;

  private:
    status bootsector_status;
    std::vector<std::string> notes;

  public:
    std::vector<std::byte> bootsector;
    [[nodiscard]] auto status_text() const noexcept -> std::string;
  };

public:
  struct [[nodiscard]] options
  {
    bool has_list, has_original, has_backup, has_repair;
  };
  bool are_identical;
  std::bitset<3> equal_sector;
  raw_bootsector original, backup;

  auto get_options(int *selected) const noexcept -> options;
  [[nodiscard]] auto dump(const std::filesystem::path &path) const noexcept
      -> std::pair<std::string, std::string>;
  static auto scan(disk_t &disk, partition_t &partition, bool verbose)
      -> fat32_boot_sectors;
};

#endif

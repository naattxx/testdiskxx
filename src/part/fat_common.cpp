/*

    File: fat_common.c

    Copyright (C) 1998-2009 Christophe GRENIER <grenier@cgsecurity.org>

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
#include <config.h>

#include <cstring>
#include <ranges>
#include <string>
#include "fat_common.hpp"
#include "src/common.hpp"

auto fat_sector_size(const struct fat_boot_sector *fat_header) -> unsigned int
{
  const unsigned int hi = fat_header->sector_size[1];
  const unsigned int lo = fat_header->sector_size[0];
  /*@ assert 0 <= hi < 1<<8; */
  /*@ assert 0 <= hi<<8 < 1<<16; */
  /*@ assert 0 <= lo < 1<<8; */
  const unsigned int res = (hi << 8u) | lo;
  /*@ assert res <= 65535; */
  return res;
}

auto get_dir_entries(const struct fat_boot_sector *fat_header) -> unsigned int
{
  const unsigned int hi = fat_header->dir_entries[1];
  const unsigned int lo = fat_header->dir_entries[0];
  /*@ assert 0 <= hi < 1<<8; */
  /*@ assert 0 <= hi<<8 < 1<<16; */
  /*@ assert 0 <= lo < 1<<8; */
  const unsigned int res = (hi << 8u) | lo;
  /*@ assert res <= 65535; */
  return res;
}

auto fat_sectors(const struct fat_boot_sector *fat_header) -> unsigned int
{
  const unsigned int hi = fat_header->sectors[1];
  const unsigned int lo = fat_header->sectors[0];
  /*@ assert 0 <= hi < 1<<8; */
  /*@ assert 0 <= hi<<8 < 1<<16; */
  /*@ assert 0 <= lo < 1<<8; */
  const unsigned int res = (hi << 8u) | lo;
  /*@ assert res <= 65535; */
  return res;
}

auto fat_get_cluster_from_entry(const struct msdos_dir_entry *entry)
    -> unsigned int
{
  const unsigned int hi = to_little_endian(entry->starthi);
  const unsigned int lo = to_little_endian(entry->start);
  /*@ assert 0 <= hi < 1<<16; */
  /*@ assert 0 <= hi<<16 < 1<<32; */
  /*@ assert 0 <= lo < 1<<16; */
  return (hi << 16u) | lo;
}

auto is_fat_directory(const unsigned char *buffer) -> bool
{
  return (buffer[0] == '.' && memcmp(buffer, ".          ", 8 + 3) == 0 &&
          memcmp(&buffer[0x20], "..         ", 8 + 3) == 0 &&
          buffer[0xB] != ATTR_EXT && (buffer[0xB] & ATTR_DIR) != 0 &&
          buffer[1 * 0x20 + 0xB] != ATTR_EXT &&
          (buffer[1 * 0x20 + 0xB] & ATTR_DIR) != 0);
}

[[nodiscard]]
auto msdos_dir_slot::wname() const -> std::wstring
{
  constexpr auto merge = [](auto bytes) -> wchar_t {
    return bytes[0] | (static_cast<unsigned>(bytes[1]) << 8u);
  };
  constexpr auto not_end = [](wchar_t c) -> bool { return c != L'\0'; };
  return {std::from_range,
          std::views::concat(name0_4, name5_10, name11_12) |
              std::views::chunk(2) |
              std::views::transform(merge) |
              std::views::take_while(not_end)};
}

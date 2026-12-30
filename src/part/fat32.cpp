/*

    File: fat32.c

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
#include <config.h>

#include "fat.hpp"
#include "fat32.hpp"
#include "src/common.hpp"
#include "src/log.hpp"
#include "src/part/fat_common.hpp"
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <new>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

auto fat32_boot_sectors::get_options(int *selected) const noexcept -> options
{
  if ((original.bootsector_status == status::OK ||
       backup.bootsector_status == status::OK) &&
      !are_identical)
  {
    if (original.bootsector_status == status::OK &&
        backup.bootsector_status == status::OK)
      return {
          .has_list     = true,
          .has_original = true,
          .has_backup   = true,
          .has_repair   = false,
      };
    if (backup.bootsector_status == status::OK)
    {
      *selected = 5;
      return {
          .has_list     = true,
          .has_original = false,
          .has_backup   = true,
          .has_repair   = false,
      };
    }
    *selected = 4;
    return {
        .has_list     = true,
        .has_original = true,
        .has_backup   = false,
        .has_repair   = false,
    };
  }
  if (backup.bootsector_status == status::OK)
    return {
        .has_list     = true,
        .has_original = false,
        .has_backup   = false,
        .has_repair   = true,
    };
  return {
      .has_list     = false,
      .has_original = false,
      .has_backup   = false,
      .has_repair   = false,
  };
}

auto fat32_boot_sectors::dump(const std::filesystem::path &path) const noexcept
    -> std::pair<std::string, std::string>
{
  constexpr const char *original_bootsector_file_name =
      "original_bootsector.dump";
  constexpr const char *backup_bootsector_file_name = "backup_bootsector.dump";
  std::pair<std::string, std::string> result {"SUCCESS", "SUCCESS"};
  std::ofstream original_dump(path / original_bootsector_file_name);
  if (original_dump.is_open())
  {
    log_info("dumping bootsector...");
    try
    {
      std::println(original_dump, "Bootsector");
      for (auto [i, ch] : original.bootsector | std::views::enumerate)
      {
        std::print(original_dump, "{:02X}", std::to_underlying(ch));
        if (i % 16 == 15)
          std::println(original_dump);
      }
    }
    catch (const std::bad_alloc &)
    {
      log_error("bad_alloc: run out of memory");
      result.first = "run out of memory";
    }
    catch (const std::system_error &e)
    {
      log_error("{} error: {}: {}", e.code().category().name(), e.what(),
                e.code().message());
      result.first = "writing failed";
    }
    catch (const std::exception &e)
    {
      log_error("unexpected exception: ", e.what());
      result.first = std::format("exeption thrown: {}", e.what());
    }
  }
  else
  {
    log_warning("failed creating {}", path / original_bootsector_file_name);
    result.first = "file creation failed";
  }

  std::ofstream backup_dump(path / backup_bootsector_file_name);
  if (backup_dump.is_open())
  {
    log_info("dumping backup bootsector...");
    try
    {
      std::println(backup_dump, "Backup boot sector");
      for (auto [i, ch] : original.bootsector | std::views::enumerate)
      {
        std::print(backup_dump, "{:02X}", std::to_underlying(ch));
        if (i % 16 == 15)
          std::println(backup_dump);
      }
    }
    catch (const std::bad_alloc &)
    {
      log_error("bad_alloc: run out of memory");
      result.second = "run out of memory";
    }
    catch (const std::system_error &e)
    {
      log_error("{} error: {}: {}", e.code().category().name(), e.what(),
                e.code().message());
      result.second = "writing failed";
    }
    catch (const std::exception &e)
    {
      log_error("unexpected exception: ", e.what());
      result.second = std::format("exeption thrown: {}", e.what());
    }
  }
  else
  {
    log_warning("failed creating {}", path / backup_bootsector_file_name);
    result.second = "file creation failed";
  }

  return result;
}
auto fat32_boot_sectors::scan(disk_t &disk, partition_t &partition,
                              bool verbose) -> fat32_boot_sectors
{
  fat32_boot_sectors boot_sectors;

  boot_sectors.original.bootsector.resize(3 * disk.geom.sector_size);
  if (std::cmp_not_equal(disk.pread(disk,
                                    boot_sectors.original.bootsector,
                                    partition.part_offset),
                         boot_sectors.original.bootsector.size()))
  {
    boot_sectors.original.bootsector_status = status::CANNOT_READ;
    boot_sectors.original.bootsector.clear();
  }
  if (test_FAT(disk,
               std::start_lifetime_as<struct fat_boot_sector>(
                   boot_sectors.original.bootsector.data()
               ),
               partition, verbose, false, boot_sectors.original.notes) == 0)
  {
    if (partition.upart_type == UP_FAT32)
    {
      boot_sectors.original.bootsector_status = status::OK;
    }
    else
    {
      boot_sectors.original.bootsector_status = status::OTHER_FAT;
    }
  }
  else
  {
    boot_sectors.original.bootsector_status = status::BAD;
  }

  boot_sectors.backup.bootsector.resize(3 * disk.geom.sector_size);
  if (std::cmp_not_equal(disk.pread(disk, boot_sectors.backup.bootsector,
                                    partition.part_offset +
                                        6 * disk.geom.sector_size),
                         boot_sectors.backup.bootsector.size()))
  {
    boot_sectors.backup.bootsector_status = status::CANNOT_READ;
  }
  if (test_FAT(disk,
               std::start_lifetime_as<struct fat_boot_sector>(
                   boot_sectors.backup.bootsector.data()
               ),
               partition, verbose, false, boot_sectors.backup.notes) == 0)
  {
    if (partition.upart_type == UP_FAT32)
    {
      boot_sectors.backup.bootsector_status = status::OK;
    }
    else
    {
      boot_sectors.backup.bootsector_status = status::OTHER_FAT;
    }
  }
  else
  {
    boot_sectors.backup.bootsector_status = status::BAD;
  }

  if ((memcmp(boot_sectors.original.bootsector.data(),
                boot_sectors.backup.bootsector.data(), 0x3E8) == 0) &&
        memcmp(boot_sectors.original.bootsector.data() + 0x3F0,
               boot_sectors.backup.bootsector.data() + 0x3F0,
               0x600 - 0x3F0) == 0)
  {
    boot_sectors.are_identical = true;
    boot_sectors.equal_sector.set();
  }
  else
  {
    if (boot_sectors.backup.bootsector_status == status::OK)
      partition.sb_offset = 6 * disk.geom.sector_size;

    boot_sectors.equal_sector[0] =
        memcmp(boot_sectors.original.bootsector.data(),
               boot_sectors.backup.bootsector.data(), DEFAULT_SECTOR_SIZE) == 0;

    boot_sectors.equal_sector[1] =
        (memcmp(boot_sectors.original.bootsector.data() + disk.geom.sector_size,
                boot_sectors.backup.bootsector.data() + disk.geom.sector_size,
                0x1E8) == 0) &&
        (memcmp(
             boot_sectors.original.bootsector.data() + disk.geom.sector_size + 0x1F0,
             boot_sectors.backup.bootsector.data() + disk.geom.sector_size + 0x1F0,
             DEFAULT_SECTOR_SIZE - 0x1F0
         ) == 0);

    boot_sectors.equal_sector[2] =
        memcmp(boot_sectors.original.bootsector.data() + 2 * disk.geom.sector_size,
               boot_sectors.backup.bootsector.data() + 2 * disk.geom.sector_size,
               DEFAULT_SECTOR_SIZE) == 0;
  }

  return boot_sectors;
}

[[nodiscard]] auto fat32_boot_sectors::raw_bootsector::
    status_text() const noexcept -> std::string
{
  switch (bootsector_status)
  {
    namespace sv = std::views;
    using enum status;
  case OK:
    return sv::concat(sv::single("OK"), notes) | sv::join_with('\n') |
           std::ranges::to<std::string>();
  case BAD:
    return sv::concat(sv::single("BAD"), notes) | sv::join_with('\n') |
           std::ranges::to<std::string>();
  case CANNOT_READ:
    return sv::concat(sv::single("Can't read boot sector."), notes) |
           sv::join_with('\n') | std::ranges::to<std::string>();
  case OTHER_FAT:
    return sv::concat(
               sv::single("OK\n"
                          "Warning: valid FAT bootsector but not a FAT32 one!"),
               notes
           ) |
           sv::join_with('\n') | std::ranges::to<std::string>();
  default:
    std::unreachable();
  }
}

/*

    File: ntfs_adv.c

    Copyright (C) 1998-2007 Christophe GRENIER <grenier@cgsecurity.org>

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
#include <array>
#include <bit>
#include <config.h>

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <memory>
#include <span>
#include <string_view>
#if __has_include(<sys/stat.h>)
#include <sys/stat.h>

#include <utility>
#endif
#include "src/common.hpp"
#include "src/intrf.hpp"
// #include "src/intrfn.hpp"
#include "ntfs.hpp"
#include "ntfs_adv.hpp"
#include "ntfs_struct.hpp"
#include "src/ui/dirpart.hpp"
#include "src/io_redir.hpp"
#include "src/lang.h"
#include "src/log.hpp"
#include "src/log_part.hpp"

#define MAX_INFO_MFT 10
static constexpr int NTFS_SECTOR_SIZE {0x200};

struct info_mft_t
{
  uint64_t sector;
  uint64_t mft_lcn;
  uint64_t mftmirr_lcn;
};

static constexpr auto testdisk_ffs(unsigned int x) -> int;
static auto create_ntfs_boot_sectors(disk_t &disk_car, partition_t &partition,
                                     const unsigned int cluster_size,
                                     const uint64_t mft_lcn,
                                     const uint64_t mftmirr_lcn,
                                     const uint32_t mft_record_size,
                                     const uint32_t index_block_size)
    -> std::expected<std::pair<std::array<std::byte, NTFS_SECTOR_SIZE>,
                               std::array<std::byte, NTFS_SECTOR_SIZE>>,
                     std::string_view>;

#ifdef HAVE_NCURSES
#define INTER_NTFS_X 0
#define INTER_NTFS_Y 23
#define INTER_NTFSBS_X 0
#define INTER_NTFSBS_Y 22

static int ncurses_ntfs_info(const struct ntfs_boot_sector *ntfs_header)
{
  wprintw(stdscr, "filesystem size           %llu\n",
          (long long unsigned)(to_little_endian(ntfs_header->sectors_nbr) + 1));
  wprintw(stdscr, "sectors_per_cluster       %u\n",
          ntfs_header->sectors_per_cluster);
  wprintw(stdscr, "mft_lcn                   %llu\n",
          (long long unsigned int)to_little_endian(ntfs_header->mft_lcn));
  wprintw(stdscr, "mftmirr_lcn               %llu\n",
          (long long unsigned int)to_little_endian(ntfs_header->mftmirr_lcn));
  wprintw(stdscr, "clusters_per_mft_record   %d\n",
          ntfs_header->clusters_per_mft_record);
  wprintw(stdscr, "clusters_per_index_record %d\n",
          ntfs_header->clusters_per_index_record);
  return 0;
}

static int ncurses_ntfs2_info(const struct ntfs_boot_sector *nh1,
                              const struct ntfs_boot_sector *nh2)
{
  wprintw(stdscr, "filesystem size           %llu %llu\n",
          (long long unsigned)(to_little_endian(nh1->sectors_nbr) + 1),
          (long long unsigned)(to_little_endian(nh2->sectors_nbr) + 1));
  wprintw(stdscr, "sectors_per_cluster       %u %u\n", nh1->sectors_per_cluster,
          nh2->sectors_per_cluster);
  wprintw(stdscr, "mft_lcn                   %llu %llu\n",
          (long long unsigned int)to_little_endian(nh1->mft_lcn),
          (long long unsigned int)to_little_endian(nh2->mft_lcn));
  wprintw(stdscr, "mftmirr_lcn               %llu %llu\n",
          (long long unsigned int)to_little_endian(nh1->mftmirr_lcn),
          (long long unsigned int)to_little_endian(nh2->mftmirr_lcn));
  wprintw(stdscr, "clusters_per_mft_record   %d %d\n",
          nh1->clusters_per_mft_record, nh2->clusters_per_mft_record);
  wprintw(stdscr, "clusters_per_index_record %d %d\n",
          nh1->clusters_per_index_record, nh2->clusters_per_index_record);
  return 0;
}

static void ntfs_dump_ncurses(disk_t &disk_car, const partition_t &partition,
                              std::span<std::byte, NTFS_SECTOR_SIZE> orgboot,
                              std::span<std::byte, NTFS_SECTOR_SIZE> newboot)
{
  WINDOW *window = newwin(LINES, COLS, 0, 0); /* full screen */
  keypad(window, TRUE);                       /* Need it to get arrow key */
  aff_copy(window);
  wmove(window, 4, 0);
  wprintw(window, "%s", disk_car->description(disk_car));
  wmove(window, 5, 0);
  aff_part(window, AFF_PART::ORDER | AFF_PART::STATUS, disk_car, partition);
  mvwaddstr(window, 6, 0, "     Rebuild Boot sector           Boot sector");
  dump2(window, newboot.data(), orgboot.data(), NTFS_SECTOR_SIZE);
  delwin(window);
  (void)clearok(stdscr, TRUE);
#ifdef HAVE_TOUCHWIN
  touchwin(stdscr);
#endif
}
#endif

static void ntfs_dump(disk_t &disk_car, const partition_t &partition,
                      std::span<std::byte, NTFS_SECTOR_SIZE> orgboot,
                      std::span<std::byte, NTFS_SECTOR_SIZE> newboot,
                      char **current_cmd)
{
  log_info("     Rebuild Boot sector           Boot sector");
  ; // dump2_log(newboot, orgboot, NTFS_SECTOR_SIZE);
  if (current_cmd == nullptr || *current_cmd == nullptr)
  {
#ifdef HAVE_NCURSES
    ntfs_dump_ncurses(disk_car, partition, orgboot, newboot);
#endif
  }
}

static void ntfs_write_boot_sector(
    disk_t &disk, partition_t &partition,
    std::span<std::byte, NTFS_SECTOR_SIZE> newboot
)
{
  log_info("Write new boot!");
  /* Reset information about backup boot sector */
  partition.sb_offset = 0;
  /* Write boot sector and backup boot sector */
  if (disk.pwrite(disk, newboot, partition.part_offset) !=
      newboot.size())
  {
    ; // display_message("Write error: Can't write new NTFS boot sector\n");
  }
  if (disk.pwrite(disk, newboot,
                  partition.part_offset + partition.part_size -
                      disk.geom.sector_size) != newboot.size())
  {
    ; // display_message("Write error: Can't write new NTFS backup boot
      // sector\n");
  }
  disk.sync(disk);
}

static void ntfs_list(disk_t &disk, const partition_t &partition,
                      std::span<std::byte, NTFS_SECTOR_SIZE> newboot,
                      char **current_cmd, const bool expert)
{
  io_redir_add_redir(disk, partition.part_offset, newboot.size(), 0, newboot.data());
  dir_partition(disk, partition, 0, expert);
  io_redir_del_redir(disk, partition.part_offset);
}

static void menu_write_ntfs_boot_sector_cli(
    disk_t &disk_car, partition_t &partition,
    std::span<std::byte, NTFS_SECTOR_SIZE> orgboot,
    std::span<std::byte, NTFS_SECTOR_SIZE> newboot, char **current_cmd,
    const bool expert
)
{
  const auto *org_ntfs_header =
      std::start_lifetime_as<struct ntfs_boot_sector>(orgboot.data());
  const auto *ntfs_header =
      std::start_lifetime_as<struct ntfs_boot_sector>(newboot.data());
  int no_confirm = 0;
  while (true)
  {
    if (memcmp(newboot.data(), orgboot.data(), NTFS_SECTOR_SIZE) != 0)
    {
      log_ntfs2_info(ntfs_header, org_ntfs_header);
    }
    else
    {
      log_ntfs_info(ntfs_header);
    }
    skip_comma_in_command(current_cmd);
    if (check_command(current_cmd, "list", 4) == 0)
    {
      ntfs_list(disk_car, partition, newboot, current_cmd, expert);
    }
    else if (check_command(current_cmd, "dump", 4) == 0)
    {
      ntfs_dump(disk_car, partition, orgboot, newboot, current_cmd);
    }
    else if (check_command(current_cmd, "noconfirm,", 10) == 0)
    {
      no_confirm = 1;
    }
    else if (check_command(current_cmd, "write", 5) == 0)
    {
      if (no_confirm != 0
#ifdef HAVE_NCURSES
                || ask_confirmation("Write new NTFS boot sector, confirm ? (Y/N)") != 0
#endif
            )
        ntfs_write_boot_sector(disk_car, partition, newboot);
      return;
    }
    else
    {
      log_info("Don't write new NTFS boot sector and backup boot sector!");
      return;
    }
  }
}

#ifdef HAVE_NCURSES
static void menu_write_ntfs_boot_sector_ncurses(disk_t &disk_car,
                                                partition_t &partition,
                                                std::span<std::byte, NTFS_SECTOR_SIZE> orgboot,
                                                std::span<std::byte, NTFS_SECTOR_SIZE> newboot,
                                                const bool expert)
{
  const struct ntfs_boot_sector *org_ntfs_header =
      (const struct ntfs_boot_sector *)orgboot.data();
  const struct ntfs_boot_sector *ntfs_header =
      (const struct ntfs_boot_sector *)newboot.data();
  const struct MenuItem menuSaveBoot[] = {
      {'D', "Dump",  "Dump sector"               },
      {'L', "List",  "List directories and files"},
      {'W', "Write", "Write boot"                },
      {'Q', "Quit",  "Quit this section"         },
      {0,   NULL,    NULL                        }
  };
  while (1)
  {
    const char *options;
    int command;
    aff_copy(stdscr);
    wmove(stdscr, 4, 0);
    wprintw(stdscr, "%s", disk_car->description(disk_car));
    mvwaddstr(stdscr, 5, 0, msg_PART_HEADER_LONG);
    wmove(stdscr, 6, 0);
    aff_part(stdscr, AFF_PART::ORDER | AFF_PART::STATUS, disk_car, partition);
    wmove(stdscr, 8, 0);
    if (memcmp(newboot.data(), orgboot.data(), NTFS_SECTOR_SIZE))
    {
      options = "DLWQ";
      ncurses_ntfs2_info(ntfs_header, org_ntfs_header);
      wprintw(
          stdscr,
          "Extrapolated boot sector and current boot sector are different.\n"
      );
      log_ntfs2_info(ntfs_header, org_ntfs_header);
    }
    else
    {
      options = "DLQ";
      log_ntfs_info(ntfs_header);
      ncurses_ntfs_info(ntfs_header);
      wprintw(
          stdscr,
          "Extrapolated boot sector and current boot sector are identical.\n"
      );
    }
    command =
        wmenuSelect(stdscr, INTER_NTFSBS_Y + 1, INTER_NTFSBS_Y, INTER_NTFSBS_X,
                    menuSaveBoot, 8, options, MENU_HORIZ | MENU_BUTTON, 1);
    switch (command)
    {
    case 'w':
    case 'W':
      if (strchr(options, 'W') != NULL &&
          ask_confirmation("Write new NTFS boot sector, confirm ? (Y/N)") != 0)
        ntfs_write_boot_sector(disk_car, partition, newboot);
      return;
    case 'd':
    case 'D':
      if (strchr(options, 'D') != NULL)
        ntfs_dump(disk_car, partition, orgboot, newboot, NULL);
      break;
    case 'l':
    case 'L':
      ntfs_list(disk_car, partition, newboot, NULL, expert);
      break;
    case 'q':
    case 'Q':
      return;
    }
  }
}
#endif

/* Find partition location using MFT information */
static auto find_partition_location(const disk_t &disk_car,
                                    partition_t &partition,
                                    info_mft_t info_mft[MAX_INFO_MFT],
                                    unsigned int nbr_mft)
{
  unsigned int i;
  unsigned int j;
  int find_partition = 0;
  for (i = 0; i < nbr_mft; i++)
  {
    for (j = i + 1; j < nbr_mft; j++)
    {
      if (info_mft[i].mft_lcn == info_mft[j].mft_lcn &&
          info_mft[i].mftmirr_lcn == info_mft[j].mftmirr_lcn &&
          info_mft[i].mft_lcn != info_mft[i].mftmirr_lcn)
      {
        const uint64_t diff_mft =
            (info_mft[i].mft_lcn > info_mft[i].mftmirr_lcn
                 ? info_mft[i].mft_lcn - info_mft[i].mftmirr_lcn
                 : info_mft[i].mftmirr_lcn - info_mft[i].mft_lcn);
        const uint64_t diff_sector = info_mft[j].sector - info_mft[i].sector;
        if (diff_sector % diff_mft == 0)
        {
          const unsigned int sec_per_cluster = diff_sector / diff_mft;
          const uint64_t tmp                 = partition.part_offset;
          partition.part_offset +=
              (info_mft[i].sector -
               (info_mft[i].mft_lcn < info_mft[i].mftmirr_lcn
                    ? info_mft[i].mft_lcn
                    : info_mft[i].mftmirr_lcn) *
                   sec_per_cluster) *
              disk_car.geom.sector_size;
          if (find_partition == 0)
            log_info("Potential partition:");
          log_partition(disk_car, partition);
          find_partition        = 1;
          partition.part_offset = tmp;
        }
      }
    }
  }
}

static auto create_ntfs_boot_sectors(disk_t &disk_car, partition_t &partition,
                                     const unsigned int cluster_size,
                                     const uint64_t mft_lcn,
                                     const uint64_t mftmirr_lcn,
                                     const uint32_t mft_record_size,
                                     const uint32_t index_block_size)
    -> std::expected<std::pair<std::array<std::byte, NTFS_SECTOR_SIZE>,
                               std::array<std::byte, NTFS_SECTOR_SIZE>>,
                     std::string_view>
{
  std::array<std::byte, NTFS_SECTOR_SIZE> orgboot;
  std::array<std::byte, NTFS_SECTOR_SIZE> newboot;
  auto *org_ntfs_header = std::start_lifetime_as<struct ntfs_boot_sector>(orgboot.data());
  auto *ntfs_header     = std::start_lifetime_as<struct ntfs_boot_sector>(newboot.data());
  if (disk_car.pread(disk_car, orgboot,
                     partition.part_offset) != orgboot.size())
  {
    log_error("create_ntfs_boot_sectors: Can't read boot sector.");
    orgboot.fill(std::byte{0});
  }
  if (cluster_size == 0)
  {
    return std::unexpected("NTFS Bad extrapolation.");
  }
  newboot = orgboot;
  memcpy(ntfs_header->system_id, "NTFS    ", 8);
  ntfs_header->sector_size[0]      = disk_car.geom.sector_size & 0xFF;
  ntfs_header->sector_size[1]      = disk_car.geom.sector_size >> 8;
  ntfs_header->sectors_per_cluster = cluster_size / disk_car.geom.sector_size;
  ntfs_header->reserved            = to_little_endian(0);
  ntfs_header->fats                = 0;
  ntfs_header->dir_entries[0]      = 0;
  ntfs_header->dir_entries[1]      = 0;
  ntfs_header->sectors[0]          = 0;
  ntfs_header->sectors[1]          = 0;
  ntfs_header->media               = 0xF8;
  ntfs_header->fat_length          = to_little_endian(0);
  ntfs_header->secs_track          = to_little_endian(disk_car.geom.sectors_per_head);
  ntfs_header->heads               = to_little_endian(disk_car.geom.heads_per_cylinder);
  /* absolute sector address from the beginning of the disk (!= FAT) */
  ntfs_header->hidden     = to_little_endian(partition.part_offset / disk_car.geom.sector_size);
  ntfs_header->total_sect = to_little_endian(0);
  ntfs_header->sectors_nbr =
      to_little_endian(partition.part_size / disk_car.geom.sector_size - 1);
  ntfs_header->mft_lcn     = to_little_endian(mft_lcn);
  ntfs_header->mftmirr_lcn = to_little_endian(mftmirr_lcn);
  ntfs_header->clusters_per_mft_record =
      (mft_record_size >= cluster_size ? mft_record_size / cluster_size
                                       : -(testdisk_ffs(mft_record_size) - 1));
  ntfs_header->clusters_per_index_record =
      (index_block_size >= cluster_size
           ? index_block_size / cluster_size
           : -(testdisk_ffs(index_block_size) - 1));
  ntfs_header->reserved0[0] = 0;
  ntfs_header->reserved0[1] = 0;
  ntfs_header->reserved0[2] = 0;
  ntfs_header->reserved1[0] = 0;
  ntfs_header->reserved1[1] = 0;
  ntfs_header->reserved1[2] = 0;
  /*
  {
    uint32_t *u;
    uint32_t checksum;
    for (checksum = 0,u=(uint32_t*)ntfs_header; u <
  (uint32_t*)(&ntfs_header->checksum); u++) checksum += NTFS_GETU32(u);
    ntfs_header->checksum=to_little_endian(checksum);
  }
  */
  ntfs_header->checksum = to_little_endian(0);
  ntfs_header->marker   = to_little_endian(0xAA55);
  if (newboot != orgboot)
  {
    log_warning("             New / Current boot sector");
    log_ntfs2_info(ntfs_header, org_ntfs_header);
    log_warning(
        "Extrapolated boot sector and current boot sector are different."
    );
  }
  else
  {
    log_info(
        "Extrapolated boot sector and current boot sector are identical."
    );
  }
  return std::pair{orgboot, newboot};
}

enum class read_mft_info_res : uint8_t {
  OK,
  CANNOT_READ,
  BAD_RECORD,
  INVALID_SECTORS_PER_CLUSTER,
};
static auto read_mft_info(disk_t &disk_car, const partition_t &partition,
                          const uint64_t mft_sector, const int verbose,
                          unsigned int *sectors_per_cluster, uint64_t *mft_lcn,
                          uint64_t *mftmirr_lcn, unsigned int *mft_record_size)
    -> read_mft_info_res
{
  std::array<char, 8 * DEFAULT_SECTOR_SIZE> buffer;
  const auto *record = std::start_lifetime_as<struct ntfs_mft_record>(buffer.data());
  const ntfs_attribnonresident *attr80;
  if (disk_car.pread(disk_car, std::as_writable_bytes(std::span(buffer)),
                     partition.part_offset +
                         mft_sector * disk_car.geom.sector_size) != sizeof(buffer))
  {
    return read_mft_info_res::CANNOT_READ;
  }
  *mft_record_size = to_little_endian(record->bytes_allocated);
  if (*mft_record_size < 42)
  {
    if (verbose > 0)
      log_warning("read_mft_info failed: mft_record_size < 42");
    return read_mft_info_res::BAD_RECORD;
  }
  attr80 = reinterpret_cast<const ntfs_attribnonresident *>(
      ntfs_findattribute(record, 0x80, buffer.data() + sizeof(buffer))
  );
  if (attr80 && attr80->header.bNonResident)
  {
    *mft_lcn = ntfs_get_first_rl_element(attr80, buffer.data() + sizeof(buffer));
  }
  record = std::start_lifetime_as<struct ntfs_mft_record>(buffer.data() +
                                                            (*mft_record_size));
  if (reinterpret_cast<const char *>(record) < buffer.data() ||
      reinterpret_cast<const char *>(record) > buffer.data() + sizeof(buffer))
  {
    if (verbose < 0)
      log_warning("read_mft_info failed: bad record.");
    return read_mft_info_res::BAD_RECORD;
  }
  attr80 = reinterpret_cast<const ntfs_attribnonresident *>(
      ntfs_findattribute(record, 0x80, buffer.data() + sizeof(buffer))
  );
  if (attr80 && attr80->header.bNonResident)
  {
    *mftmirr_lcn = ntfs_get_first_rl_element(attr80, buffer.data() + sizeof(buffer));
  }
  /* Try to divide by the biggest number first */
  if (*mft_lcn < *mftmirr_lcn)
  {
    if (*mftmirr_lcn > 0 && mft_sector % (*mftmirr_lcn) == 0)
    {
      *sectors_per_cluster = mft_sector / (*mftmirr_lcn);
      switch (*sectors_per_cluster)
      {
      case 1:
      case 2:
      case 4:
      case 8:
      case 16:
      case 32:
      case 64:
      case 128:
        return read_mft_info_res::OK;
      default:
        break;
      }
    }
    if (*mft_lcn > 0 && mft_sector % (*mft_lcn) == 0)
    {
      *sectors_per_cluster = mft_sector / (*mft_lcn);
      switch (*sectors_per_cluster)
      {
      case 1:
      case 2:
      case 4:
      case 8:
      case 16:
      case 32:
      case 64:
      case 128:
        return read_mft_info_res::OK;
      default:
        break;
      }
    }
  }
  else
  {
    if (*mft_lcn > 0 && mft_sector % (*mft_lcn) == 0)
    {
      *sectors_per_cluster = mft_sector / (*mft_lcn);
      switch (*sectors_per_cluster)
      {
      case 1:
      case 2:
      case 4:
      case 8:
      case 16:
      case 32:
      case 64:
      case 128:
        return read_mft_info_res::OK;
      default:
        break;
      }
    }
    if (*mftmirr_lcn > 0 && mft_sector % (*mftmirr_lcn) == 0)
    {
      *sectors_per_cluster = mft_sector / (*mftmirr_lcn);
      switch (*sectors_per_cluster)
      {
      case 1:
      case 2:
      case 4:
      case 8:
      case 16:
      case 32:
      case 64:
      case 128:
        return read_mft_info_res::OK;
      default:
        break;
      }
    }
  }
  if (verbose > 0)
  {
    log_warning("read_mft_info failed");
    log_warning("ntfs_find_mft: sectors_per_cluster invalid");
    log_warning("ntfs_find_mft: mft_lcn             {}", *mft_lcn);
    log_warning("ntfs_find_mft: mftmirr_lcn         {}", *mftmirr_lcn);
    log_warning("ntfs_find_mft: mft_record_size     {}\n", *mft_record_size);
  }
  *sectors_per_cluster = 0;
  return read_mft_info_res::INVALID_SECTORS_PER_CLUSTER;
}

auto rebuild_NTFS_BS(disk_t &disk_car, partition_t &partition,
                     const int verbose, const bool expert,
                     char **current_cmd) -> int
{
  uint64_t sector;
  char buffer[8 * DEFAULT_SECTOR_SIZE];
  int ind_stop                     = 0;
  unsigned int sectors_per_cluster = 0;
  uint64_t mft_lcn                 = 0;
  uint64_t mftmirr_lcn             = 0;
  unsigned int mft_record_size     = 1024;
  info_mft_t info_mft[MAX_INFO_MFT];
  unsigned int nbr_mft = 0;
  log_trace(__func__);
#ifdef HAVE_NCURSES
  aff_copy(stdscr);
  wmove(stdscr, 4, 0);
  wprintw(stdscr, "%s", disk_car->description(disk_car));
  mvwaddstr(stdscr, 5, 0, msg_PART_HEADER_LONG);
  wmove(stdscr, 6, 0);
  aff_part(stdscr, AFF_PART::ORDER | AFF_PART::STATUS, disk_car, partition);
  wmove(stdscr, 22, 0);
  wattrset(stdscr, A_REVERSE);
  waddstr(stdscr, "  Stop  ");
  wattroff(stdscr, A_REVERSE);
#endif
  /* try to find MFT Backup first */
  for (sector = (partition.part_size / disk_car.geom.sector_size / 2 > 20
                     ? partition.part_size / disk_car.geom.sector_size / 2 - 20
                     : 1);
       sector < partition.part_size / disk_car.geom.sector_size &&
       sector <= partition.part_size / disk_car.geom.sector_size / 2 + 20 &&
       ind_stop == 0;
       sector++)
  {
    if (disk_car.pread(
            disk_car,
            std::as_writable_bytes(std::span<char, 0x400>(buffer, 0x400)),
            partition.part_offset +
                sector * static_cast<uint64_t>(disk_car.geom.sector_size)
        ) == 0x400)
    {
      const auto *record =
          std::start_lifetime_as<struct ntfs_mft_record>(&buffer);
      if (memcmp(buffer, "FILE", 4) == 0 &&
          to_little_endian(record->attrs_offset) % 8 == 0 &&
          to_little_endian(record->attrs_offset) >= 42 &&
          to_little_endian(record->flags) == 1) /* MFT_RECORD_IN_USE */
      {
        const ntfs_attribheader *attr30;
        int res = 0;
        attr30  = ntfs_findattribute(record, 0x30, buffer + 0x400);
        if (attr30 && attr30->bNonResident == 0)
        {
          const auto *file_name_attr =
              reinterpret_cast<const TD_FILE_NAME_ATTR *>(ntfs_getattributedata(
                  reinterpret_cast<const ntfs_attribresident *>(attr30),
                  buffer + 0x400
              ));
          if (file_name_attr != nullptr &&
              file_name_attr->file_name_length == 4 &&
              reinterpret_cast<const char *>(&file_name_attr->file_name[0]) +
                      8 <=
                  buffer + 0x400 &&
              memcmp(file_name_attr->file_name, "$\0M\0F\0T\0", 8) == 0)
            res = 1;
        }
        if (res == 1)
        {
          log_info("mft at {}", sector);
          read_mft_info_res res =
              read_mft_info(disk_car, partition, sector, verbose,
                            &sectors_per_cluster, &mft_lcn, &mftmirr_lcn,
                            &mft_record_size);
          if (res == read_mft_info_res::OK)
          {
            log_info("ntfs_find_mft: mft_lcn             {}", mft_lcn);
            log_info("ntfs_find_mft: mftmirr_lcn         {}", mftmirr_lcn);
            if (!expert
#ifdef HAVE_NCURSES
                            ||
                            ask_confirmation("Use MFT from %llu, confirm ? (Y/N)", (long long unsigned int)mft_lcn) != 0
#endif
                        )
              ind_stop = 1;
          }
          else if (res == read_mft_info_res::CANNOT_READ) {
            ; // display_message("NTFS: Can't read mft_sector\n");
          }
          else if (res == read_mft_info_res::INVALID_SECTORS_PER_CLUSTER)
          {
            if (nbr_mft < MAX_INFO_MFT)
            {
              info_mft[nbr_mft].sector      = sector;
              info_mft[nbr_mft].mft_lcn     = mft_lcn;
              info_mft[nbr_mft].mftmirr_lcn = mftmirr_lcn;
              nbr_mft++;
            }
          }
        }
      }
    }
  }
  for (sector = 1;
       (sector < partition.part_size / disk_car.geom.sector_size) && (ind_stop == 0);
       sector++)
  {
#ifdef HAVE_NCURSES
    if ((sector & 0xffff) == 0)
    {
      wmove(stdscr, 9, 0);
      wclrtoeol(stdscr);
      wprintw(stdscr, "Search mft %10llu/%llu", (long long unsigned)sector,
              (long long unsigned)(partition.part_size /
                                   disk_car->sector_size));
      wrefresh(stdscr);
      if (check_enter_key_or_s(stdscr))
      {
        log_info("Search mft stopped: {:10}/{}", sector,
                 partition.part_size / disk_car->sector_size);
        ind_stop = 1;
      }
    }
#endif
    if (disk_car.pread(
            disk_car,
            std::as_writable_bytes(std::span<char, 0x400>(buffer, 0x400)),
            partition.part_offset +
                sector * static_cast<uint64_t>(disk_car.geom.sector_size)
        ) == 0x400)
    {
      const auto *record =
          std::start_lifetime_as<struct ntfs_mft_record>(&buffer);
      if (memcmp(buffer, "FILE", 4) == 0 &&
          to_little_endian(record->attrs_offset) % 8 == 0 &&
          to_little_endian(record->attrs_offset) >= 42 &&
          to_little_endian(record->flags) == 1) /* MFT_RECORD_IN_USE */
      {
        const ntfs_attribheader *attr30;
        int res = 0;
        attr30  = ntfs_findattribute(record, 0x30, buffer + 0x400);
        if (attr30 && attr30->bNonResident == 0)
        {
          const auto *file_name_attr =
              reinterpret_cast<const TD_FILE_NAME_ATTR *>(ntfs_getattributedata(
                  reinterpret_cast<const ntfs_attribresident *>(attr30),
                  buffer + 0x400
              ));
          if (file_name_attr != nullptr &&
              file_name_attr->file_name_length == 4 &&
              reinterpret_cast<const char *>(&file_name_attr->file_name[0]) +
                      8 <=
                  buffer + 0x400 &&
              memcmp(file_name_attr->file_name, "$\0M\0F\0T\0", 8) == 0)
            res = 1;
        }
        if (res == 1)
        {
          log_info("mft at {}", sector);
          read_mft_info_res res =
              read_mft_info(disk_car, partition, sector, verbose,
                            &sectors_per_cluster, &mft_lcn, &mftmirr_lcn,
                            &mft_record_size);
          if (res == read_mft_info_res::OK)
          {
            log_info("ntfs_find_mft: mft_lcn             {}", mft_lcn);
            log_info("ntfs_find_mft: mftmirr_lcn         {}", mftmirr_lcn);
            if (!expert
#ifdef HAVE_NCURSES
                            ||
                            ask_confirmation("Use MFT from %llu, confirm ? (Y/N)", (long long unsigned int)mft_lcn) != 0
#endif
                        )
              ind_stop = 1;
          }
          else if (res == read_mft_info_res::CANNOT_READ) {
            ; // display_message("NTFS: Can't read mft_sector\n");
          }
          else if (res == read_mft_info_res::INVALID_SECTORS_PER_CLUSTER)
          {
            if (nbr_mft < MAX_INFO_MFT)
            {
              info_mft[nbr_mft].sector      = sector;
              info_mft[nbr_mft].mft_lcn     = mft_lcn;
              info_mft[nbr_mft].mftmirr_lcn = mftmirr_lcn;
              nbr_mft++;
            }
          }
        }
      }
    }
  }
  find_partition_location(disk_car, partition, info_mft, nbr_mft);
#ifdef HAVE_NCURSES
  if (expert)
  {
    wmove(stdscr, INTER_NTFS_Y, INTER_NTFS_X);
    sectors_per_cluster =
        ask_number(sectors_per_cluster, 0, 512, "Sectors per cluster ");
    wmove(stdscr, INTER_NTFS_Y, INTER_NTFS_X);
    mft_lcn = ask_number(mft_lcn, 0, 0, "MFT LCN ");
    wmove(stdscr, INTER_NTFS_Y, INTER_NTFS_X);
    mftmirr_lcn = ask_number(mftmirr_lcn, 0, 0, "MFTMIRR LCN ");
    wmove(stdscr, INTER_NTFS_Y, INTER_NTFS_X);
    mft_record_size =
        ask_number(mft_record_size, 42, 4096, " mft record size ");
  }
#endif
  /* TODO
   * read_mft_info(partition,sector,*sectors_per_cluster,*mft_lcn,*mftmirr_lcn,*mft_record_size);
   */
  if (sectors_per_cluster > 0 && mft_record_size >= 42 &&
      mft_record_size <= sizeof(buffer))
  {
    // 0x90 AT_INDEX_ROOT
    const ntfs_attribheader *attr90;
    unsigned int index_block_size = 4096;
    log_info("ntfs_find_mft: sectors_per_cluster {}", sectors_per_cluster);
    log_info("ntfs_find_mft: mft_lcn             {}", mft_lcn);
    log_info("ntfs_find_mft: mftmirr_lcn         {}", mftmirr_lcn);
    log_info("ntfs_find_mft: mft_record_size     {} bytes", mft_record_size);
    /* Read "root directory" in MFT */
    if (std::cmp_not_equal(
            disk_car.pread(
                disk_car,
                std::as_writable_bytes(std::span(buffer, mft_record_size)),
                partition.part_offset +
                    mft_lcn * sectors_per_cluster * disk_car.geom.sector_size +
                    5 * static_cast<uint64_t>(mft_record_size)
            ),
            mft_record_size
        ))
    {
      ; // display_message("NTFS Can't read \"root directory\" in MFT\n");
      return 1;
    }
    attr90 =
        ntfs_findattribute(reinterpret_cast<const ntfs_recordheader *>(buffer),
                           0x90, buffer + mft_record_size);
    if (attr90 && attr90->bNonResident == 0)
    {
      const auto *index_root =
          reinterpret_cast<const TD_INDEX_ROOT *>(ntfs_getattributedata(
              reinterpret_cast<const ntfs_attribresident *>(attr90),
              buffer + mft_record_size
          ));
      if (index_root)
        index_block_size = to_little_endian(index_root->index_block_size);
    }
    if (index_block_size % 512 != 0 || index_block_size == 0)
      index_block_size = 4096;
    log_info("ntfs_find_mft: index_block_size    {}", index_block_size);
    auto expected_bootsectors = create_ntfs_boot_sectors(disk_car, partition,
                            sectors_per_cluster * disk_car.geom.sector_size, mft_lcn,
                            mftmirr_lcn, mft_record_size, index_block_size);
    if (expected_bootsectors) {
      auto &[orgboot, newboot] = *expected_bootsectors;
      if (*current_cmd != nullptr)
      {
        menu_write_ntfs_boot_sector_cli(disk_car, partition, orgboot, newboot,
                                        current_cmd, expert);
      }
#ifdef HAVE_NCURSES
      else
        menu_write_ntfs_boot_sector_ncurses(disk_car, partition, orgboot,
                                            newboot, expert);
#endif
    }
    else
      ; // display_message(expected_bootsectors.error());
    /* TODO: ask if the user want to continue the search of MFT */
  }
  else
  {
    log_error("Failed to rebuild NTFS boot sector.");
  }
  return 0;
}

static constexpr auto testdisk_ffs(unsigned int x) -> int
{
  if (x == 0)
    return 0;
  return std::countr_zero(x) + 1;
}

void log_ntfs2_info(const struct ntfs_boot_sector *nh1,
                    const struct ntfs_boot_sector *nh2)
{
  log_info("filesystem size           {} {}",
           to_little_endian(nh1->sectors_nbr) + 1,
           to_little_endian(nh2->sectors_nbr) + 1);
  log_info("sectors_per_cluster       {} {}", nh1->sectors_per_cluster,
           nh2->sectors_per_cluster);
  log_info("mft_lcn                   {} {}",
           to_little_endian(nh1->mft_lcn),
           to_little_endian(nh2->mft_lcn));
  log_info("mftmirr_lcn               {} {}",
           to_little_endian(nh1->mftmirr_lcn),
           to_little_endian(nh2->mftmirr_lcn));
  log_info("clusters_per_mft_record   {} {}", nh1->clusters_per_mft_record,
           nh2->clusters_per_mft_record);
  log_info("clusters_per_index_record {} {}", nh1->clusters_per_index_record,
           nh2->clusters_per_index_record);
}

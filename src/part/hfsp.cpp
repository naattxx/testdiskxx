/*

    File: hfsp.c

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
#include <config.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <span>
#include "hfsp.hpp"
#include "src/common.hpp"
#include "src/fnctdsk.hpp"
#include "src/log.hpp"

static void set_HFSP_info(partition_t &partition, const struct hfsp_vh *vh)
{
  partition.blocksize = to_big_endian(vh->blocksize);
  partition.fsname.clear();
  if (to_big_endian(vh->version) == 4)
  {
    partition.upart_type = UP_HFSP;
    partition.info = std::format("HFS+ blocksize={}", partition.blocksize);
  }
  else if (to_big_endian(vh->version) == 5)
  {
    partition.upart_type = UP_HFSX;
    partition.info = std::format("HFSX blocksize={}", partition.blocksize);
  }
}

auto check_HFSP(disk_t &disk_car, partition_t &partition, const int verbose)
    -> int
{
  struct hfsp_vh volume_header;
  static_assert(sizeof(struct hfsp_vh) == HFSP_BOOT_SECTOR_SIZE);
  std::span<std::byte, HFSP_BOOT_SECTOR_SIZE> buffer(
      std::start_lifetime_as_array<std::byte>(&volume_header,
                                              HFSP_BOOT_SECTOR_SIZE),
      HFSP_BOOT_SECTOR_SIZE
  );
  if (disk_car.pread(disk_car, buffer, partition.part_offset + 0x400) !=
      HFSP_BOOT_SECTOR_SIZE)
  {
    return 1;
  }
  if (test_HFSP(disk_car, &volume_header, partition, verbose, false) != 0)
  {
    return 1;
  }
  set_HFSP_info(partition, &volume_header);
  if (disk_car.pread(disk_car, buffer,
                     partition.part_offset + partition.part_size - 0x400) ==
          HFSP_BOOT_SECTOR_SIZE &&
      test_HFSP(disk_car, &volume_header, partition, verbose, false) == 0)
  {
    partition.info += " + Backup";
  }
  return 0;
}

auto recover_HFSP(disk_t &disk_car, const struct hfsp_vh *vh,
                  partition_t &partition, const int verbose, const bool dump_ind,
                  const int backup) -> int
{
  uint64_t part_size;
  if (test_HFSP(disk_car, vh, partition, verbose, dump_ind) != 0)
    return 1;
  part_size =
      static_cast<uint64_t>(to_big_endian(vh->total_blocks)) * to_big_endian(vh->blocksize);
  partition.sborg_offset = 0x400;
  partition.sb_size      = HFSP_BOOT_SECTOR_SIZE;
  if (backup > 0)
  {
    if (partition.part_offset + 2 * disk_car.geom.sector_size < part_size)
      return 1;
    /* backup is at total_blocks-2 */
    partition.sb_offset = part_size - 0x400;
    partition.part_offset -= partition.sb_offset;
  }
  partition.part_size = part_size;
  set_HFSP_info(partition, vh);
  if (backup == 0)
  {
    struct hfsp_vh volume_header;
    static_assert(sizeof(struct hfsp_vh) == HFSP_BOOT_SECTOR_SIZE);
    std::span<std::byte, HFSP_BOOT_SECTOR_SIZE> buffer(
        std::start_lifetime_as_array<std::byte>(&volume_header,
                                                HFSP_BOOT_SECTOR_SIZE),
        HFSP_BOOT_SECTOR_SIZE
    );
    if (disk_car.pread(disk_car, buffer,
                       partition.part_offset + partition.part_size - 0x400) ==
            HFSP_BOOT_SECTOR_SIZE &&
        test_HFSP(disk_car, &volume_header, partition, verbose, false) == 0)
    {
      partition.info += " + Backup";
    }
  }
  partition.part_type_i386 = P_HFSP;
  partition.part_type_mac  = PMAC_HFS;
  partition.part_type_gpt  = GPT_ENT_TYPE_MAC_HFS;
  if (verbose > 0)
  {
    log_info("part_size {}\n",
             (long unsigned)(partition.part_size / disk_car.geom.sector_size));
  }
  return 0;
}

auto test_HFSP(const disk_t &disk_car, const struct hfsp_vh *vh,
               const partition_t &partition, const int verbose,
               const bool dump_ind) -> int
{
  if (to_big_endian(vh->free_blocks) > to_big_endian(vh->total_blocks))
    return 1;
  /* Blocksize must be a multiple of 512 */
  if (to_big_endian(vh->blocksize) < 512 ||
      ((to_big_endian(vh->blocksize) - 1) & to_big_endian(vh->blocksize)) != 0)
    return 1;
  /* http://developer.apple.com/technotes/tn/tn1150.html */
  if (to_big_endian(vh->version) == 4 && vh->signature == to_big_endian(HFSP_VOLHEAD_SIG))
  {
    if (verbose > 0 || dump_ind)
    {
      log_info("\nHFS+ magic value at {}/{}/{}\n",
               offset2cylinder(disk_car, partition.part_offset),
               offset2head(disk_car, partition.part_offset),
               offset2sector(disk_car, partition.part_offset));
    }
  }
  else if (to_big_endian(vh->version) == 5 && vh->signature == to_big_endian(HFSX_VOLHEAD_SIG))
  {
    if (verbose > 0 || dump_ind)
    {
      log_info("\nHFSX magic value at {}/{}/{}\n",
               offset2cylinder(disk_car, partition.part_offset),
               offset2head(disk_car, partition.part_offset),
               offset2sector(disk_car, partition.part_offset));
    }
  }
  else
  {
    return 1;
  }
  if (dump_ind)
  {
    /* There is a little offset ... */
    ; // dump_log(vh,DEFAULT_SECTOR_SIZE);
  }
  if (verbose > 1)
  {
    log_info("blocksize {}\n", (unsigned)to_big_endian(vh->blocksize));
    log_info("total_blocks {}\n", (unsigned)to_big_endian(vh->total_blocks));
    log_info("free_blocks  {}\n", (unsigned)to_big_endian(vh->free_blocks));
  }
  return 0;
}

/*

    File: ext2.c

    Copyright (C) 1998-2008 Christophe GRENIER <grenier@cgsecurity.org>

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
#include <ctime>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include "ext2.hpp"
#include "src/common.hpp"
#include "src/fnctdsk.hpp"
#include "src/log.hpp"

static void set_EXT2_info(const struct ext2_super_block *sb,
                          partition_t &partition, const int verbose);

auto check_EXT2(disk_t &disk_car, partition_t &partition, const int verbose)
    -> int
{
  struct ext2_super_block super_block;
  static_assert(sizeof(struct ext2_super_block) == EXT2_SUPERBLOCK_SIZE);
  std::span<std::byte, EXT2_SUPERBLOCK_SIZE> buffer(
      std::start_lifetime_as_array<std::byte>(&super_block,
                                                  EXT2_SUPERBLOCK_SIZE),
      EXT2_SUPERBLOCK_SIZE
  );
  if (std::cmp_not_equal(disk_car.pread(disk_car, buffer,
                     partition.part_offset + 0x400),
      EXT2_SUPERBLOCK_SIZE))
  {
    return 1;
  }
  if (test_EXT2(&super_block, partition) != 0)
  {
    return 1;
  }
  set_EXT2_info(&super_block, partition, verbose);
  return 0;
}

static void set_EXT2_info(const struct ext2_super_block *sb,
                          partition_t &partition, const int verbose)
{
  if (EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_HUGE_FILE) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_GDT_CSUM) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_DIR_NLINK) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE) != 0 ||
      EXT2_HAS_INCOMPAT_FEATURE(sb, EXT4_FEATURE_INCOMPAT_64BIT) != 0 ||
      EXT2_HAS_INCOMPAT_FEATURE(sb, EXT4_FEATURE_INCOMPAT_MMP) != 0)
    partition.upart_type = UP_EXT4;
  else if (EXT2_HAS_COMPAT_FEATURE(sb, EXT3_FEATURE_COMPAT_HAS_JOURNAL) != 0)
    partition.upart_type = UP_EXT3;
  else
    partition.upart_type = UP_EXT2;
  partition.blocksize = EXT2_MIN_BLOCK_SIZE << to_little_endian(sb->s_log_block_size);
  partition.set_name(std::string_view(sb->s_volume_name, 16));
  /* sb->s_last_mounted seems to be unemployed in kernel 2.2.16 */
  if (EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_HUGE_FILE) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_GDT_CSUM) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_DIR_NLINK) != 0 ||
      EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE) != 0 ||
      EXT2_HAS_INCOMPAT_FEATURE(sb, EXT4_FEATURE_INCOMPAT_64BIT) != 0 ||
      EXT2_HAS_INCOMPAT_FEATURE(sb, EXT4_FEATURE_INCOMPAT_MMP) != 0)
    partition.info = std::format("ext4 blocksize={}", partition.blocksize);
  else if (EXT2_HAS_COMPAT_FEATURE(sb, EXT3_FEATURE_COMPAT_HAS_JOURNAL) != 0)
    partition.info = std::format("ext3 blocksize={}", partition.blocksize);
  else
    partition.info = std::format("ext2 blocksize={}", partition.blocksize);
  if (EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT2_FEATURE_RO_COMPAT_LARGE_FILE) != 0)
    partition.info += " Large_file";
  if (EXT2_HAS_RO_COMPAT_FEATURE(sb, EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER) != 0)
    partition.info += " Sparse_SB";
  if (EXT2_HAS_INCOMPAT_FEATURE(sb, EXT3_FEATURE_INCOMPAT_RECOVER) != 0)
    partition.info += " Recover";
  if (EXT2_HAS_INCOMPAT_FEATURE(sb, EXT3_FEATURE_INCOMPAT_JOURNAL_DEV) != 0)
    partition.info += " Journal_dev";
  if (to_little_endian(sb->s_block_group_nr) != 0)
  {
    partition.info += " Backup_SB";
    if (verbose > 0)
    {
      log_warning("\nblock_group_nr {}\n", to_little_endian(sb->s_block_group_nr));
    }
  }
  /* last mounted => date */
}

/*
Primary superblock is at 1024 (SUPERBLOCK_OFFSET)
Group 0 begin at s_first_data_block
*/
auto recover_EXT2(const disk_t &disk, const struct ext2_super_block *sb,
                  partition_t &partition, const int verbose, const bool dump_ind)
    -> int
{
  if (test_EXT2(sb, partition) != 0)
    return 1;
  if (dump_ind)
  {
    log_info("\nEXT2/EXT3 magic value at {}/{}/{}\n",
             offset2cylinder(disk, partition.part_offset),
             offset2head(disk, partition.part_offset),
             offset2sector(disk, partition.part_offset));
    /* There is a little offset ... */
    // dump_log(sb,DEFAULT_SECTOR_SIZE);
  }
  set_EXT2_info(sb, partition, verbose);
  partition.part_type_i386 = P_LINUX;
  partition.part_type_mac  = PMAC_LINUX;
  partition.part_type_sun  = PSUN_LINUX;
  partition.part_type_gpt  = GPT_ENT_TYPE_LINUX_DATA;
  partition.part_size      = td_ext2fs_blocks_count(sb) * EXT2_MIN_BLOCK_SIZE
                          << to_little_endian(sb->s_log_block_size);
  partition.part_uuid =
    efi_guid_t::from(reinterpret_cast<const std::byte *>(&sb->s_uuid));
  if (verbose > 0)
  {
    log_info("\n");
  }
  partition.sborg_offset = 0x400;
  partition.sb_size      = EXT2_SUPERBLOCK_SIZE;
  if (to_little_endian(sb->s_block_group_nr) > 0)
  {
    const unsigned long int block_nr =
        (to_little_endian(sb->s_first_data_block) +
         to_little_endian(sb->s_block_group_nr) * to_little_endian(sb->s_blocks_per_group));
    if (partition.part_offset <
        static_cast<uint64_t>(block_nr) *
            (EXT2_MIN_BLOCK_SIZE << to_little_endian(sb->s_log_block_size)))
    {
      log_error("recover_EXT2: part_offset problem\n");
      return 1;
    }
    partition.sb_offset = static_cast<uint64_t>(block_nr) *
                          (EXT2_MIN_BLOCK_SIZE << to_little_endian(sb->s_log_block_size));
    partition.part_offset -= partition.sb_offset;
    log_warning("recover_EXT2: \"e2fsck -b {} -B {} device\" may be needed\n",
                block_nr, partition.blocksize);
  }
  else
  {
    partition.sb_offset = 0;
  }
  if (verbose > 0)
  {
    log_info(
        "recover_EXT2: s_block_group_nr={}/{}, s_mnt_count={}/{}, "
        "s_blocks_per_group={}, s_inodes_per_group={}\n",
        to_little_endian(sb->s_block_group_nr),
        (unsigned int)(td_ext2fs_blocks_count(sb) /
                       to_little_endian(sb->s_blocks_per_group)),
        to_little_endian(sb->s_mnt_count), to_little_endian(sb->s_max_mnt_count),
        (unsigned int)to_little_endian(sb->s_blocks_per_group),
        (unsigned int)to_little_endian(sb->s_inodes_per_group)
    );
    log_info("recover_EXT2: s_blocksize={}\n", partition.blocksize);
    log_info("recover_EXT2: s_blocks_count {}\n",
             (long unsigned int)td_ext2fs_blocks_count(sb));
    // if (disk == NULL)
    //     log_info("recover_EXT2: part_size {}\n", (long
    //     unsigned)(partition.part_size / DEFAULT_SECTOR_SIZE));
    // else
    log_info("recover_EXT2: part_size {}\n",
             (long unsigned)(partition.part_size / disk.geom.sector_size));
  }
  if (sb->s_mkfs_time > 0)
  {
    const time_t tm = to_little_endian(sb->s_mkfs_time);
    log_info("Filesystem created: {}", ctime(&tm));
  }
  if (sb->s_mtime > 0)
  {
    const time_t tm = to_little_endian(sb->s_mtime);
    log_info("Last mount time:    {}", ctime(&tm));
  }
  return 0;
}

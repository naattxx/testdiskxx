/*

    File: analyse.c

    Copyright (C) 1998-2015 Christophe GRENIER <grenier@cgsecurity.org>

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
#include <cstring>
#include <memory>
#include <span>
#include <utility>
#include "analyse.hpp"
#include "common.hpp"
#include "part/exfat.hpp"
#include "part/fat.hpp"
#ifndef DISABLED_FOR_FRAMAC
#include "part/apfs.hpp"
#include "part/bfs.hpp"
#include "part/bsd.hpp"
#include "part/btrfs.hpp"
#include "part/cramfs.hpp"
#include "part/ext2.hpp"
#include "part/f2fs.hpp"
#include "part/f2fs_fs.hpp"
#include "part/fatx.hpp"
#include "part/gfs2.hpp"
#include "part/hfs.hpp"
#include "part/hfsp.hpp"
#include "part/hpfs.hpp"
#include "part/jfs.hpp"
#include "part/jfs_superblock.hpp"
#include "part/luks.hpp"
#include "part/lvm.hpp"
#include "part/md.hpp"
#include "part/netware.hpp"
#include "part/ntfs.hpp"
#include "part/refs.hpp"
#include "part/rfs.hpp"
#include "part/sun.hpp"
#include "part/swap.hpp"
#include "part/sysv.hpp"
#include "part/ufs.hpp"
#include "part/vmfs.hpp"
#include "part/wbfs.hpp"
#include "part/xfs.hpp"
#include "part/zfs.hpp"
#endif
#include "log.hpp"
#include "part/parti386.hpp"

auto search_NTFS_backup(std::span<std::byte, DEFAULT_SECTOR_SIZE> buffer,
                        disk_t &disk, partition_t &partition, const int verbose,
                        const bool dump_ind) -> int
{
    if (disk.pread(disk, buffer, partition.part_offset) != DEFAULT_SECTOR_SIZE)
        return -1;
    {
        const auto *ntfs_header = std::start_lifetime_as<struct ntfs_boot_sector>(buffer.data());
#ifndef DISABLED_FOR_FRAMAC
        /* NTFS recovery using backup sector */
        if (to_little_endian(ntfs_header->marker) == 0xAA55 &&
            recover_NTFS(disk, ntfs_header, partition, verbose, dump_ind, 1) == 0)
            return 1;
#endif
    }
    return 0;
}

auto search_HFS_backup(std::byte *buffer, disk_t &disk, partition_t &partition, const int verbose,
                      const bool dump_ind) -> int
{
    if (disk.pread(disk, std::span<std::byte, 0x400>(buffer, 0x400), partition.part_offset) != 0x400)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    {
        const auto *hfs_mdb = std::start_lifetime_as<hfs_mdb_t>(buffer);
        const auto *vh = std::start_lifetime_as<struct hfsp_vh>(buffer);
        /* HFS recovery using backup sector */
        if (hfs_mdb->drSigWord == to_big_endian(HFS_SUPER_MAGIC) &&
            recover_HFS(disk, hfs_mdb, partition, verbose, dump_ind, 1) == 0)
        {
            partition.info = "HFS found using backup sector!";
            return 1;
        }
        if ((to_big_endian(vh->version) == 4 || to_big_endian(vh->version) == 5) &&
            recover_HFSP(disk, vh, partition, verbose, dump_ind, 1) == 0)
        {
            partition.info = "HFS+ found using backup sector!";
            return 1;
        }
    }
#endif
    return 0;
}

auto search_exFAT_backup(std::span<std::byte, DEFAULT_SECTOR_SIZE> buffer,
                         disk_t &disk, partition_t &partition) -> int
{
    if (disk.pread(disk, buffer, partition.part_offset) != DEFAULT_SECTOR_SIZE)
        return -1;
    {
        const auto *exfat_header = std::start_lifetime_as<struct exfat_super_block>(buffer.data());
        /* EXFAT recovery using backup sector */
        if (to_little_endian(exfat_header->signature) == 0xAA55 && recover_exFAT(disk, exfat_header, partition) == 0)
        {
            /* part_offset has already been updated if found using backup sector */
            return 1;
        }
    }
    return 0;
}

auto search_FAT_backup(std::span<std::byte, DEFAULT_SECTOR_SIZE> buffer,
                       disk_t &disk, partition_t &partition, const int verbose,
                       const bool dump_ind) -> int
{
    if (disk.pread(disk, buffer, partition.part_offset) != DEFAULT_SECTOR_SIZE)
        return -1;
    {
        const auto *fat_header = std::start_lifetime_as<struct fat_boot_sector>(buffer.data());
        /* FAT32 recovery using backup sector */
        if (to_little_endian(fat_header->marker) == 0xAA55 && recover_FAT(disk, fat_header, partition, verbose, dump_ind, 1) == 0)
            return 1;
    }
    return 0;
}

auto search_type_0(const std::byte *buffer, disk_t &disk, partition_t &partition, const int verbose,
                  const bool dump_ind) -> int
{
#ifndef DISABLED_FOR_FRAMAC
  /* Expect a buffer filled with 8k to handle the SWAP detection */
  const auto *pv     = std::start_lifetime_as<pv_disk_t>(buffer);
  const auto *cramfs = std::start_lifetime_as<struct cramfs_super>(buffer);
  const auto *fatx_block = std::start_lifetime_as<struct disk_fatx>(buffer);
  const auto *netware_block =
      std::start_lifetime_as<struct disk_netware>(buffer);
  const auto *exfat_header =
      std::start_lifetime_as<struct exfat_super_block>(buffer);
  const auto *fat_header =
      std::start_lifetime_as<struct fat_boot_sector>(buffer);
  const auto *luks = std::start_lifetime_as<struct luks_phdr>(buffer);
  const auto *sb1  = std::start_lifetime_as<struct mdp_superblock_1>(buffer);
  const auto *ntfs_header =
      std::start_lifetime_as<struct ntfs_boot_sector>(buffer);
  const auto *wbfs        = std::start_lifetime_as<struct wbfs_head>(buffer);
  const auto *xfs         = std::start_lifetime_as<struct xfs_sb>(buffer);
  const auto *swap_header = std::start_lifetime_as<union swap_header>(buffer);
  const auto *refs_header =
      std::start_lifetime_as<struct ReFS_boot_sector>(buffer);
  const auto *apfs = std::start_lifetime_as<nx_superblock_t>(buffer);
  static constexpr uint8_t LUKS_MAGIC[LUKS_MAGIC_L] = {
      'L', 'U', 'K', 'S', 0xba, 0xbe,
  };
  //  assert(sizeof(union swap_header)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(pv_disk_t)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(struct fat_boot_sector)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(struct ntfs_boot_sector)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(struct disk_netware)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(struct xfs_sb)<=8*DEFAULT_SECTOR_SIZE);
  //  assert(sizeof(struct disk_fatx)<=8*DEFAULT_SECTOR_SIZE);
  if (verbose > 2)
  {
    log_trace("search_type_0 lba={}",
              partition.part_offset / disk.geom.sector_size);
  }
  if (to_little_endian(apfs->nx_magic) == 0x4253584e &&
      recover_APFS(disk, apfs, partition, verbose, dump_ind) == 0)
    return 1;
  if ((memcmp(swap_header->magic.magic, "SWAP", 4) == 0 ||
       memcmp(swap_header->magic8k.magic, "SWAP", 4) == 0) &&
      recover_Linux_SWAP(swap_header, partition) == 0)
    return 1;
  if (memcmp(reinterpret_cast<const char *>(pv->id), LVM_ID, sizeof(pv->id)) ==
          0 &&
      recover_LVM(disk, pv, partition, verbose, dump_ind) == 0)
    return 1;
  if (to_little_endian(fat_header->marker) == 0xAA55 &&
      recover_FAT(disk, fat_header, partition, verbose, dump_ind, 0) == 0)
    return 1;
  if (to_little_endian(exfat_header->signature) == 0xAA55 &&
      recover_exFAT(disk, exfat_header, partition) == 0)
    return 1;
  if (to_little_endian(fat_header->marker) == 0xAA55 &&
      recover_HPFS(disk, fat_header, partition, verbose) == 0)
    return 1;
  if (to_little_endian(fat_header->marker) == 0xAA55 &&
      recover_OS2MB(disk, fat_header, partition, verbose, dump_ind) == 0)
    return 1;
  if (to_little_endian(ntfs_header->marker) == 0xAA55 &&
      recover_NTFS(disk, ntfs_header, partition, verbose, dump_ind, 0) == 0)
    return 1;
  if (memcmp(netware_block->magic, "Nw_PaRtItIoN", 12) == 0 &&
      recover_netware(disk, netware_block, partition) == 0)
    return 1;
  if (xfs->sb_magicnum == to_big_endian(XFS_SB_MAGIC) &&
      recover_xfs(disk, xfs, partition, verbose, dump_ind) == 0)
    return 1;
  if (memcmp(fatx_block->magic, "FATX", 4) == 0 &&
      recover_FATX(fatx_block, partition) == 0)
    return 1;
  if (memcmp(luks->magic, LUKS_MAGIC, LUKS_MAGIC_L) == 0 &&
      recover_LUKS(disk, luks, partition, verbose, dump_ind) == 0)
    return 1;
  if (refs_header->fsname == to_big_endian(0x52654653u) &&
      recover_ReFS(disk, refs_header, partition) == 0)
    return 1;
  /* MD 1.1 */
  if (to_little_endian(sb1->major_version) == 1 &&
      recover_MD(disk, std::start_lifetime_as<struct mdp_superblock_t>(buffer),
                 partition, verbose, dump_ind) == 0)
  {
    partition.part_offset -= to_little_endian(sb1->super_offset) * 512;
    return 1;
  }
  if (memcmp(&wbfs->magic, "WBFS", 4) == 0 &&
      recover_WBFS(disk, wbfs, partition, verbose, dump_ind) == 0)
    return 1;
  if (cramfs->magic == to_little_endian(CRAMFS_MAGIC) &&
      recover_cramfs(disk, cramfs, partition, verbose, dump_ind) == 0)
    return 1;
#endif
#if !defined(SINGLE_PARTITION_TYPE) || defined(SINGLE_PARTITION_I386)
    /* Try to locate logical partition that may host truecrypt encrypted filesystem */
  if (buffer[0x1fe] == std::byte {0x55} && buffer[0x1ff] == std::byte {0xAA} &&
      recover_i386_logical(disk,
                           reinterpret_cast<const unsigned char *>(buffer),
                           partition) == 0 &&
      partition.upart_type == UP_UNK)
    return 1;
#endif
    return 0;
}

auto search_type_1(const std::byte *buffer, const disk_t &disk, partition_t &partition, const int verbose,
                  const bool dump_ind) -> int
{
#ifndef DISABLED_FOR_FRAMAC
  const auto *bsd_header =
      std::start_lifetime_as<struct disklabel>(buffer + 0x200);
  const auto *beos_block =
      std::start_lifetime_as<struct disk_super_block>(buffer + 0x200);
  const auto *cramfs =
      std::start_lifetime_as<struct cramfs_super>(buffer + 0x200);
  const auto *lvm2 =
      std::start_lifetime_as<struct lvm2_label_header>(buffer + 0x200);
  const auto *sysv4 =
      std::start_lifetime_as<struct sysv4_super_block>(buffer + 0x200);
  const auto *sunlabel =
      std::start_lifetime_as<sun_partition_i386>(buffer + 0x200);
  //  assert(sizeof(struct disklabel)<=2*0x200);
  //  assert(sizeof(struct disk_super_block)<=0x200);
  //  assert(sizeof(struct cramfs_super)<=2*0x200);
  //  assert(sizeof(struct sysv4_super_block)<=2*0x200);
  //  assert(sizeof(sun_partition_i386)<=2*0x200);
  if (verbose > 2)
  {
    log_trace("search_type_1 lba={}", partition.part_offset / disk.geom.sector_size);
  }
  if (to_little_endian(bsd_header->d_magic) == DISKMAGIC &&
      to_little_endian(bsd_header->d_magic2) == DISKMAGIC &&
      recover_BSD(disk, bsd_header, partition, verbose, dump_ind) == 0)
    return 1;
  if (beos_block->magic1 == to_little_endian(SUPER_BLOCK_MAGIC1) &&
      recover_BeFS(disk, beos_block, partition, dump_ind) == 0)
    return 1;
  if (cramfs->magic == to_little_endian(CRAMFS_MAGIC) &&
      recover_cramfs(disk, cramfs, partition, verbose, dump_ind) == 0)
    return 1;
  if ((static_cast<unsigned>(sysv4->s_magic) == to_little_endian(0xfd187e20) ||
       static_cast<unsigned>(sysv4->s_magic) == to_big_endian(0xfd187e20)) &&
      recover_sysv(disk, sysv4, partition, verbose, dump_ind) == 0)
    return 1;
  if (memcmp(reinterpret_cast<const char *>(lvm2->type), LVM2_LABEL,
             sizeof(lvm2->type)) == 0 &&
      recover_LVM2(disk, reinterpret_cast<const unsigned char*>(buffer + 0x200), partition, verbose, dump_ind) == 0)
    return 1;
  if (to_little_endian(sunlabel->magic_start) == SUN_LABEL_MAGIC_START &&
      recover_sun_i386(disk, sunlabel, partition, verbose, dump_ind) == 0)
    return 1;
#endif
    return 0;
}

auto search_type_2(const std::byte *buffer, disk_t &disk, partition_t &partition, const int verbose,
                  const bool dump_ind) -> int
{
#ifndef DISABLED_FOR_FRAMAC
  const auto *hfs_mdb = reinterpret_cast<const hfs_mdb_t *>(buffer + 0x400);
  const auto *vh = std::start_lifetime_as<struct hfsp_vh>(buffer + 0x400);
  const auto *sb =
      std::start_lifetime_as<struct ext2_super_block>(buffer + 0x400);
  const auto *sb_f2fs =
      std::start_lifetime_as<struct f2fs_super_block>(buffer + 0x400);
  //  assert(sizeof(struct ext2_super_block)<=1024);
  //  assert(sizeof(hfs_mdb_t)<=1024);
  //  assert(sizeof(struct hfsp_vh)<=1024);
  //  assert(sizeof(struct f2fs_super_block)==3072);
  if (verbose > 2)
  {
    log_trace("search_type_2 lba={}", partition.part_offset / disk.geom.sector_size);
  }
  if (to_little_endian(sb->s_magic) == EXT2_SUPER_MAGIC &&
      recover_EXT2(disk, sb, partition, verbose, dump_ind) == 0)
    return 1;
  if (hfs_mdb->drSigWord == to_big_endian(HFS_SUPER_MAGIC) &&
      recover_HFS(disk, hfs_mdb, partition, verbose, dump_ind, 0) == 0)
    return 1;
  if ((to_big_endian(vh->version) == 4 || to_big_endian(vh->version) == 5) &&
      recover_HFSP(disk, vh, partition, verbose, dump_ind, 0) == 0)
    return 1;
  if (sb_f2fs->magic == to_little_endian(F2FS_SUPER_MAGIC) &&
      recover_f2fs(disk, sb_f2fs, partition) == 0)
    return 1;
#endif
    return 0;
}

auto search_type_8(std::span<std::byte, 8 * DEFAULT_SECTOR_SIZE> buffer,
                   disk_t &disk, partition_t &partition, const int verbose,
                   const bool dump_ind) -> int
{
    if (verbose > 2)
    {
      log_trace("search_type_8 lba={}",
                partition.part_offset / disk.geom.sector_size);
    }
    if (disk.pread(disk, buffer, partition.part_offset + 8 * DEFAULT_SECTOR_SIZE) != 8 * DEFAULT_SECTOR_SIZE)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    { /* MD 1.2 */
        const auto *sb1 = std::start_lifetime_as<struct mdp_superblock_1>(buffer.data());
        if (to_little_endian(sb1->major_version) == 1 &&
            recover_MD(disk, std::start_lifetime_as<struct mdp_superblock_t>(buffer.data()), partition, verbose, dump_ind) == 0)
        {
            partition.part_offset -= to_little_endian(sb1->super_offset) * DEFAULT_SECTOR_SIZE - 8 * DEFAULT_SECTOR_SIZE;
            return 1;
        }
    }
#endif
    return 0;
}

auto search_type_16(std::span<std::byte, 3 * DEFAULT_SECTOR_SIZE> buffer,
                    disk_t &disk, partition_t &partition, const int verbose,
                    const bool dump_ind) -> int
{
    if (verbose > 2)
    {
      log_trace("search_type_16 lba={}",
                partition.part_offset / disk.geom.sector_size);
    }
    /* 8k offset */
    if (disk.pread(disk, buffer, partition.part_offset + 16 * 512) !=
        3 * DEFAULT_SECTOR_SIZE)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    {
        const auto *ufs = std::start_lifetime_as<struct ufs_super_block>(buffer.data());
        const auto *zfs = std::start_lifetime_as<struct vdev_boot_header>(buffer.data());
        /* Test UFS */
        if ((to_little_endian(ufs->fs_magic) == UFS_MAGIC || to_big_endian(ufs->fs_magic) == UFS_MAGIC ||
             to_little_endian(ufs->fs_magic) == UFS2_MAGIC || to_big_endian(ufs->fs_magic) == UFS2_MAGIC) &&
            recover_ufs(disk, ufs, partition, verbose, dump_ind) == 0)
            return 1;
        if (to_little_endian(zfs->vb_magic) == VDEV_BOOT_MAGIC && recover_ZFS(disk, zfs, partition, verbose, dump_ind) == 0)
            return 1;
    }
#endif
    return 0;
}

auto search_type_64(std::span<std::byte, 3 * DEFAULT_SECTOR_SIZE> buffer, disk_t &disk, partition_t &partition, const int verbose, const bool dump_ind) -> int
{
    if (verbose > 2)
    {
      log_trace("search_type_64 lba={}",
                partition.part_offset / disk.geom.sector_size);
    }
    /* 32k offset */
    if (disk.pread(disk, buffer, partition.part_offset + 63 * 512) !=
        3 * DEFAULT_SECTOR_SIZE)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    {
        const auto *jfs = std::start_lifetime_as<struct jfs_superblock>(&buffer[0x200]);
        /* Test JFS */
        if (memcmp(jfs->s_magic, "JFS1", 4) == 0 && recover_JFS(disk, jfs, partition, verbose, dump_ind) == 0)
            return 1;
    }
#endif
    return 0;
}

auto search_type_128(std::span<std::byte, 11 * DEFAULT_SECTOR_SIZE> buffer,
                     disk_t &disk, partition_t &partition, const int verbose,
                     const bool dump_ind) -> int
{
    if (verbose > 2)
    {
      log_trace("search_type_128 lba={}",
                partition.part_offset / disk.geom.sector_size);
    }
    if (disk.pread(disk, buffer, partition.part_offset + 126 * 512) !=
        11 * DEFAULT_SECTOR_SIZE)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    {
        const std::byte *buffer_1024 = &buffer[0x400];
        const auto *rfs = std::start_lifetime_as<struct reiserfs_super_block>(buffer_1024);
        const auto *rfs4 = std::start_lifetime_as<struct reiser4_master_sb>(buffer_1024);
        const auto *ufs = std::start_lifetime_as<struct ufs_super_block>(buffer_1024);
        const auto *btrfs = std::start_lifetime_as<struct btrfs_super_block>(buffer_1024);
        const auto *gfs2 = std::start_lifetime_as<struct gfs2_sb>(buffer_1024);
        /* 64k offset */
        /* Test ReiserFS */
        if ((memcmp(rfs->s_magic, "ReIs", 4) == 0 ||
             memcmp(rfs4->magic, REISERFS4_SUPER_MAGIC, sizeof(REISERFS4_SUPER_MAGIC)) == 0) &&
            recover_rfs(disk, rfs, partition, verbose, dump_ind) == 0)
            return 1;
        /* Test UFS2 */
        if ((to_little_endian(ufs->fs_magic) == UFS_MAGIC || to_big_endian(ufs->fs_magic) == UFS_MAGIC ||
             to_little_endian(ufs->fs_magic) == UFS2_MAGIC || to_big_endian(ufs->fs_magic) == UFS2_MAGIC) &&
            recover_ufs(disk, ufs, partition, verbose, dump_ind) == 0)
            return 1;
        if (memcmp(&btrfs->magic, BTRFS_MAGIC, 8) == 0 && recover_btrfs(disk, btrfs, partition, verbose, dump_ind) == 0)
            return 1;
        if (gfs2->sb_header.mh_magic == to_big_endian(GFS2_MAGIC) && recover_gfs2(disk, gfs2, partition, dump_ind) == 0)
            return 1;
    }
#endif
    return 0;
}

auto search_type_2048(std::span<std::byte, 2 * DEFAULT_SECTOR_SIZE> buffer,
                      disk_t &disk, partition_t &partition, const int verbose,
                      const bool dump_ind) -> int
{
    if (verbose > 2)
    {
      log_trace("search_type_2048 lba={}",
                partition.part_offset / disk.geom.sector_size);
    }
    if (disk.pread(disk, buffer, partition.part_offset + 2048 * 512) !=
        2 * DEFAULT_SECTOR_SIZE)
        return -1;
#ifndef DISABLED_FOR_FRAMAC
    {
        const auto *sb_vmfs = std::start_lifetime_as<struct vmfs_volume>(buffer.data());
        if (to_little_endian(sb_vmfs->magic) == 0xc001d00d && recover_VMFS(disk, sb_vmfs, partition, verbose, dump_ind) == 0)
            return 1;
    }
#endif
    return 0;
}

auto check_linux(disk_t &disk, partition_t &partition, const int verbose) -> int
{
#ifndef DISABLED_FOR_FRAMAC
  if (check_JFS(disk, partition) == 0 ||
      check_rfs(disk, partition, verbose) == 0 ||
      check_EXT2(disk, partition, verbose) == 0 ||
      check_cramfs(disk, partition, verbose) == 0 ||
      check_xfs(disk, partition, verbose) == 0 ||
      check_LUKS(disk, partition) == 0 || check_btrfs(disk, partition) == 0 ||
      check_f2fs(disk, partition) == 0 || check_gfs2(disk, partition) == 0 ||
      check_ZFS(disk, partition) == 0)
    return 0;
#endif
    return 1;
}

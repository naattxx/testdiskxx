/*

    File: partgpt.c

    Copyright (C) 2007-2009 Christophe GRENIER <grenier@cgsecurity.org>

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
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#if !defined(SINGLE_PARTITION_TYPE) || defined(SINGLE_PARTITION_GPT)
#include <config.h>

#include <cctype> /* tolower */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "src/common.hpp"
#include "src/fnctdsk.hpp"
#include "src/intrf.hpp"
#include "src/lang.h"
#include <cassert>

#include <utility>
#ifndef DISABLED_FOR_FRAMAC
#include "src/analyse.hpp"
#endif
#include "partgpt.hpp"
#include "src/savehdr.hpp"
#ifndef DISABLED_FOR_FRAMAC
#include "apfs.hpp"
#include "bfs.hpp"
#include "exfat.hpp"
#include "fat.hpp"
#include "hfs.hpp"
#include "hfsp.hpp"
#include "lvm.hpp"
#include "md.hpp"
#include "ntfs.hpp"
#include "refs.hpp"
#endif
#include "src/crc.hpp"
#include "src/log.hpp"
#include "src/log_part.hpp"
#include "src/unicode.hpp"

/*@
  @ requires \valid(disk);
  @ requires \valid(partition);
  @*/
static auto check_part_gpt(disk_t &disk, const int verbose,
                           partition_t &partition, const bool saveheader) -> int;

/*@
  @ requires \valid(disk_car);
  @ ensures  valid_list_part(\result);
  @*/
static auto read_part_gpt(disk_t &disk_car, const int verbose,
                          const bool saveheader) -> list_part_t;

/*@
  @ requires \valid(disk_car);
  @ requires list_part == \null || \valid(list_part);
  @ requires separation: \separated(disk_car, list_part);
  @*/
static void init_part_order_gpt(const disk_t &disk_car, list_part_t &list_part);

/*@
  @ requires \valid_read(disk_car);
  @ requires \valid(partition);
  @ requires separation: \separated(disk_car, partition);
  @ assigns partition.status;
  @*/
static void set_next_status_gpt(const disk_t &disk_car, partition_t &partition);

/*@
  @ requires list_part == \null || \valid_read(list_part);
  @*/
static auto test_structure_gpt(const list_part_t &list_part) -> int;

/*@
  @ requires \valid(partition);
  @ assigns \nothing;
  @*/
static auto is_part_known_gpt(const partition_t &partition) -> bool;

/*@
  @ requires \valid_read(disk_car);
  @ requires list_part == \null || \valid(list_part);
  @*/
static void init_structure_gpt(const disk_t &disk_car, list_part_t &list_part,
                               const int verbose);

/*@
  @ requires \valid_read(partition);
  @ assigns \nothing;
  @*/
static auto get_partition_typename_gpt(const partition_t &partition) -> std::string_view;

/*@
  @ assigns \nothing;
  @*/
static auto get_gpt_typename(const efi_guid_t part_type_gpt) -> std::string_view;

extern constexpr auto gpt_sys_types{
    std::to_array<const struct systypes_gtp>({
                                              {.part_type = GPT_ENT_TYPE_EFI, .name = "EFI System"},
                                              {.part_type = GPT_ENT_TYPE_EBP, .name = "Extended Boot"},
                                              {.part_type = GPT_ENT_TYPE_MBR, .name = "MBR"},
                                              {.part_type = GPT_ENT_TYPE_FREEBSD, .name = "FreeBSD"},
                                              {.part_type = GPT_ENT_TYPE_FREEBSD_SWAP, .name = "FreeBSD Swap"},
                                              {.part_type = GPT_ENT_TYPE_FREEBSD_UFS, .name = "FreeBSD UFS"},
                                              {.part_type = GPT_ENT_TYPE_FREEBSD_VINUM, .name = "FreeBSD Vinum"},
                                              //  { GPT_ENT_TYPE_FREEBSD_UFS2,		"FreeBSD UFS2"		},
        {.part_type = GPT_ENT_TYPE_FREEBSD_ZFS, .name = "FreeBSD ZFS"},
                                              {.part_type = GPT_ENT_TYPE_MS_RESERVED, .name = "MS Reserved"},
                                              {.part_type = GPT_ENT_TYPE_MS_BASIC_DATA, .name = "MS Data"},
                                              {.part_type = GPT_ENT_TYPE_MS_LDM_METADATA, .name = "MS LDM MetaData"},
                                              {.part_type = GPT_ENT_TYPE_MS_LDM_DATA, .name = "MS LDM Data"},
                                              {.part_type = GPT_ENT_TYPE_MS_RECOVERY, .name = "Windows Recovery Env"},
                                              {.part_type = GPT_ENT_TYPE_MS_SPACES, .name = "MS Storage Spaces"},
                                              //  { GPT_ENT_TYPE_LINUX_DATA
        {.part_type = GPT_ENT_TYPE_LINUX_RAID, .name = "Linux Raid"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_SWAP, .name = "Linux Swap"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_LVM, .name = "Linux LVM"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_RESERVED, .name = "Linux Reserved"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_HOME, .name = "Linux /home"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_SRV, .name = "Linux /src"},
                                              {.part_type = GPT_ENT_TYPE_LINUX_DATA, .name = "Linux filesys. data"},
                                              {.part_type = GPT_ENT_TYPE_HPUX_DATA, .name = "HPUX Data"},
                                              {.part_type = GPT_ENT_TYPE_HPUX_SERVICE, .name = "HPUX Service"},
                                              {.part_type = GPT_ENT_TYPE_MAC_APFS, .name = "Apple APFS"},
                                              {.part_type = GPT_ENT_TYPE_MAC_HFS, .name = "Mac HFS"},
                                              {.part_type = GPT_ENT_TYPE_MAC_UFS, .name = "Mac UFS"},
                                              {.part_type = GPT_ENT_TYPE_MAC_RAID, .name = "Mac Raid"},
                                              {
            .part_type = GPT_ENT_TYPE_MAC_RAID_OFFLINE,
            .name      = "Mac Raid (Offline)",
        }, {.part_type = GPT_ENT_TYPE_MAC_BOOT, .name = "Mac Boot"},
                                              {.part_type = GPT_ENT_TYPE_MAC_LABEL, .name = "Mac Label"},
                                              {.part_type = GPT_ENT_TYPE_MAC_TV_RECOVERY, .name = "Mac TV Recovery"},
                                              {
            .part_type = GPT_ENT_TYPE_APPLE_CORE_STORAGE,
            .name      = "Apple Core Storage",
        }, {.part_type = GPT_ENT_TYPE_SOLARIS_BOOT, .name = "Solaris /boot"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_ROOT, .name = "Solaris /"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_SWAP, .name = "Solaris Swap"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_BACKUP, .name = "Solaris Backup"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_USR, .name = "Solaris /usr"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_VAR, .name = "Solaris /var"},
                                              {.part_type = GPT_ENT_TYPE_SOLARIS_HOME, .name = "Solaris /home"},
                                              {
            .part_type = GPT_ENT_TYPE_SOLARIS_EFI_ALTSCTR,
            .name      = "Solaris EFI Alt.",
        }, {
            .part_type = GPT_ENT_TYPE_SOLARIS_RESERVED1,
            .name      = "Solaris Reserved1",
        }, {
            .part_type = GPT_ENT_TYPE_SOLARIS_RESERVED2,
            .name      = "Solaris Reserved2",
        }, {
            .part_type = GPT_ENT_TYPE_SOLARIS_RESERVED3,
            .name      = "Solaris Reserved3",
        }, {
            .part_type = GPT_ENT_TYPE_SOLARIS_RESERVED4,
            .name      = "Solaris Reserved4",
        }, {
            .part_type = GPT_ENT_TYPE_SOLARIS_RESERVED5,
            .name      = "Solaris Reserved5",
        }, {.part_type = GPT_ENT_TYPE_BEOS_BFS, .name = "BeFS"},
                                              }
      ),
};

extern const arch_fnct_t arch_gpt = {
    .part_name              = "EFI GPT",
    .part_name_option       = "partition_gpt",
    .msg_part_type          = "                P=Primary  D=Deleted",
    .read_part              = &read_part_gpt,
    .write_part             = &write_part_gpt,
    .init_part_order        = &init_part_order_gpt,
    .get_geometry_from_mbr  = nullptr,
    .check_part             = &check_part_gpt,
    .write_MBR_code         = nullptr,
    .set_prev_status        = &set_next_status_gpt,
    .set_next_status        = &set_next_status_gpt,
    .test_structure         = &test_structure_gpt,
    .get_part_type          = nullptr,
    .set_part_type          = nullptr,
    .init_structure         = &init_structure_gpt,
    .erase_list_part        = nullptr,
    .get_partition_typename = &get_partition_typename_gpt,
    .is_part_known          = &is_part_known_gpt,
};

/*@
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @*/
// ensures  valid_list_part(\result);
static auto read_part_gpt_aux(disk_t &disk_car, const int verbose,
                              const bool saveheader, const uint64_t hdr_lba)
    -> list_part_t
{
  struct gpt_hdr *gpt;
  struct gpt_ent *gpt_entries;
  list_part_t new_list_part;
  unsigned int i;
  uint32_t gpt_entries_size;
  uint64_t gpt_entries_offset;

  auto *buffer = new std::byte[disk_car.geom.sector_size];
  gpt          = std::start_lifetime_as<struct gpt_hdr>(buffer);
  if (std::cmp_not_equal(disk_car.pread(disk_car, std::span(buffer, disk_car.geom.sector_size),
                                        hdr_lba * disk_car.geom.sector_size),
                         disk_car.geom.sector_size))
  {
    delete[] gpt;
    return new_list_part;
  }
  if (memcmp(gpt->hdr_sig, GPT_HDR_SIG, 8) != 0)
  {
    screen_buffer_add("Bad GPT partition, invalid signature.\n");
    log_error("Bad GPT partition, invalid signature. {}", gpt->hdr_sig);
    delete[] gpt;
    return new_list_part;
  }
  if (verbose > 0)
  {
    log_info("hdr_size={}", (long long unsigned)to_little_endian(gpt->hdr_size));
    log_info("hdr_lba_self={}", (long long unsigned)to_little_endian(gpt->hdr_lba_self));
    log_info("hdr_lba_alt={} (expected {})",
             (long long unsigned)to_little_endian(gpt->hdr_lba_alt),
             (hdr_lba == 1 ? (long long unsigned)((disk_car.disk_size - 1) /
                                                  disk_car.geom.sector_size)
                           : 1));
    log_info("hdr_lba_start={}",
             (long long unsigned)to_little_endian(gpt->hdr_lba_start));
    log_info("hdr_lba_end={}", (long long unsigned)to_little_endian(gpt->hdr_lba_end));
    log_info("hdr_lba_table={}",
             (long long unsigned)to_little_endian(gpt->hdr_lba_table));
    log_info("hdr_entries={}", (long long unsigned)to_little_endian(gpt->hdr_entries));
    log_info("hdr_entsz={}", (long long unsigned)to_little_endian(gpt->hdr_entsz));
  }
  /* Check header size */
  if (to_little_endian(gpt->hdr_size) < 92 || to_little_endian(gpt->hdr_size) > disk_car.geom.sector_size)
  {
    screen_buffer_add("GPT: invalid header size.\n");
    delete[] gpt;
    return new_list_part;
  }
  { /* CRC check */
    uint32_t crc;
    uint32_t origcrc;
    origcrc           = to_little_endian(gpt->hdr_crc_self);
    gpt->hdr_crc_self = to_little_endian(0);
    crc = get_crc32(std::span(reinterpret_cast<const unsigned char*>(gpt), to_little_endian(gpt->hdr_size)), 0xFFFFFFFF) ^ 0xFFFFFFFF;
    if (crc != origcrc)
    {
      screen_buffer_add("Bad GPT partition, invalid header checksum.\n");
      delete[] gpt;
      return new_list_part;
    }
    gpt->hdr_crc_self = to_little_endian(origcrc);
  }
  if (to_little_endian(gpt->hdr_lba_self) != hdr_lba)
  {
    screen_buffer_add("Bad GPT partition, invalid LBA self location.\n");
    delete[] gpt;
    return new_list_part;
  }
  if (to_little_endian(gpt->hdr_lba_start) >= to_little_endian(gpt->hdr_lba_end))
  {
    screen_buffer_add("Bad GPT partition, invalid LBA start/end location.\n");
    delete[] gpt;
    return new_list_part;
  }
  if (to_little_endian(gpt->hdr_revision) != GPT_HDR_REVISION)
  {
    screen_buffer_add("GPT: Warning - not revision 1.0\n");
  }
  if (to_little_endian(gpt->__reserved) != 0)
  {
    screen_buffer_add("GPT: Warning - __reserved!=0\n");
  }
  if (to_little_endian(gpt->hdr_entries) == 0 || to_little_endian(gpt->hdr_entries) > 4096)
  {
    screen_buffer_add("GPT: invalid number ({}) of partition entries.\n",
                      to_little_endian(gpt->hdr_entries));
    delete[] gpt;
    return new_list_part;
  }
  /* to_little_endian(gpt->hdr_entsz)==128 */
  if (to_little_endian(gpt->hdr_entsz) % 8 != 0 || to_little_endian(gpt->hdr_entsz) < 128 ||
      to_little_endian(gpt->hdr_entsz) > 4096)
  {
    screen_buffer_add("GPT: invalid partition entry size.\n");
    delete[] gpt;
    return new_list_part;
  }

  gpt_entries_size = to_little_endian(gpt->hdr_entries) * to_little_endian(gpt->hdr_entsz);
  if (gpt_entries_size < 16384)
  {
    screen_buffer_add(
        "GPT: A minimum of 16,384 bytes of space must be reserved for the GUID "
        "Partition Entry array.\n"
    );
    delete[] gpt;
    return new_list_part;
  }
  gpt_entries_offset = to_little_endian(gpt->hdr_lba_table) * disk_car.geom.sector_size;
  if ((hdr_lba == 1) &&
      (to_little_endian(gpt->hdr_lba_self) + to_little_endian(gpt->hdr_size) -
               1 >=
           gpt_entries_offset ||
       gpt_entries_offset >=
           to_little_endian(gpt->hdr_lba_start) * disk_car.geom.sector_size))

  {
    screen_buffer_add(
        "GPT: The primary GUID Partition Entry array must be located after "
        "the primary GUID "
        "Partition Table Header and end before the FirstUsableLBA.\n"
    );
    delete[] gpt;
    return new_list_part;
  }

  gpt_entries = new struct gpt_ent[to_little_endian(gpt->hdr_entries)];
  if (std::cmp_not_equal(disk_car.pread(disk_car,
                                        std::as_writable_bytes(std::span(
                                            gpt_entries,
                                            to_little_endian(gpt->hdr_entries)
                                        )),
                                        gpt_entries_offset),
                         gpt_entries_size))
  {
    delete[] gpt_entries;
    delete[] gpt;
    return new_list_part;
  }
  { /* CRC check */
    uint32_t crc;
    crc = get_crc32(std::span(reinterpret_cast<const unsigned char*>(gpt_entries), gpt_entries_size), 0xFFFFFFFF) ^ 0xFFFFFFFF;
    if (crc != to_little_endian(gpt->hdr_crc_table))
    {
      screen_buffer_add("Bad GPT partition entries, invalid checksum.\n");
      delete[] gpt_entries;
      delete[] gpt;
      return new_list_part;
    }
  }
  for (i = 0; i < to_little_endian(gpt->hdr_entries); i++)
  {
    const struct gpt_ent *gpt_entry;
    gpt_entry = gpt_entries + i;
    if (gpt_entry->ent_type != GPT_ENT_TYPE_UNUSED &&
        to_little_endian(gpt_entry->ent_lba_start) < to_little_endian(gpt_entry->ent_lba_end))
    {
      partition_t new_partition(&arch_gpt);
      new_partition.order = i + 1;
      new_partition.part_uuid = gpt_entry->ent_uuid;
      new_partition.part_type_gpt = gpt_entry->ent_type;
      new_partition.part_offset =
          to_little_endian(gpt_entry->ent_lba_start) * disk_car.geom.sector_size;
      new_partition.part_size =
          (to_little_endian(gpt_entry->ent_lba_end) - to_little_endian(gpt_entry->ent_lba_start) + 1) *
          disk_car.geom.sector_size;
      new_partition.status = STATUS_PRIM;
      std::ignore = UCSle2str(new_partition.partname,
                std::span<const char16_t, sizeof(gpt_entry->ent_name) / 2>(
                    reinterpret_cast<const char16_t *>(gpt_entry->ent_name),
                    sizeof(gpt_entry->ent_name) / 2
                ));
      check_part_gpt(disk_car, verbose, new_partition, saveheader);
      /* log_debug("{} ent_attr %08llx\n", new_partition.order, (long long
       * unsigned)to_little_endian(gpt_entry->ent_attr));
       */
      aff_part_buffer(AFF_PART::ORDER | AFF_PART::STATUS, disk_car,
                      new_partition);
      std::ignore = insert_new_partition(new_list_part, new_partition, false);
    }
  }
  /* TODO: The backup GUID Partition Entry array must be
     located after the LastUsableLBA and end before the backup GUID Partition
     Table Header.
   */
  delete[] gpt_entries;
  delete[] gpt;
  return new_list_part;
}

auto read_part_gpt(disk_t &disk, const int verbose, const bool saveheader)
    -> list_part_t
{
  list_part_t list_part;
  screen_buffer_reset();
  list_part = read_part_gpt_aux(disk, verbose, saveheader, 1);
  if (!list_part.empty())
    return list_part;
  screen_buffer_add("Trying alternate GPT\n");
  list_part = read_part_gpt_aux(disk, verbose, saveheader,
                                (disk.disk_size - 1) / disk.geom.sector_size);
  screen_buffer_to_log();
  return list_part;
}

static void init_part_order_gpt(const disk_t &disk_car, list_part_t &list_part)
{
  unsigned int order = 1;
  for (partition_t &element : list_part)
  {
    if (element.part_size > 0 &&
        element.part_type_gpt != GPT_ENT_TYPE_UNUSED)
      element.order = order++;
  }
}

void add_partition_gpt_cli(const disk_t &disk_car, list_part_t &list_part,
                           char **current_cmd)
{
  assert(current_cmd != nullptr);
  partition_t new_partition(&arch_gpt);
  new_partition.part_offset = disk_car.geom.sector_size;
  new_partition.part_size   = disk_car.disk_size - new_partition.part_offset;
  /*@
    @ loop invariant valid_list_part(list_part);
    @ loop invariant valid_read_string(*current_cmd);
    @ */
  while (true)
  {
    skip_comma_in_command(current_cmd);
    if (check_command(current_cmd, "s,", 2) == 0)
    {
      uint64_t part_offset;
      part_offset = new_partition.part_offset;
      new_partition.part_offset =
          ask_number_cli(current_cmd,
                         new_partition.part_offset / disk_car.geom.sector_size, 1,
                         (disk_car.disk_size - 1) / disk_car.geom.sector_size,
                         "Enter the starting sector ") *
          static_cast<uint64_t>(disk_car.geom.sector_size);
      new_partition.part_size =
          new_partition.part_size + part_offset - new_partition.part_offset;
    }
    else if (check_command(current_cmd, "S,", 2) == 0)
    {
      new_partition.part_size =
          ask_number_cli(
              current_cmd,
              (new_partition.part_offset + new_partition.part_size - 1) /
                  disk_car.geom.sector_size,
              new_partition.part_offset / disk_car.geom.sector_size,
              (disk_car.disk_size - 1) / disk_car.geom.sector_size,
              "Enter the ending sector "
          ) * static_cast<uint64_t>(disk_car.geom.sector_size) +
          disk_car.geom.sector_size - new_partition.part_offset;
    }
    else if (check_command(current_cmd, "T,", 2) == 0)
    {
      //change_part_type_cli(disk_car, new_partition, current_cmd);
    }
    else if (new_partition.part_size > 0 &&
             new_partition.part_type_gpt != GPT_ENT_TYPE_UNUSED)
    {
      bool insert_error = insert_new_partition(list_part, new_partition, false);
      if (insert_error)
        return;
      new_partition.status = STATUS_PRIM;
      if (test_structure_gpt(list_part) != 0)
        new_partition.status = STATUS_DELETED;
    }
    /*@ assert valid_list_part(list_part); */
  }
}

static void set_next_status_gpt(const disk_t &disk_car, partition_t &partition)
{
  if (partition.status == STATUS_DELETED)
    partition.status = STATUS_PRIM;
  else
    partition.status = STATUS_DELETED;
}

static auto test_structure_gpt(const list_part_t &list_part) -> int
{ /* Return 1 if bad*/
  int res;
  list_part_t new_list_part;
  new_list_part = gen_sorted_partition_list(list_part);
  res           = is_part_overlapping(new_list_part);
  return res;
}

static auto is_part_known_gpt(const partition_t &partition) -> bool
{
  return partition.part_type_gpt != GPT_ENT_TYPE_UNUSED;
}

static void init_structure_gpt(const disk_t &disk_car, list_part_t &list_part,
                               const int verbose)
{
  list_part_t new_list_part;
  /* Create new list */
  for (partition_t &element : list_part)
    element.to_be_removed = false;
  for (auto element = list_part.begin(); element != list_part.end();
       element      = std::next(element))
  {
    for (auto element2 = std::next(element); element2 != list_part.end();
         element2      = std::next(element2))
    {
      if (element->part_offset + element->part_size - 1 >=
          element2->part_offset)
      {
        element->to_be_removed  = true;
        element2->to_be_removed = true;
      }
    }
    if (!element->to_be_removed)
      std::ignore = insert_new_partition(new_list_part, *element, false);
  }
  for (partition_t &element : new_list_part)
    element.status = STATUS_PRIM;
  if (test_structure_gpt(new_list_part))
  {
    for (partition_t &element : new_list_part)
      element.status = STATUS_DELETED;
  }
  list_part = new_list_part;
}

static auto check_part_gpt(disk_t &disk, const int verbose,
                           partition_t &partition, const bool saveheader) -> int
{
  int ret = 0;
  // unsigned int old_levels;
  // old_levels=log_set_levels(0);
  if (partition.part_type_gpt == GPT_ENT_TYPE_MS_BASIC_DATA ||
      partition.part_type_gpt == GPT_ENT_TYPE_MS_RESERVED)
  {
    ret = check_FAT(disk, partition, verbose);
    if (ret != 0)
      ret = check_exFAT(disk, partition);
    if (ret != 0)
      ret = check_NTFS(disk, partition, verbose, false);
    if (ret != 0)
      ret = check_ReFS(disk, partition);
    if (ret != 0)
      ret = check_linux(disk, partition, verbose);
    if (ret != 0)
      screen_buffer_add(
          "No FAT, NTFS, ext2, JFS, Reiser, cramfs or XFS marker\n"
      );
  }
  else if (partition.part_type_gpt == GPT_ENT_TYPE_LINUX_RAID)
  {
    ret = check_MD(disk, partition, verbose);
    if (ret != 0)
      screen_buffer_add("Invalid RAID superblock\n");
  }
  else if (partition.part_type_gpt == GPT_ENT_TYPE_LINUX_LVM)
  {
    ret = check_LVM(disk, partition, verbose);
    if (ret != 0)
      ret = check_LVM2(disk, partition, verbose);
    if (ret != 0)
      screen_buffer_add("No LVM or LVM2 structure\n");
  }
  else if (partition.part_type_gpt == GPT_ENT_TYPE_MAC_HFS)
  {
    ret = check_HFS(disk, partition, verbose);
    if (ret != 0)
      ret = check_HFSP(disk, partition, verbose);
    if (ret != 0)
      screen_buffer_add("No HFS or HFS+ structure\n");
  }
  else if (partition.part_type_gpt == GPT_ENT_TYPE_MAC_APFS)
  {
    ret = check_APFS(disk, partition);
    if (ret != 0)
      screen_buffer_add("No valid APFS structure\n");
  }
  else if (partition.part_type_gpt == GPT_ENT_TYPE_BEOS_BFS)
  {
    ret = check_BeFS(disk, partition);
    if (ret != 0)
      screen_buffer_add("No BFS structure\n");
  }
  // log_set_levels(old_levels);
  if (ret != 0)
  {
    log_error("check_part_gpt failed for partition");
    log_partition(disk, partition);
    aff_part_buffer(AFF_PART::ORDER | AFF_PART::STATUS, disk, partition);
    if (saveheader)
    {
      save_header(disk, partition, verbose);
    }
  }
  return ret;
}

static auto get_gpt_typename(const efi_guid_t part_type_gpt) -> std::string_view
{
  for (const auto &gpt_sys_type : gpt_sys_types)
    if (gpt_sys_type.part_type == part_type_gpt)
      return gpt_sys_type.name;
#ifndef DISABLED_FOR_FRAMAC
  log_info(
      "{:8x} {:04x} {:04x} {:02x} {:02x} {:02x} {:02x} {:02x} {:02x} {:02x} "
      "{:02x}",
      part_type_gpt.time_low, part_type_gpt.time_mid,
      part_type_gpt.time_hi_and_version,
      part_type_gpt.clock_seq_hi_and_reserved, part_type_gpt.clock_seq_low,
      part_type_gpt.node[0], part_type_gpt.node[1], part_type_gpt.node[2],
      part_type_gpt.node[3], part_type_gpt.node[4], part_type_gpt.node[5]
  );
#endif
  return "";
}

static auto get_partition_typename_gpt(const partition_t &partition) -> std::string_view
{
  return get_gpt_typename(partition.part_type_gpt);
}
#endif

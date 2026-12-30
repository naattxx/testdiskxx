/*

    File: partgptw.c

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

#include <cstddef>
#if !defined(SINGLE_PARTITION_TYPE) || defined(SINGLE_PARTITION_GPT)
#include <config.h>

#ifndef UUID_SYSTEM_GENERATOR
#include <algorithm>
#include <array>
#include <functional>
#include <random>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <tuple>
#include <span>
#include <uuid.h>
#include <utility>
#include "partgpt.hpp"
#include "src/common.hpp"
#include "src/crc.hpp"
#include "src/fnctdsk.hpp"
#include "src/log.hpp"
#include "src/unicode.hpp"
extern const arch_fnct_t arch_i386;

static void efi_generate_uuid(efi_guid_t *ent_uuid);

static void swap_uuid_and_efi_guid(efi_guid_t *guid)
{
  guid->time_low            = to_little_endian(guid->time_low);
  guid->time_mid            = to_little_endian(guid->time_mid);
  guid->time_hi_and_version = to_little_endian(guid->time_hi_and_version);
}

static void efi_generate_uuid(efi_guid_t *ent_uuid)
{
#ifdef UUID_SYSTEM_GENERATOR
  *ent_uuid = efi_guid_t::from(uuids::uuid_system_generator{}().as_bytes().data());
#else
  std::random_device rd;
  auto seed_data = std::array<int, std::mt19937::state_size> {};
  std::ranges::generate(seed_data, std::ref(rd));
  std::seed_seq seq(std::begin(seed_data), std::end(seed_data));
  std::mt19937 generator(seq);
  *ent_uuid = efi_guid_t::from(uuids::uuid_random_generator{generator}().as_bytes().data());
#endif
  swap_uuid_and_efi_guid(ent_uuid);
}

static auto find_gpt_entry(const uint64_t lba_start,
                           const struct gpt_ent *gpt_entries_org) -> int
{
  int i;
  if (gpt_entries_org == nullptr)
    return -1;
  for (i = 0; i < 128; i++)
  {
    if (gpt_entries_org[i].ent_lba_start == to_little_endian(lba_start) &&
        gpt_entries_org[i].ent_uuid != GPT_ENT_TYPE_UNUSED)
    {
      int j;
      for (j = 0; j < i; j++)
        if (gpt_entries_org[j].ent_uuid == gpt_entries_org[i].ent_uuid)
          return -1;
      return i;
    }
  }
  return -1;
}

static void partition_generate_gpt_entry(struct gpt_ent *gpt_entry,
                                         const partition_t &partition,
                                         const disk_t &disk_car,
                                         const struct gpt_ent *gpt_entries_org)
{
  const int entry = find_gpt_entry(partition.part_offset / disk_car.geom.sector_size,
                                   gpt_entries_org);
  gpt_entry->ent_type = partition.part_type_gpt;
  gpt_entry->ent_lba_start = to_little_endian(partition.part_offset / disk_car.geom.sector_size);
  gpt_entry->ent_lba_end =
      to_little_endian((partition.part_offset + partition.part_size - 1) /
           disk_car.geom.sector_size);
  std::ignore = str2UCSle(std::span<char16_t, sizeof(gpt_entry->ent_name) / 2>(
                reinterpret_cast<char16_t *>(gpt_entry->ent_name),
                sizeof(gpt_entry->ent_name) / 2
            ),
            partition.partname);
  if (entry >= 0)
    gpt_entry->ent_uuid = gpt_entries_org[entry].ent_uuid;
  else if (partition.part_uuid != GPT_ENT_TYPE_UNUSED)
    gpt_entry->ent_uuid = partition.part_uuid;
  else
    efi_generate_uuid(&gpt_entry->ent_uuid);
  gpt_entry->ent_attr = to_little_endian(0); /* May need fixing */
}

static auto write_part_gpt_i386(disk_t &disk_car, const list_part_t &list_part)
    -> int
{
  /* The Protective MBR has the same format as a legacy MBR. */
  list_part_t list_part_i386;
  uint64_t efi_psize              = disk_car.disk_size;
  partition_t const *part_mac     = nullptr;
  partition_t const *part_linux   = nullptr;
  partition_t const *part_windows = nullptr;
  for (const partition_t &element : list_part)
  {
    if (part_mac == nullptr && element.part_type_i386 == P_HFS)
      part_mac = &element;
    else if (part_linux == nullptr && element.part_type_i386 == P_LINUX)
      part_linux = &element;
    else if (part_windows == nullptr && element.part_type_i386 == P_NTFS)
      part_windows = &element;
  }
  if (part_mac != nullptr && (part_linux != nullptr || part_windows != nullptr))
  { /* For bootcamp, the layout should be
     * 1 EFI
     * 2 MacOS X
     * 3 Linux if any
     * 4 Windows
     */
    {
      partition_t new_partition = *part_mac;
      new_partition.arch        = &arch_i386;
      new_partition.status      = STATUS_PRIM;
      new_partition.order       = 2;
      bool insert_error =
          insert_new_partition(list_part_i386, new_partition, false);
      if (!insert_error && efi_psize > new_partition.part_offset)
        efi_psize = new_partition.part_offset;
    }
    if (part_linux != nullptr)
    {
      partition_t new_partition = *part_linux;
      new_partition.arch        = &arch_i386;
      new_partition.status      = STATUS_PRIM;
      new_partition.order       = 3;
      bool insert_error =
          insert_new_partition(list_part_i386, new_partition, false);
      if (!insert_error && efi_psize > new_partition.part_offset)
        efi_psize = new_partition.part_offset;
    }
    if (part_windows != nullptr)
    {
      partition_t new_partition = *part_windows;
      new_partition.arch        = &arch_i386;
      new_partition.status      = STATUS_PRIM;
      new_partition.order       = 4;
      bool insert_error =
          insert_new_partition(list_part_i386, new_partition, false);
      if (!insert_error && efi_psize > new_partition.part_offset)
        efi_psize = new_partition.part_offset;
    }
    {
      partition_t new_partition(nullptr);
      new_partition.status         = STATUS_PRIM;
      new_partition.order          = 1;
      new_partition.part_type_i386 = 0xee;
      new_partition.part_offset    = disk_car.geom.sector_size;
      new_partition.part_size      = efi_psize - new_partition.part_offset;
      std::ignore = insert_new_partition(list_part_i386, new_partition, false);
    }
  }
  else
  { /* The Protective MBR contains one partition entry of OS type 0xEE and
     * reserves the entire space used on the disk by the GPT partitions,
     * including all headers.
     */
    partition_t new_partition(nullptr);
    new_partition.status         = STATUS_PRIM;
    new_partition.order          = 1;
    new_partition.part_type_i386 = 0xee;
    new_partition.part_offset    = disk_car.geom.sector_size;
    new_partition.part_size = disk_car.disk_size - new_partition.part_offset;
    std::ignore = insert_new_partition(list_part_i386, new_partition, false);
  }
  arch_i386.write_part(disk_car, list_part_i386, false, 0);
  return 0;
}

auto write_part_gpt(disk_t &disk_car, const list_part_t &list_part,
                    const bool ro, const int verbose) -> int
{
  struct gpt_hdr *gpt;
  struct gpt_ent *gpt_entries;
  struct gpt_hdr *gpt_org;
  struct gpt_ent *gpt_entries_org;
  const unsigned int hdr_entries      = 128;
  const unsigned int gpt_entries_size = hdr_entries * sizeof(struct gpt_ent);
  if (ro)
    return 0;
  gpt_entries_org = new struct gpt_ent[hdr_entries];
  disk_car.pread(disk_car, std::as_writable_bytes(std::span(gpt_entries_org, hdr_entries)),
                 2 * disk_car.geom.sector_size);

  gpt_entries = new struct gpt_ent[hdr_entries];
  for (const partition_t &element : list_part)
  {
    if (element.order > 0 && element.order <= hdr_entries)
    {
      partition_generate_gpt_entry(&gpt_entries[element.order - 1], element,
                                   disk_car, gpt_entries_org);
    }
  }
  gpt = std::start_lifetime_as<struct gpt_hdr>(
      new std::byte[disk_car.geom.sector_size]
  );
  gpt_org = std::start_lifetime_as<struct gpt_hdr>(
      new std::byte[disk_car.geom.sector_size]
  );
  if (std::cmp_equal(
          disk_car.pread(disk_car,
                         std::span(reinterpret_cast<std::byte *>(gpt_org),
                                   disk_car.geom.sector_size),
                         disk_car.geom.sector_size),
          disk_car.geom.sector_size
      ))
    gpt->hdr_guid = gpt_org->hdr_guid;
  else
    efi_generate_uuid(&gpt->hdr_guid);

  memcpy(gpt->hdr_sig, GPT_HDR_SIG, 8);
  gpt->hdr_revision  = to_little_endian(GPT_HDR_REVISION);
  gpt->hdr_size      = to_little_endian(92);
  gpt->hdr_entries   = to_little_endian(hdr_entries);
  gpt->hdr_entsz     = to_little_endian(sizeof(struct gpt_ent));
  gpt->__reserved    = to_little_endian(0);
  gpt->hdr_lba_start = to_little_endian(1 + gpt_entries_size / disk_car.geom.sector_size + 1);
  gpt->hdr_lba_end =
      to_little_endian((disk_car.disk_size - 1 - gpt_entries_size) / disk_car.geom.sector_size -
           1);
  gpt->hdr_crc_table =
      to_little_endian(get_crc32(std::span(reinterpret_cast<const unsigned char*>(gpt_entries), gpt_entries_size), 0xFFFFFFFF) ^ 0xFFFFFFFF);
  gpt->hdr_lba_self  = to_little_endian(1);
  gpt->hdr_lba_alt   = to_little_endian((disk_car.disk_size - 1) / disk_car.geom.sector_size);
  gpt->hdr_lba_table = to_little_endian(1 + 1);
  gpt->hdr_crc_self  = to_little_endian(0);
  gpt->hdr_crc_self =
      to_little_endian(get_crc32(std::span(reinterpret_cast<const unsigned char*>(gpt), to_little_endian(gpt->hdr_size)), 0xFFFFFFFF) ^ 0xFFFFFFFF);

#ifdef DEBUG_GPT
  dump2_log(gpt_entries, gpt_entries_org, gpt_entries_size);
  dump2_log(gpt, gpt_org, disk_car->sector_size);
#endif

  if (std::cmp_not_equal(disk_car.pwrite(disk_car,
                                         std::as_bytes(std::span(gpt_entries,
                                                                 hdr_entries)),
                                         to_little_endian(gpt->hdr_lba_table) *
                                             disk_car.geom.sector_size),
                         gpt_entries_size))
  {
    delete[] gpt_org;
    delete[] gpt_entries_org;
    delete[] gpt;
    delete[] gpt_entries;
    return 1;
  }
  if (std::cmp_not_equal(
          disk_car.pwrite(disk_car,
                          std::span(reinterpret_cast<std::byte *>(gpt),
                                    disk_car.geom.sector_size),
                          to_little_endian(gpt->hdr_lba_self) *
                              disk_car.geom.sector_size),
          disk_car.geom.sector_size
      ))
  {
    delete[] gpt_org;
    delete[] gpt_entries_org;
    delete[] gpt;
    delete[] gpt_entries;
    return 1;
  }
  gpt->hdr_lba_self = to_little_endian((disk_car.disk_size - 1) / disk_car.geom.sector_size);
  gpt->hdr_lba_alt  = to_little_endian(1);
  gpt->hdr_lba_table =
      to_little_endian((disk_car.disk_size - 1 - gpt_entries_size) / disk_car.geom.sector_size);
  gpt->hdr_crc_self = to_little_endian(0);
  gpt->hdr_crc_self =
      to_little_endian(get_crc32(std::span(reinterpret_cast<const unsigned char*>(gpt), to_little_endian(gpt->hdr_size)), 0xFFFFFFFF) ^ 0xFFFFFFFF);
  if (std::cmp_not_equal(disk_car.pwrite(disk_car,
                                         std::as_bytes(std::span(gpt_entries,
                                                                 hdr_entries)),
                                         to_little_endian(gpt->hdr_lba_table) *
                                             disk_car.geom.sector_size),
                         gpt_entries_size))
  {
    delete[] gpt_org;
    delete[] gpt_entries_org;
    delete[] gpt;
    delete[] gpt_entries;
    return 1;
  }
  if (std::cmp_not_equal(
          disk_car.pwrite(disk_car,
                          std::span(reinterpret_cast<std::byte *>(gpt),
                                    disk_car.geom.sector_size),
                          to_little_endian(gpt->hdr_lba_self) *
                              disk_car.geom.sector_size),
          disk_car.geom.sector_size
      ))
  {
    delete[] gpt_org;
    delete[] gpt_entries_org;
    delete[] gpt;
    delete[] gpt_entries;
    return 1;
  }
  delete[] gpt_org;
  delete[] gpt_entries_org;
  delete[] gpt;
  delete[] gpt_entries;
  write_part_gpt_i386(disk_car, list_part);
  disk_car.sync(disk_car);
  return 0;
}
#endif

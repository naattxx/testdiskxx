/*

    File: fat_dir.c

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

#include "src/dir_common.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <config.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <expected>
#include <fstream>
#include <ios>
#include <memory>
#include <span>
#include <vector>
#if __has_include(<sys/stat.h>)
#include <sys/stat.h>
#endif
#include <cerrno>
#include <utility>
#include "fat.hpp"
#include "fat_common.hpp"
#include "fat_dir.hpp"
#include "src/common.hpp"
#include "src/dir.hpp"
#include "src/intrf.hpp"
#include "src/lang.h"
#include "src/log.hpp"
#include "src/setdate.hpp"
#include <ranges>

#define MSDOS_MKMODE(a, m)                                                   \
  (((m) & (((a) & ATTR_RO) ? LINUX_S_IRUGO | LINUX_S_IXUGO : LINUX_S_IRWXUGO)) | \
   (((a) & ATTR_DIR) ? LINUX_S_IFDIR : LINUX_S_IFREG))
struct fat_dir_struct : dir_data_t
{
  struct fat_boot_sector *boot_sector;
  auto get_dir(disk_t &disk_car, const partition_t &partition,
                  const unsigned long int first_inode, dir_list_t &list) -> int final;
  auto copy_file(disk_t &disk_car, const partition_t &partition,
                            const file_info_t &file) -> copy_file_t final;
  void close() final;
};

/*@
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @ requires \valid_read(partition);
  @ requires valid_partition(partition);
  @ requires \valid_read(dir_data);
  @ requires \valid_read(fat_header);
  @ requires \valid(dir_list);
  @ requires \separated(disk_car, partition, dir_data, fat_header, dir_list);
  @ decreases 0;
  @*/
static auto fat1x_rootdir(disk_t &disk_car, const partition_t &partition,
                          const dir_data_t &dir_data,
                          const struct fat_boot_sector *fat_header,
                          dir_list_t &dir_list) -> int;

/*@
  @ requires len > 0;
  @ requires \valid_read(src + (0 .. 2*len-1));
  @ requires \valid((char *)dst + (0 .. 2*len-1));
  @*/
static inline void fat16_towchar(wchar_t *dst, const uint8_t *src, size_t len)
{
  /*@
    @ loop assigns len, *dst, dst, src;
    @ loop variant len;
    @*/
  while (len--)
  {
    *dst++ = src[0] | (static_cast<unsigned>(src[1]) << 8u);
    src += 2;
  }
}

auto dir_fat_aux(const std::span<unsigned char> buffer,
                 const unsigned int param, dir_list_t &dir_list) -> int
{
  const auto *dir_entry =
      std::start_lifetime_as<struct msdos_dir_entry>(buffer.data());
  std::array<wchar_t, 1000> unicode;
  unsigned char long_slots;
  unsigned int inode;
#ifndef DISABLED_FOR_FRAMAC
GetNew:
  file_status status{};
  long_slots = 0;
  unicode[0] = 0;
  if (dir_entry->attr == ATTR_EXT && dir_entry->name[0] == DELETED_FLAG &&
      (param & FLAG_LIST::DELETED) == FLAG_LIST::DELETED)
  {
  ParseLongDeleted:
    const struct msdos_dir_entry *initial_dir_entry = dir_entry;
    const auto *dir_slot =
        std::start_lifetime_as<struct msdos_dir_slot>(dir_entry);
    uint8_t alias_checksum = dir_slot->alias_checksum;
    long_slots = 0;
    /* The number of slot has been overwritten, try to find it */
    while (true)
    {
      if (reinterpret_cast<const void *>(dir_entry) >=
          reinterpret_cast<const void *>(buffer.data() + buffer.size()))
        return 0;
      dir_slot = std::start_lifetime_as<struct msdos_dir_slot>(dir_entry);
      if (dir_entry->name[0] != DELETED_FLAG)
        goto GetNew;
      if (dir_slot->attr != ATTR_EXT)
        goto ParseLongDeletedNext;
      if (dir_slot->alias_checksum != alias_checksum)
        goto ParseLongDeleted;
      dir_entry++;
      long_slots++;
    }
  ParseLongDeletedNext:
    if ((dir_entry->attr & ATTR_VOLUME) != 0)
    {
      long_slots = 0;
      goto RecEnd;
    }
    {
      dir_slot = std::start_lifetime_as<struct msdos_dir_slot>(initial_dir_entry);
      unicode[long_slots * 13] = 0;
      for (unsigned char slot = long_slots; slot != 0;)
      {
        slot--;
        const int offset = slot * 13;
        fat16_towchar(unicode.data() + offset, dir_slot->name0_4, 5);
        fat16_towchar(unicode.data() + offset + 5, dir_slot->name5_10, 6);
        fat16_towchar(unicode.data() + offset + 11, dir_slot->name11_12, 2);
        dir_slot++;
      }
    }
    /* The first char of the short filename has been overwritten,
       use the uppercase version of the first char from the unicode filename
     */
    uint8_t sum = std::ranges::fold_left(
        std::views::concat(dir_entry->name | std::views::drop(1), dir_entry->ext),
        toupper(unicode[0]), [](uint8_t sum, uint8_t i) -> uint8_t {
          return (((sum & 1u) << 7u) | ((sum & 0xFEu) >> 1u)) + i;
        }
    );
    /* If checksum don't match, use the short filename */
    if (sum != alias_checksum)
      long_slots = 0;
    else
      status = file_status{.deleted=true};
  }
  else if (dir_entry->attr == ATTR_EXT)
  {
    uint8_t alias_checksum;
  ParseLong:
    const auto *dir_slot = std::start_lifetime_as<struct msdos_dir_slot>(dir_entry);
    uint8_t id = dir_slot->id;
    if ((id & 0x40u) == 0)
      goto RecEnd;
    {
      unsigned char slots = id & ~0x40u;

      if (slots > 20 || slots == 0) /* ceil(256 * 2 / 26) */
        goto RecEnd;
      long_slots     = slots;
      alias_checksum = dir_slot->alias_checksum;

      unsigned char slot = slots;
      while (true)
      {
        slot--;
        int offset = slot * 13;

        fat16_towchar(unicode.data() + offset, dir_slot->name0_4, 5);
        fat16_towchar(unicode.data() + offset + 5, dir_slot->name5_10, 6);
        fat16_towchar(unicode.data() + offset + 11, dir_slot->name11_12, 2);

        if ((dir_slot->id & 0x40u) != 0)
        {
          unicode[offset + 13] = 0;
        }
        dir_entry++;
        if (reinterpret_cast<const void *>(dir_entry) >=
            reinterpret_cast<const void *>(buffer.data() + buffer.size()))
          return 0;
        if (slot == 0)
          break;
        dir_slot = std::start_lifetime_as<struct msdos_dir_slot>(dir_entry);
        if (dir_slot->attr != ATTR_EXT)
        {
          long_slots = 0;
          goto RecEnd; /* XXX */
        }
        if ((dir_slot->id & ~0x40u) != slot)
          goto ParseLong;
        if (dir_slot->alias_checksum != alias_checksum)
          goto ParseLong;
      }
    }
    if (dir_entry->attr == ATTR_EXT)
      goto ParseLong;
    if (IS_FREE(dir_entry->name) || ((dir_entry->attr & ATTR_VOLUME) != 0))
    {
      long_slots = 0;
      goto RecEnd;
    }
    uint8_t sum = std::ranges::fold_left(
        std::views::concat(dir_entry->name, dir_entry->ext), 0,
        [](uint8_t sum, uint8_t i) -> uint8_t {
          return (((sum & 1u) << 7u) | ((sum & 0xFEu) >> 1u)) + i;
        }
    );
    if (sum != alias_checksum)
      long_slots = 0;
  }
RecEnd:
  inode = (static_cast<unsigned>(to_little_endian(dir_entry->starthi)) << 16u) | to_little_endian(dir_entry->start);
  if ((param & FLAG_LIST::MASK12) != 0)
    inode &= 0xfffu;
  else if ((param & FLAG_LIST::MASK16) != 0)
    inode &= 0xffffu;
  else
    inode &= 0xfffffffu;
  if (long_slots == 0 && dir_entry->attr != ATTR_EXT)
  { /* short name 8.3 */
    const auto not_space = [](uint8_t c) -> bool { return c != ' '; };

    auto res = std::ranges::copy(dir_entry->name | std::views::take_while(not_space),
                                 unicode.begin());
    if (dir_entry->ext[0] != ' ')
    {
      res = std::ranges::copy(
          std::views::concat(std::views::single('.'),
                             dir_entry->ext | std::views::take_while(not_space)),
          res.out
      );
    }
    *res.out = L'\0';

    if (unicode[0] == DELETED_FLAG &&
        (param & FLAG_LIST::DELETED) == FLAG_LIST::DELETED && inode != 0 &&
        std::ranges::none_of(dir_entry->name | std::views::drop(1),
                             [](uint8_t ch) -> bool { return ch == '\0'; }))
    {
      status = file_status{.deleted=true};
      if ((dir_entry->attr & ATTR_DIR) == ATTR_DIR &&
          ((dir_list.empty() && unicode[1] == L'\0') ||
           (dir_list.size() == 1 && unicode[1] == L'.' && unicode[2] == L'\0')))
        unicode[0] = L'.'; /* "." and ".." are the first two entries */
      else
        unicode[0] = L'_';
    }
  }
  if (((dir_entry->attr != ATTR_EXT) || (long_slots != 0)) &&
      !(dir_entry->attr & ATTR_VOLUME))
  {
    if (unicode[0] == 0)
      return 0;
    if (unicode[0] != DELETED_FLAG)
    {
      bool is_utf8 = true;
      if (std::wctomb(nullptr, 0) < 0)
        is_utf8 = false;
      file_info_t new_file;
      new_file.name.reserve(DIR_NAME_LEN);
      for (unsigned int i = 0, o = 0; o < DIR_NAME_LEN - 2 && unicode[i] != 0; i++)
      {
        if (is_utf8 && unicode[i] > 0x7f)
        {
          const int sizec = std::wctob(unicode[i]);
          if (sizec <= 0)
          {
            new_file.name += unicode[i];
            is_utf8 = false;
          }
          else
            o += sizec;
        }
        else
          new_file.name += unicode[i];
      }
      new_file.name += '\0';
      new_file.st_ino  = inode;
      new_file.st_mode =
          MSDOS_MKMODE(dir_entry->attr,
                       (LINUX_S_IRWXUGO & ~(LINUX_S_IWGRP | LINUX_S_IWOTH)));
      new_file.st_uid  = 0;
      new_file.st_gid  = 0;
      new_file.st_size = to_little_endian(dir_entry->size);
      //      new_file->st_blksize=cluster_size;
      new_file.td_atime = new_file.td_ctime = new_file.td_mtime =
          date_dos2unix(to_little_endian(dir_entry->time), to_little_endian(dir_entry->date));
      new_file.status = status;
      /* log_debug("fat: new file %s de=%p
       * size={}\n",new_file.name,de,to_little_endian(de->size)); */
      dir_list.push_back(new_file);
    }
  }
  dir_entry++;
  if (reinterpret_cast<const void *>(dir_entry) <
          reinterpret_cast<const void *>(buffer.data() + buffer.size() - 1) &&
      dir_entry->name[0] != static_cast<int8_t>(0))
    goto GetNew;
#endif
  return 0;
}

enum fat_method_t : uint8_t
{
  FAT_FOLLOW_CLUSTER,
  FAT_NEXT_FREE_CLUSTER,
  FAT_NEXT_CLUSTER,
};

/*@
  @ terminates \true;
  @ assigns \nothing;
  @*/
static auto is_EOC(const unsigned int cluster, const upart_type_t upart_type)
    -> bool
{
  if (upart_type == UP_FAT12)
    return ((cluster & 0x0ff8u) == static_cast<unsigned>(FAT12_EOC));
  if (upart_type == UP_FAT16)
    return ((cluster & 0x0fff8u) == static_cast<unsigned>(FAT16_EOC));
  return ((cluster & 0xffffff8u) == static_cast<unsigned>(FAT32_EOC));
}

#define NBR_ENTRIES_MAX 65536

/*@
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @ requires \valid_read(partition);
  @ requires valid_partition(partition);
  @ requires \valid_read(dir_data);
  @ requires \valid(dir_list);
  @ requires \separated(disk_car, partition, dir_data, dir_list);
  @ decreases 0;
  @*/
auto fat_dir_struct::get_dir(disk_t &disk_car, const partition_t &partition,
                             const unsigned long int first_cluster,
                             dir_list_t &dir_list) -> int
{
  const struct fat_boot_sector *fat_header = boot_sector;
  unsigned int cluster                     = first_cluster;
  if (fat_header->sectors_per_cluster < 1)
  {
#ifndef DISABLED_FOR_FRAMAC
    log_error("FAT: Can't list files, bad cluster size.\n");
#endif
    return -1;
  }
  if (fat_sector_size(fat_header) == 0)
  {
#ifndef DISABLED_FOR_FRAMAC
    log_error("FAT: Can't list files, bad sector size.\n");
#endif
    return -1;
  }
  if (cluster == 0)
  {
    if (partition.upart_type != UP_FAT32)
      return fat1x_rootdir(disk_car, partition, *this, fat_header, dir_list);
    if (to_little_endian(fat_header->root_cluster) < 2)
    {
#ifndef DISABLED_FOR_FRAMAC
      log_error("FAT32: Can't list files, bad root cluster.\n");
#endif
      return -1;
    }
    cluster = to_little_endian(fat_header->root_cluster);
  }
  if (get_next_cluster(disk_car, partition, partition.upart_type,
                       to_little_endian(fat_header->reserved), cluster) == 0)
  {
#ifndef DISABLED_FOR_FRAMAC
    log_warning("FAT: Directory entry is marked as free.\n");
#endif
  }
  {
    const unsigned int cluster_size =
        fat_header->sectors_per_cluster * fat_sector_size(fat_header);
    std::array<unsigned char, 32 * NBR_ENTRIES_MAX> buffer_dir;
    unsigned int nbr_cluster;
    const unsigned int nbr_cluster_max = 32 * NBR_ENTRIES_MAX / cluster_size;
    int stop                           = 0;
    uint64_t start_fat1, start_data, part_size;
    unsigned long int no_of_cluster, fat_length;
    fat_method_t fat_meth = FAT_FOLLOW_CLUSTER;
    fat_length = to_little_endian(fat_header->fat_length) > 0
                   ? to_little_endian(fat_header->fat_length)
                   : to_little_endian(fat_header->fat32_length);
    part_size  = (fat_sectors(fat_header) > 0 ? fat_sectors(fat_header)
                                              : to_little_endian(fat_header->total_sect));
    start_fat1 = to_little_endian(fat_header->reserved);
    start_data = start_fat1 + fat_header->fats * fat_length +
                 (get_dir_entries(fat_header) * 32 + disk_car.sector_size - 1) /
                     disk_car.sector_size;
    no_of_cluster = (part_size - start_data) / fat_header->sectors_per_cluster;
    nbr_cluster   = 0;
    while (!is_EOC(cluster, partition.upart_type) && cluster >= 2 &&
           nbr_cluster < nbr_cluster_max && stop == 0)
    {
      const uint64_t start =
          partition.part_offset +
          (start_data + (cluster - 2) * fat_header->sectors_per_cluster) *
              fat_sector_size(fat_header);
      //      if(dir_data->verbose>0)
      {
#ifndef DISABLED_FOR_FRAMAC
        log_info("FAT: cluster={}(0x%x), pos={}\n", cluster, cluster,
                 (long unsigned)(start / fat_sector_size(fat_header)));
#endif
      }
      if (std::cmp_not_equal(disk_car.pread(disk_car,
                                            buffer_dir.data() + static_cast<uint64_t>(
                                                             cluster_size
                                                         ) * nbr_cluster,
                                            cluster_size, start),
                             cluster_size))
      {
#ifndef DISABLED_FOR_FRAMAC
        log_error("FAT: Can't read directory cluster.\n");
#endif
        stop = 1;
      }
      if (stop == 0 && nbr_cluster == 0 &&
          (partition.upart_type != UP_FAT32 || first_cluster != 0) &&
          (buffer_dir[0] != '.' || buffer_dir[0x20] != '.' ||
           buffer_dir[0x21] != '.'))
      {
        stop = 1;
      }
      if (stop == 0)
      {
        if (fat_meth == FAT_FOLLOW_CLUSTER)
        {
          const unsigned int next_cluster =
              get_next_cluster(disk_car, partition, partition.upart_type,
                               start_fat1, cluster);
          if ((next_cluster >= 2 && next_cluster <= no_of_cluster + 2) ||
              is_EOC(next_cluster, partition.upart_type))
            cluster = next_cluster;
          else if (next_cluster == 0)
          {
#if 0
	    /* FIXME: experimental */
	    if(cluster==first_cluster && (dir_data->param & FLAG_LIST::DELETED)==FLAG_LIST::DELETED)
	      fat_meth=FAT_NEXT_FREE_CLUSTER;	/* Recovery of a deleted directory */
	    else
	      cluster=0;			/* Stop directory listing */
#else
            cluster = 0; /* Stop directory listing */
#endif
          }
          else
            fat_meth = FAT_NEXT_CLUSTER; /* FAT is corrupted, don't trust it */
        }
        if (fat_meth == FAT_NEXT_CLUSTER)
          cluster++;
        else if (fat_meth == FAT_NEXT_FREE_CLUSTER)
        { /* Deleted directories are composed of "free" clusters */
          while (++cluster < no_of_cluster + 2 &&
                 get_next_cluster(disk_car, partition, partition.upart_type,
                                  start_fat1, cluster) != 0)
            ;
        }
        nbr_cluster++;
      }
    }
    if (nbr_cluster > 0)
      dir_fat_aux(buffer_dir | std::views::take(cluster_size * nbr_cluster),
                  param, dir_list);
    return 0;
  }
}

static auto fat1x_rootdir(disk_t &disk_car, const partition_t &partition,
                          const dir_data_t &dir_data,
                          const struct fat_boot_sector *fat_header,
                          dir_list_t &dir_list) -> int
{
  const unsigned int root_size =
      (get_dir_entries(fat_header) * 32 + disk_car.sector_size - 1) /
      disk_car.sector_size * disk_car.sector_size;
  if (root_size == 0)
    return -1;
#ifndef DISABLED_FOR_FRAMAC
  if (dir_data.verbose > 1)
  {
     log_trace("fat1x_rootdir root_size={} sectors",root_size/disk_car.sector_size);
  }
#endif
  {
    int res;
    uint64_t start;
    std::vector<unsigned char> buffer_dir(root_size);
    start      = partition.part_offset +
                 static_cast<uint64_t>((to_little_endian(fat_header->reserved) +
                                        fat_header->fats *
                                            to_little_endian(fat_header->fat_length)) *
                                       disk_car.sector_size);
    if (std::cmp_not_equal(
            disk_car.pread(disk_car, buffer_dir.data(), root_size, start), root_size
        ))
    {
#ifndef DISABLED_FOR_FRAMAC
      log_error("FAT 1x: Can't read root directory.\n");
#endif
      /* Don't return yet, it may have been a partial read */
    }
    res = dir_fat_aux(buffer_dir, dir_data.param, dir_list);
    return res;
  }
}

auto dir_partition_fat_init(disk_t &disk_car, const partition_t &partition,
                            const int verbose)
    -> std::expected<dir_data_t*, dir_partition_t>
{
  static fat_boot_sector *buffer;
  buffer = new struct fat_boot_sector;
  if (disk_car.pread(disk_car, buffer, FAT1x_BOOT_SECTOR_SIZE, partition.part_offset) != FAT1x_BOOT_SECTOR_SIZE)
  {
#ifndef DISABLED_FOR_FRAMAC
    log_error("Can't read FAT boot sector.\n");
#endif
    delete buffer;
    return std::unexpected(DIR_PART_EIO);
  }
  set_secwest();
  auto *dir_data = new fat_dir_struct;
  dir_data->current_directory = "/";
  dir_data->current_inode = 0;
  dir_data->param         = FLAG_LIST::DELETED;
  if (partition.upart_type == UP_FAT12)
    dir_data->param |= FLAG_LIST::MASK12;
  else if (partition.upart_type == UP_FAT16)
    dir_data->param |= FLAG_LIST::MASK16;
  dir_data->verbose          = verbose;
  dir_data->capabilities     = CAPA_LIST::DELETED;
  dir_data->local_dir.clear();
  dir_data->boot_sector = buffer;
  return {dir_data};
}

void fat_dir_struct::close()
{
  delete boot_sector;
}

/*@
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @ requires \valid_read(partition);
  @ requires valid_partition(partition);
  @ requires \valid(dir_data);
  @ requires \valid_read(file);
  @ requires \separated(disk_car, partition, dir_data, file);
  @ decreases 0;
  @*/
auto fat_dir_struct::copy_file(disk_t &disk_car, const partition_t &partition,
                               const file_info_t &file) -> copy_file_t
{
  char *new_file;
  const struct fat_boot_sector *fat_header = boot_sector;
  const unsigned int sectors_per_cluster   = fat_header->sectors_per_cluster;
  const unsigned int block_size =
      fat_sector_size(fat_header) * sectors_per_cluster;
  auto *buffer_file = new char[block_size];
  unsigned int cluster;
  unsigned int file_size = file.st_size;
  fat_method_t fat_meth  = FAT_FOLLOW_CLUSTER;
  uint64_t start_fat1, start_data, part_size;
  unsigned long int no_of_cluster, fat_length;
  std::ofstream f_out =
      fopen_local(&new_file, local_dir.string().c_str(), current_directory.string().c_str());
  if (!f_out.is_open())
  {
#ifndef DISABLED_FOR_FRAMAC
    log_critical("Can't create file {}: ", new_file);
#endif
    delete new_file;
    delete[] buffer_file;
    return CP_CREATE_FAILED;
  }
  cluster    = file.st_ino;
  fat_length = to_little_endian(fat_header->fat_length) > 0
                 ? to_little_endian(fat_header->fat_length)
                 : to_little_endian(fat_header->fat32_length);
  part_size  = (fat_sectors(fat_header) > 0 ? fat_sectors(fat_header)
                                            : to_little_endian(fat_header->total_sect));
  start_fat1 = to_little_endian(fat_header->reserved);
  start_data = start_fat1 + fat_header->fats * fat_length +
               (get_dir_entries(fat_header) * 32 + disk_car.sector_size - 1) /
                   disk_car.sector_size;
  no_of_cluster = (part_size - start_data) / sectors_per_cluster;
#ifndef DISABLED_FOR_FRAMAC
  log_trace("fat_copy dst={} first_cluster={} ({}) size={}", new_file,
        cluster,
        (long long unsigned)start_data+(cluster-2)*sectors_per_cluster,
        (long unsigned)file_size);
#endif

  f_out.exceptions(std::ios::badbit);
  /*@
    @ loop variant file_size;
    @*/
  while (cluster >= 2 && cluster <= no_of_cluster + 2 && file_size > 0)
  {
    const uint64_t start = partition.part_offset +
                           (start_data + (cluster - 2) * sectors_per_cluster) *
                               fat_sector_size(fat_header);
    unsigned int toread  = block_size;
    toread               = std::min(toread, file_size);
    if (std::cmp_not_equal(disk_car.pread(disk_car, buffer_file, toread, start),
                           toread))
    {
#ifndef DISABLED_FOR_FRAMAC
      log_error("fat_copy: Can't read cluster {}.\n", cluster);
#endif
    }
    try {
      f_out.write(buffer_file, toread);
    } catch (std::ios::failure &e) {
#ifndef DISABLED_FOR_FRAMAC
      log_error("fat_copy: failed to write data {}", e.what());
#endif
      set_date(new_file, file.td_atime, file.td_mtime);
      delete new_file;
      delete[] buffer_file;
      return CP_NOSPACE;
    }
    file_size -= toread;
    if (file_size > 0)
    {
      if (fat_meth == FAT_FOLLOW_CLUSTER)
      {
        const unsigned int next_cluster =
            get_next_cluster(disk_car, partition, partition.upart_type,
                             start_fat1, cluster);
        if (next_cluster >= 2 && next_cluster <= no_of_cluster + 2)
          cluster = next_cluster;
        else if (cluster == file.st_ino && next_cluster == 0)
          fat_meth = FAT_NEXT_FREE_CLUSTER; /* Recovery of a deleted file */
        else
          fat_meth = FAT_NEXT_CLUSTER; /* FAT is corrupted, don't trust it */
      }
      if (fat_meth == FAT_NEXT_CLUSTER)
        cluster++;
      else if (fat_meth == FAT_NEXT_FREE_CLUSTER)
      { /* Deleted file are composed of "free" clusters */
        while (++cluster < no_of_cluster + 2 &&
               get_next_cluster(disk_car, partition, partition.upart_type,
                                start_fat1, cluster) != 0)
          ;
      }
    }
  }
  set_date(new_file, file.td_atime, file.td_mtime);
  delete new_file;
  delete[] buffer_file;
  return CP_OK;
}

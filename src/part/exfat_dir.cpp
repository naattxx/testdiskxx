/*

    File: exfat_dir.c

    Copyright (C) 2011 Christophe GRENIER <grenier@cgsecurity.org>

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
#include "src/unicode.hpp"
#include <algorithm>
#include <config.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>
#include <cstring>
#if __has_include("sys/stat.h")
#include <sys/stat.h>
#endif
#include <utility>
#include "exfat.hpp"
#include "exfat_dir.hpp"
#include "fat_common.hpp"
#include "src/common.hpp"
#include "src/dir.hpp"
#include "src/log.hpp"
#include "src/setdate.hpp"

#define EXFAT_MKMODE(a, m)                                                   \
  (((m) & (((a) & ATTR_RO) ? LINUX_S_IRUGO | LINUX_S_IXUGO : LINUX_S_IRWXUGO)) | \
   (((a) & ATTR_DIR) ? LINUX_S_IFDIR : LINUX_S_IFREG))
struct exfat_dir_struct : dir_data_t
{
  struct exfat_super_block *boot_sector;
  auto get_dir(disk_t &disk_car, const partition_t &partition,
                const unsigned long int first_inode, dir_list_t &list) -> int final;
  auto copy_file(disk_t &disk_car, const partition_t &partition,
                          const file_info_t &file) -> copy_file_t final;
  void close() final;
};

static auto exfat_get_next_cluster(disk_t &disk_car,
                                   const partition_t &partition,
                                   const uint64_t offset,
                                   const unsigned int cluster) -> unsigned int
{
  std::vector<std::byte> buffer(disk_car.geom.sector_size);
  unsigned int next_cluster;
  const auto *p32         = reinterpret_cast<const uint32_t *>(buffer.data());
  const uint64_t offset_s = cluster / (disk_car.geom.sector_size / 4);
  const uint64_t offset_o = cluster % (disk_car.geom.sector_size / 4);
  if (std::cmp_not_equal(disk_car.pread(disk_car, buffer,
                                        partition.part_offset + offset +
                                            offset_s * disk_car.geom.sector_size),
                         disk_car.geom.sector_size))
  {
    log_error("exfat_get_next_cluster read error");
    return 0;
  }
  /* 0x00000000: free cluster
   * 0xFFFFFFF7: bad cluster
   * 0xFFFFFFFF: EOC End of cluster
   * */
  next_cluster = to_little_endian(p32[offset_o]);
  return next_cluster;
}

static auto dir_exfat_aux(const unsigned char *buffer, const unsigned int size,
                          const exfat_dir_struct &dir_data, dir_list_t &dir_list)
    -> int
{
  /*
   * 0x83 Volume label
   * 0x81 Allocation bitmap
   * 0x82 Upcase tabel
   * 0x85 File			-> 0x05
   * 0xC0 Stream extension	-> 0x40
   * 0xC1 File name extension	-> 0x41
   * 0xA0 Volume GUID
   * 0xA1 TexFAT padding
   * 0xE2 Windows CE ACL
   *
   */
  std::optional<file_info_t&> current_file;
  unsigned int offset    = 0;
  unsigned int sec_count = 0;
  for (offset = 0; offset < size; offset += 0x20)
  {
    if ((buffer[offset] & 0x80u) == 0 &&
        (dir_data.param & FLAG_LIST::DELETED) != FLAG_LIST::DELETED)
      continue;
    if ((buffer[offset] & 0x7fu) == 0x05)
    { /* File directory entry */
      const auto *entry =
          std::start_lifetime_as<struct exfat_file_entry>(&buffer[offset]);
      file_info_t new_file;
      sec_count        = entry->sec_count;
      new_file.st_ino  = 0;
      new_file.st_mode =
          EXFAT_MKMODE(entry->attr,
                       (LINUX_S_IRWXUGO & ~(LINUX_S_IWGRP | LINUX_S_IWOTH)));
      new_file.st_uid   = 0;
      new_file.st_gid   = 0;
      new_file.st_size  = 0;
      new_file.td_atime = date_dos2unix(to_little_endian(entry->atime), to_little_endian(entry->adate));
      new_file.td_ctime = date_dos2unix(to_little_endian(entry->ctime), to_little_endian(entry->cdate));
      new_file.td_mtime = date_dos2unix(to_little_endian(entry->mtime), to_little_endian(entry->mdate));
      new_file.status = file_status{.deleted = (entry->type & 0x80u) == 0x80};
      dir_list.push_back(std::move(new_file));
      current_file = dir_list.back();
    }
    else if (sec_count > 0 && current_file)
    {
      if ((buffer[offset] & 0x7fu) == 0x40)
      {
        /* Stream extension */
        const auto *entry =
            std::start_lifetime_as<struct exfat_stream_ext_entry>(
                &buffer[offset]
            );
        current_file->st_size = to_little_endian(entry->data_length);
        current_file->st_ino  = to_little_endian(entry->first_cluster);
#if 0
	if((entry->first_cluster&2)!=0)
	  current_file->st_size=0;
#endif
      }
      else if ((buffer[offset] & 0x7fu) == 0x41)
      {
        unsigned int i;
        for (i = 1; i < 16 &&
                    reinterpret_cast<const char16_t *>(buffer + offset)[i] != 0;
             i++)
          ;
        i--;

        std::string tmp;
        std::ignore = UCSle2str(
            tmp,
            std::span(reinterpret_cast<const char16_t *>(&buffer[offset + 2]),
                      i)
        );
        current_file->name += tmp;
      }
      sec_count--;
    }
  }
  return 0;
}

enum class exfat_method_t : uint8_t
{
  FOLLOW_CLUSTER,
  NEXT_FREE_CLUSTER,
  NEXT_CLUSTER,
};

static auto is_EOC(const unsigned int cluster) -> bool
{
  return (cluster == 0xFFFFFFFF);
}

constexpr unsigned NBR_CLUSTER_MAX = 30;
auto exfat_dir_struct::get_dir(disk_t &disk, const partition_t &partition,
                      const unsigned long int first_cluster,
                      dir_list_t &dir_list) -> int
{
  const struct exfat_super_block *exfat_header = boot_sector;
  const unsigned int cluster_shift =
      exfat_header->block_per_clus_bits + exfat_header->blocksize_bits;
  unsigned int cluster;
  auto *buffer_dir = new unsigned char[NBR_CLUSTER_MAX << cluster_shift] {};
  unsigned int nbr_cluster;
  const unsigned int total_clusters = to_little_endian(exfat_header->total_clusters);
  exfat_method_t exfat_meth         = exfat_method_t::FOLLOW_CLUSTER;
  int stop                          = 0;
  const uint64_t start_exfat1 =
      static_cast<uint64_t>(to_little_endian(exfat_header->fat_blocknr))
      << exfat_header->blocksize_bits;
  if (first_cluster < 2)
    cluster = to_little_endian(exfat_header->rootdir_clusnr);
  else
    cluster = first_cluster;
  nbr_cluster = 0;
  while (!is_EOC(cluster) && cluster >= 2 && nbr_cluster < NBR_CLUSTER_MAX &&
         stop == 0)
  {
    if (std::cmp_not_equal(
            exfat_read_cluster(disk, partition, exfat_header,
                               buffer_dir + (static_cast<uint64_t>(nbr_cluster)
                                             << cluster_shift),
                               cluster),
            1u << cluster_shift
        ))
    {
      log_error("exFAT: Can't read directory cluster.");
      stop = 1;
    }
    if (stop == 0)
    {
      if (exfat_meth == exfat_method_t::FOLLOW_CLUSTER)
      {
        const unsigned int next_cluster =
            exfat_get_next_cluster(disk, partition, start_exfat1, cluster);
        if ((next_cluster >= 2 && next_cluster <= total_clusters) ||
            is_EOC(next_cluster))
          cluster = next_cluster;
        else if (next_cluster == 0)
        {
#if 0
	  /* FIXME: experimental */
	  if(cluster==first_cluster && (dir_data->param & FLAG_LIST::DELETED)==FLAG_LIST::DELETED)
	    exfat_meth=exfat_method_t::NEXT_FREE_CLUSTER;	/* Recovery of a deleted directory */
	  else
	    cluster=0;			/* Stop directory listing */
#else
          cluster = 0; /* Stop directory listing */
#endif
        }
        else
          exfat_meth =
              exfat_method_t::NEXT_CLUSTER; /* exFAT is corrupted, don't trust it */
      }
      if (exfat_meth == exfat_method_t::NEXT_CLUSTER)
        cluster++;
      else if (exfat_meth == exfat_method_t::NEXT_FREE_CLUSTER)
      { /* Deleted directories are composed of "free" clusters */
#if 0
	while(++cluster<total_clusters &&
	    exfat_get_next_cluster(disk, partition, start_exfat1, cluster)!=0);
#endif
      }
      nbr_cluster++;
    }
  }
  if (nbr_cluster > 0)
    dir_exfat_aux(buffer_dir, nbr_cluster << cluster_shift, *this, dir_list);
  delete[] buffer_dir;
  return 0;
}

auto dir_partition_exfat_init(disk_t &disk, const partition_t &partition,
                              const int verbose)
    -> std::expected<dir_data_t *, dir_partition_t>
{
  struct exfat_super_block *exfat_header;
  set_secwest();
  /* Load boot sector */
  exfat_header = new struct exfat_super_block;
  static_assert(sizeof(struct exfat_super_block)==EXFAT_BS_SIZE);
  std::span<std::byte, EXFAT_BS_SIZE> buffer(
      std::start_lifetime_as_array<std::byte>(exfat_header, EXFAT_BS_SIZE),
      EXFAT_BS_SIZE
  );
  if (disk.pread(disk, buffer, partition.part_offset) !=
      EXFAT_BS_SIZE)
  {
    log_error("Can't read exFAT boot sector.");
    delete exfat_header;
    return std::unexpected(DIR_PART_EIO);
  }
  if (to_little_endian(exfat_header->signature) != 0xAA55 ||
      memcmp(exfat_header->oem_id, "EXFAT   ", sizeof(exfat_header->oem_id)) !=
          0)
  {
    log_error("Not an exFAT boot sector.");
    delete exfat_header;
    return std::unexpected(DIR_PART_EIO);
  }
#ifdef DEBUG_EXFAT
  log_info("start_sector={}",
           (long long unsigned)to_little_endian(exfat_header->start_sector));
  log_info("nr_sectors  ={}",
           (long long unsigned)to_little_endian(exfat_header->nr_sectors));
  log_info("fat_blocknr ={}", to_little_endian(exfat_header->fat_blocknr));
  log_info("fat_block_counts={}", to_little_endian(exfat_header->fat_block_counts));
  log_info("clus_blocknr={}", to_little_endian(exfat_header->clus_blocknr));
  log_info("total_clusters={}", to_little_endian(exfat_header->total_clusters));
  log_info("rootdir_clusnr={}", to_little_endian(exfat_header->rootdir_clusnr));
  log_info("serial_number=0x{:08x}", to_little_endian(exfat_header->serial_number));
  log_info("state=0x{:x}", to_little_endian(exfat_header->state));
  log_info("blocksize_bits={}", exfat_header->blocksize_bits);
  log_info("block_per_clus_bits={}", exfat_header->block_per_clus_bits);
  log_info("number_of_fats={}", exfat_header->number_of_fats);
  log_info("drive_select=0x{:x}", exfat_header->drive_select);
  log_info("allocated_percent={}", exfat_header->allocated_percent);
#endif
  auto *dir_data = new exfat_dir_struct;
  dir_data->current_directory = "/";
  dir_data->current_inode    = 0;
  dir_data->param            = FLAG_LIST::DELETED;
  dir_data->verbose          = verbose;
  dir_data->capabilities     = CAPA_LIST::DELETED;
  dir_data->local_dir.clear();
  dir_data->boot_sector = exfat_header;
  return {dir_data};
}

void exfat_dir_struct::close()
{
  delete boot_sector;
}

auto exfat_dir_struct::copy_file(disk_t &disk, const partition_t &partition,
                                 const file_info_t &file) -> copy_file_t
{
  char *new_file;
  const struct exfat_super_block *exfat_header = boot_sector;
  const unsigned int cluster_shift =
      exfat_header->block_per_clus_bits + exfat_header->blocksize_bits;
  auto *buffer_file = new char[1u << cluster_shift];
  unsigned int cluster;
  uint64_t file_size        = file.st_size;
  exfat_method_t exfat_meth = exfat_method_t::FOLLOW_CLUSTER;
  uint64_t start_exfat1;
  unsigned long int clus_blocknr;
  unsigned long int total_clusters;
  std::ofstream f_out =
      fopen_local(&new_file, local_dir.string().c_str(), current_directory.string().c_str());
  if (!f_out.is_open())
  {
    log_critical("Can't create file: {}", new_file);
    delete new_file;
    delete[] buffer_file;
    return CP_CREATE_FAILED;
  }
  cluster        = file.st_ino;
  start_exfat1   = static_cast<uint64_t>(to_little_endian(exfat_header->fat_blocknr))
                << exfat_header->blocksize_bits;
  clus_blocknr   = to_little_endian(exfat_header->clus_blocknr);
  total_clusters = to_little_endian(exfat_header->total_clusters);
  log_trace("exfat_copy dst={} first_cluster={} ({}) size={}", new_file,
      cluster,
      (long long unsigned)(((cluster-2) << exfat_header->block_per_clus_bits)
      + clus_blocknr), (long unsigned)file_size);

  f_out.exceptions(std::ios::badbit);
  while (cluster >= 2 && cluster <= total_clusters && file_size > 0)
  {
    unsigned int toread = 1u << cluster_shift;
    toread              = std::min<uint64_t>(toread, file_size);
    if (std::cmp_less(exfat_read_cluster(disk, partition, exfat_header,
                                         buffer_file, cluster),
                      toread))
    {
      log_error("exfat_copy: Can't read cluster {}.", cluster);
    }
    try {
      f_out.write(buffer_file, toread);
    }
    catch (const std::ios::failure &e)
    {
      log_error("exfat_copy: {}.", e.what());
      set_date(new_file, file.td_atime, file.td_mtime);
      delete new_file;
      delete[] buffer_file;
      return CP_NOSPACE;
    }
    file_size -= toread;
    if (file_size > 0)
    {
      if (exfat_meth == exfat_method_t::FOLLOW_CLUSTER)
      {
        const unsigned int next_cluster =
            exfat_get_next_cluster(disk, partition, start_exfat1, cluster);
        if (next_cluster >= 2 && next_cluster <= total_clusters)
          cluster = next_cluster;
        else if (cluster == file.st_ino && next_cluster == 0)
          exfat_meth = exfat_method_t::NEXT_FREE_CLUSTER; /* Recovery of a deleted file */
        else
          exfat_meth =
              exfat_method_t::NEXT_CLUSTER; /* exFAT is corrupted, don't trust it */
      }
      if (exfat_meth == exfat_method_t::NEXT_CLUSTER)
        cluster++;
      else if (exfat_meth == exfat_method_t::NEXT_FREE_CLUSTER)
      { /* Deleted file are composed of "free" clusters */
        while (++cluster < total_clusters &&
               exfat_get_next_cluster(disk, partition, start_exfat1, cluster) !=
                   0)
          ;
      }
    }
  }
  set_date(new_file, file.td_atime, file.td_mtime);
  delete new_file;
  delete[] buffer_file;
  return CP_OK;
}

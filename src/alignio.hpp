/*

    File: alignio.h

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

#ifndef _ALIGNIO_H
#define _ALIGNIO_H
#include <cstddef>
#include <cstring>
#include <span>
#include <utility>

#include "common.hpp"
#include "log.hpp"

/*@
  @ requires \valid_function(fnct_pread);
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @ requires disk_car->sector_size > 0;
  @ requires disk_car->offset < 0x8000000000000000;
  @ requires buf.size() < 0x8000000000000000;
  @ requires offset < 0x8000000000000000;
  @ requires \valid(buf.data() + (0 .. buf.size() -1));
  @ requires \separated(disk_car, buf.data());
  @ decreases 0;
  @ ensures  valid_disk(disk_car);
  @*/
static auto align_pread(decltype(disk_t::pread) fnct_pread, disk_t &disk_car,
                        std::span<std::byte> buf, const uint64_t offset)
    -> int
{
    const uint64_t offset_new = offset + disk_car.offset;
    const unsigned int count_new = ((offset_new % disk_car.geom.sector_size) + buf.size() + disk_car.geom.sector_size - 1) /
                                   disk_car.geom.sector_size * disk_car.geom.sector_size;
    /*@ assert count_new >= buf.size(); */
    /*@ assert count_new >= disk_car->sector_size; */
    /*@ assert count_new > 0; */
    if (buf.size() != count_new ||
        ((disk_car.access_mode & TESTDISK_O::DIRECT) == TESTDISK_O::DIRECT &&
         (((size_t)buf.data() & (disk_car.geom.sector_size - 1)) != 0) &&
         (buf.data() != disk_car.rbuffer.data() || disk_car.rbuffer.size() < count_new)))
    {
        if (disk_car.rbuffer.size() < count_new || disk_car.rbuffer.empty())
        {
            unsigned int size = 128 * DEFAULT_SECTOR_SIZE;
            while (size < count_new)
            {
                size *= 2;
            }
            /*@ assert size >= count_new; */
            disk_car.rbuffer.resize(size);
            /*@ assert valid_disk(disk_car); */
        }
        /*@ assert \freeable(disk_car.rbuffer); */
        /*@ assert valid_disk(disk_car); */
        int res = fnct_pread(disk_car, disk_car.rbuffer,
                             offset_new / disk_car.geom.sector_size *
                                 disk_car.geom.sector_size);
        memcpy(buf.data(), disk_car.rbuffer.data() + (offset_new % disk_car.geom.sector_size), buf.size());
        /*@ assert \freeable(disk_car.rbuffer.data()) && disk_car.rbuffer.size() > 0; */
        /*@ assert valid_disk(disk_car); */
        return (std::cmp_less(res ,buf.size()) ? res : static_cast<signed>(buf.size()));
    }
    /*@ assert valid_disk(disk_car); */
    return fnct_pread(disk_car, buf, offset_new);
}

/*@
  @ requires \valid_function(fnct_pread);
  @ requires \valid_function(fnct_pwrite);
  @ requires \valid(disk_car);
  @ requires valid_disk(disk_car);
  @ requires disk_car->sector_size > 0;
  @ requires disk_car->offset < 0x8000000000000000;
  @ requires buf.size() < 0x8000000000000000;
  @ requires offset < 0x8000000000000000;
  @ requires \valid_read(buf.data() + (0 .. buf.size() -1));
  @ requires \separated(disk_car, buf.data());
  @ decreases 0;
  @ ensures  valid_disk(disk_car);
  @*/
static auto align_pwrite(decltype(disk_t::pread) fnct_pread,
                         decltype(disk_t::pwrite) fnct_pwrite, disk_t &disk_car,
                         std::span<const std::byte> buf,
                         const uint64_t offset) -> int
{
    const uint64_t offset_new = offset + disk_car.offset;
    const unsigned int count_new = ((offset_new % disk_car.geom.sector_size) + buf.size() + disk_car.geom.sector_size - 1) /
                                   disk_car.geom.sector_size * disk_car.geom.sector_size;
    if (buf.size() != count_new ||
        ((disk_car.access_mode & TESTDISK_O::DIRECT) == TESTDISK_O::DIRECT &&
         (((size_t)buf.data() & (disk_car.geom.sector_size - 1)) != 0)))
    {
        if (disk_car.wbuffer.size() < count_new || disk_car.wbuffer.empty())
        {
            unsigned int size = 128 * 512;
            /*@ loop assigns size; */
            while (size < count_new)
            {
                size *= 2;
            }
            /*@ assert size >= count_new; */
            disk_car.wbuffer.resize(size);
            /*@ assert valid_disk(disk_car); */
        }
        /*@ assert \freeable(disk_car->wbuffer); */
        /*@ assert valid_disk(disk_car); */
        if (fnct_pread(disk_car, disk_car.wbuffer,
                       offset_new / disk_car.geom.sector_size * disk_car.geom.sector_size) < 0)
        {
            log_error("read failed but trying to write anyway");
            disk_car.wbuffer.clear();
        }
        memcpy(disk_car.wbuffer.data() + (offset_new % disk_car.geom.sector_size), buf.data(), buf.size());
        int res = fnct_pwrite(disk_car, disk_car.wbuffer,
                              offset_new / disk_car.geom.sector_size *
                                  disk_car.geom.sector_size);
        /*@ assert \freeable(disk_car.wbuffer) && disk_car.wbuffer_size > 0; */
        /*@ assert valid_disk(disk_car); */
        return (std::cmp_less(res ,buf.size()) ? res : static_cast<signed>(buf.size()));
    }
    /*@ assert valid_disk(disk_car); */
    return fnct_pwrite(disk_car, buf, offset_new);
}
#endif

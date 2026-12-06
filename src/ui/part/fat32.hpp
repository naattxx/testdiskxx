#pragma once
#include "src/common.hpp"

void fat32_boot_sector_menu(disk_t &disk, partition_t &partition,
                            const int verbose, const bool dump,
                            const bool expert);

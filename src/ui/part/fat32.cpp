#include "fat32.hpp"
#include "src/common.hpp"
#include "src/io_redir.hpp"
#include "src/log.hpp"
#include "src/log_part.hpp"
#include "src/part/fat32.hpp"
#include "src/ui/askloc.hpp"
#include "src/ui/dirpart.hpp"
#include "src/ui/intrfn.hpp"
#include <config.h>
#include <filesystem>
#include <format>
#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/dom/elements.hpp>
#include <utility>

using namespace ftxui;

void fat32_boot_sector_menu(disk_t &disk, partition_t &partition,
                            const int verbose, const bool dump,
                            const bool expert)
{
  log_info("\nfat32_boot_sector\n");
  log_partition(disk, partition);

  auto screen = App::Fullscreen();
  Component root;

  Element buttonDescription;
  auto buttonOptions = labled_button_options(buttonDescription);

  fat32_boot_sectors boot_sectors =
      fat32_boot_sectors::scan(disk, partition, verbose);

  int selected_button;
  auto [has_list, has_original, has_backup, has_repair] =
      boot_sectors.get_options(&selected_button);
  Components buttons {
      Button("[  Quit  ]"
             "Return to Advanced menu",
             screen.ExitLoopClosure(), buttonOptions),
      Maybe(Button(
                "[  List  ]"
                "List directories and files, copy and undelete data from FAT",
                [&] -> void {
                  if (!has_original && has_backup)
                  {
                    io_redir_add_redir(disk, partition.part_offset,
                                       boot_sectors.backup.bootsector.size(), 0,
                                       boot_sectors.backup.bootsector.data());
                    dir_partition(disk, partition, 0, false);
                    io_redir_del_redir(disk, partition.part_offset);
                  }
                  else
                    dir_partition(disk, partition, 0, false);
                },
                buttonOptions
            ),
            &has_list),
      Maybe(
          Button(
              "[Original BS]"
              "Copy boot sector over backup sector",
              [&] -> void {
                if (ask_confirmation("Copy original FAT32 boot sector over "
                                     "backup boot sector, confirm ?"))
                {
                  log_info("copy original boot sector over backup boot");
                  if (std::cmp_not_equal(
                          disk.pwrite(
                              disk, boot_sectors.original.bootsector.data(),
                              boot_sectors.original.bootsector.size(),
                              partition.part_offset + 6 +
                                  boot_sectors.original.bootsector.size()
                          ),
                          boot_sectors.original.bootsector.size()
                      ))
                  {
                    display_message(
                        root,
                        "Write error: Can't overwrite FAT32 backup boot sector"
                    );
                  }
                  disk.sync(disk);

                  boot_sectors =
                      fat32_boot_sectors::scan(disk, partition, verbose);
                }
              },
              buttonOptions
          ),
          &has_original
      ),
      Maybe(Button(
                "[Backup BS]"
                "Copy backup boot sector over boot sector",
                [&] -> void {
                  if (ask_confirmation("Copy backup FAT32 boot sector over "
                                       "boot sector, confirm ?"))
                  {
                    log_info("copy backup boot sector over boot sector");

                    /* Reset information about backup boot sector */
                    partition.sb_offset = 0;

                    if (std::cmp_not_equal(
                            disk.pwrite(disk,
                                        boot_sectors.backup.bootsector.data(),
                                        boot_sectors.backup.bootsector.size(),
                                        partition.part_offset),
                            boot_sectors.backup.bootsector.size()
                        ))
                    {
                      display_message(
                          root, "Write error: Can't overwrite FAT32 boot sector"
                      );
                    }
                    disk.sync(disk);

                    boot_sectors =
                        fat32_boot_sectors::scan(disk, partition, verbose);
                  }
                },
                buttonOptions
            ),
            &has_backup),
      Button(
          "[Rebuild BS]"
          "Rebuild boot sector",
          [&] -> void {
            // rebuild_FAT_BS(disk, partition, verbose, dump, expert,
            //                current_cmd);
          },
          buttonOptions
      ),
      Button(
          "[  Dump  ]"
          "Dump boot sector and backup boot sector",
          [&] -> void {
            std::filesystem::path path;
            ask_location(path, "Choose where to store the dumps");

            if (path.empty())
              return;

            auto result = boot_sectors.dump(path);
            display_message(root, std::format("boot sector        : {}\n"
                                              "backup boot sector : {}",
                                              result.first, result.second));
          },
          buttonOptions
      ),
      Maybe(Button(
                "[Repair FAT]"
                "Very Dangerous! Expert only",
                [&] -> void {
                  // repair_FAT_table(disk, partition, verbose, current_cmd);
                },
                buttonOptions
            ),
            &has_repair),
  };

  const auto buttonsContainer =
      Container::Horizontal(buttons, &selected_button) |
      CatchEvent([&](const Event &e) -> bool {
        if (e == Event::q)
        {
          screen.Exit();
          return true;
        }
        return false;
      });

  root = Renderer(buttonsContainer, [&] -> Element {
    return vbox({
        hflow({
            text("TestDisk++ "),
            bold(text(VERSION)),
            text(", Data Recovery Utility, "),
            text(TESTDISKDATE),
        }),
        separatorEmpty(),
        partition_header(disk, partition),
        separatorEmpty(),
        text("Boot sector"),
        hflow({
            text("Status: "),
            paragraph(boot_sectors.original.status_text()),
        }),
        separatorEmpty(),
        text("Backup boot sector"),
        hflow({
            text("Status: "),
            paragraph(boot_sectors.backup.status_text()),
        }),
        separatorEmpty(),
        boot_sectors.are_identical ? text("Sectors are identical")
                                   : emptyElement(),
        boot_sectors.equal_sector[0]
            ? emptyElement()
            : paragraph("First sectors (boot code and partition information) "
                        "are not identical."),
        boot_sectors.equal_sector[1]
            ? emptyElement()
            : paragraph(
                  "Second sectors (cluster information) are not identical."
              ),
        boot_sectors.equal_sector[2]
            ? emptyElement()
            : paragraph(
                  "Third sectors (second part of boot code) are not identical."
              ),
        separatorEmpty(),
        paragraph("A valid FAT Boot sector must be present in order to access "
                  "any data; even if the partition is not bootable."),
        filler(),
        buttonsContainer->Render(),
        buttonDescription | hcenter,
    });
  });

  screen.Loop(root);
}

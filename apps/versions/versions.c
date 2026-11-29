#include "versions.h"

#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/process.h"
#include <stddef.h>

/* Version Manager (userland/versions/), started from the kernel image like
 * Files: it installs packages, so it must not come from a disk it could
 * change. */
extern uint8_t _binary_versions_image_bin_start[];
extern uint8_t _binary_versions_image_bin_end[];

static void versions_open(void) {
  const uint8_t *image = _binary_versions_image_bin_start;
  size_t size = (size_t)(_binary_versions_image_bin_end - image);

  (void)process_spawn_user_image("VERSIONS.ELF", image, size);
}

void versions_init(void) {
  static app_t versions = {
      .name = "Version Manager",
      .icon = &icon_versions,
      .open = versions_open,
  };
  app_register(&versions);
}

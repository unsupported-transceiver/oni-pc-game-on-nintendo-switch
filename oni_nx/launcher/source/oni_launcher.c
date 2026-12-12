#include <stdio.h>
#include <sys/stat.h>

#include "rt_settings.h"

int port_launcher_check(char *status, size_t scap, char *help, size_t hcap) {
  struct stat st;
  const char *path = "sdmc:" PORT_ROOT_PATH "/GameDataFolder";
  if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
    snprintf(status, scap, "\nGame data: GameDataFolder found.\n");
    return 0;
  }

  snprintf(status, scap, "\nGame data: MISSING\n");
  snprintf(help, hcap,
           "Copy GameDataFolder from your own Windows copy of Oni to:\n"
           "  %s/\n"
           "The folder itself must be copied, not just its contents.",
           PORT_ROOT_PATH);
  return -1;
}

void port_launcher_instructions(void) {
  printf("  1. copy GameDataFolder from your Windows copy of Oni to\n"
         "     " PORT_ROOT_PATH "/GameDataFolder\n");
}

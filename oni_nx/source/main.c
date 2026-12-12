/* main.c -- Oni for Switch: the game program's boot (32-bit), replacing the
 * runtime's APK-oriented main.c. No APK, no JNI, no .so loading: the engine
 * is linked in statically (liboniengine.a) and reads the player's own
 * GameDataFolder (Windows retail) from the SD card. MIT.
 */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>

#include "dcr_build.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "dcr_time.h"
#include "error.h"
#include "rt_applet.h"
#include "rt_boot.h"
#include "rt_settings.h"
#include "util.h"
#include "watchdog.h"

/* the engine's entry point (Oni.c, renamed at compile time) */
extern int oni_engine_main(int argc, char **argv);

/* frames counter the watchdog watches; the shim ticks it from
 * SDL_GL_SwapWindow via the oni_frame_presented hook (frames.c) */
extern unsigned long oni_frames_presented;

static uint32_t watchdog_read_frames(void) { return (uint32_t)oni_frames_presented; }
uint64_t dcr_boot_frames(void) { return (uint64_t)oni_frames_presented; }

int main(int argc, char *argv[]) {
  const char *root = dcr_game_root();
  struct stat st;

  mkdir(root, 0777);
  log_console_open(); /* text only if the engine never takes the screen */
  dcr_report_boot();
  debugPrintf("[boot] build %llu\n", (unsigned long long)DCR_BUILD);
  rt_boot_check_title();

  if (chdir(root) != 0)
    debugPrintf("[boot] WARNING: chdir(%s) failed\n", root);

  freopen("/dev/null", "w", stdout);
  freopen("/dev/null", "w", stderr);

  dcr_time_init();
  rt_applet_start();
  dcr_setup_update_from_nro();

  if (stat("GameDataFolder", &st) != 0 || !S_ISDIR(st.st_mode)) {
    fatal_error("Oni game data not found.\n\n"
                "Copy the GameDataFolder of your own\n"
                "Windows copy of Oni into:\n%s\n", root);
  }

  dcr_watchdog_start();
  rt_watchdog_add_counter("frames", watchdog_read_frames);

  debugPrintf("[boot] starting the engine\n");
  oni_engine_main(argc, argv);

  debugPrintf("[boot] the engine returned, exiting\n");
  return 0;
}

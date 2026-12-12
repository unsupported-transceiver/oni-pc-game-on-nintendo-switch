/* port_config.h -- Oni (2001, Bungie West) for Switch (android32 runtime).
 *
 * Unlike the Android wrappers this port ships the engine FROM SOURCE
 * (the leaked Bungie code base, oni-armhf flavour): no APK, no JNI, no
 * .so loading. The player supplies the Windows edition's GameDataFolder
 * on the SD card. MIT (glue only; the engine keeps its own notices).
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#define PORT_TITLE   "Oni"
#define PORT_NAME    "oni_nx"
/* No Android package: the runtime's APK finder is bypassed by the port
 * (port_load looks for GameDataFolder instead). A fake package string is
 * still required by a few runtime defaults. */
#define PORT_PACKAGE "dev.oniport.oni_nx"

#define RT_LAUNCHER_NO_APK 1
#define PORT_LAUNCHER_START_NOTE ""

/* Engine sound goes through the runtime's audout glue, not OpenSL. */
#define RT_OPENSLES 0

#endif /* PORT_CONFIG_H */

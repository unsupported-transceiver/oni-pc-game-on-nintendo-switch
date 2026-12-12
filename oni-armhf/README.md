# Oni for Arm

A port of the classic action-adventure game **Oni** to ARM Linux (armhf) using SDL2, enabling it to run on handheld gaming devices via [PortMaster](https://portmaster.games/).

Based on [this source code](https://archive.org/details/oni-source) published to the Internet Archive in 2021.

> [!WARNING]  
> The publisher of the original source code is unknown. Usage of this code does not grant the user a license to use the game. 

> [!IMPORTANT]
> This repository is only available to legal purchases of the original game.

## Prerequisites

- A legally-obtained copy of Oni (Windows version)
- Linux development environment with SDL2 dev libraries
- ARM cross-compilation toolchain (for armhf builds)

## Building

### Quick Build
```bash
make all
make oni
```

Builds will be output to the `build/` directory.

### Build Configuration
The build system uses a forced-include model for platform abstraction. Platform-specific implementations replace Windows APIs with SDL2 equivalents for rendering, input, audio, and file handling.

## Running

1. Install a legally-obtained copy of Oni on Windows
2. Copy the `GameDataFolder` from the Windows installation
3. Place it in the same directory as the compiled `oni` binary
4. Launch the binary

Resolution is automatically detected. Controls are keyboard/mouse based; use [gptokeyb](https://github.com/EmuELEC/gptokeyb) for translation.
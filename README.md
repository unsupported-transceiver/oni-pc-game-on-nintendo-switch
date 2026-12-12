# Oni (2001) PC Game Nintendo Switch port

About the game https://en.wikipedia.org/wiki/Oni_(video_game)

# Disclaimer & License

**I OWN NOTHING**

I used an AI agent to make it runing

**My Contributions:**
All my original code, modifications, and additions in this repository are released into the public domain under **The Unlicense**. I waive all copyright and related rights to my work — feel free to copy, modify, distribute, or use it for any purpose without restriction.

**Third-Party Code:**
This project includes code and components from third-party authors. All third-party parts remain the property of their respective copyright holders and are governed by their original licenses.

**USE AT YOUR OWN RISK.** Everything in this repository is provided "as is"

## upstream-sources

|  | Repo | Commit |
|---|---|---|
| `oni-armhf` | https://github.com/Cronocide/oni-armhf.git | `86c32d517eeba651a458b8b552360b9302976156` |
| `android32` | https://github.com/aks796/android32.git | `4b5e470a494c529ae77cd490c88a91bfe28828f3` |
| `libnx32` | https://github.com/aks796/libnx32.git | `35c0b5aeb84a5456ea1419d98fd833631bda4279` |
| `mesa32` | https://github.com/aks796/mesa32.git | `b02c9c5f9cf0b08c6e49d4c0ee52a2d8bfd7fd42` |
| `gl4es` | https://github.com/ptitSeb/gl4es.git | `bc4314d8369f169d3fa81c5ed1b46b3dba4e74a5` |

# How to
You need [Atmosphere](https://github.com/Atmosphere-NX/Atmosphere)

## Easy way

Your SD card should look like this:

```text
/switch/oni_nx/oni_nx.nro
/switch/oni_nx/GameDataFolder/
```
GameDataFolder - the folder from you Oni installation

## Build

You may take a look at AGENT_GUIDE.MD. It's in Russian. But any agent would understand it

## Key mapping

- LS → WASD
- D-pad up → R (reload);
- D-pad down → E (drop weapon);
- D-pad right → F (punch);
- D-pad left → V (lookmode);
- RS → camera;
- A → Enter;
- ZR → left mouse button;
- B/ZL → right mouse button;
- X → LCtrl/action;
- Y → Space/jump;
- L → Q/swap;
- R → LShift/crouch;
- L-click → CapsLock/walk;
- R-click → Tab/hypo;
- Plus → Escape;
- Minus → F1/pause.


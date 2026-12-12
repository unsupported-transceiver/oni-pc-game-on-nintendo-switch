# Oni для Nintendo Switch — руководство для будущего агента

## 1. Что находится в этой папке

Это самодостаточный снимок исходного кода нативного 32-битного порта Oni для Nintendo Switch. Снимок соответствует сборке **202611050514**.

Здесь есть весь код, необходимый для сборки:

- `oni-armhf/` — исходный движок Oni и все Switch-изменения;
- `oni_nx/` — собственный boot, конфигурация порта, аудио-клей, launcher;
- `android32/` — runtime AArch32 для Horizon, файловый/системный клей, средства сборки;
- `libnx32/` — 32-битная libnx;
- `mesa32/` — 32-битные Mesa, EGL, GLES2 и nouveau;
- `gl4es/` — преобразование OpenGL 1.x движка в GLES2.

Намеренно не включены: `.git`, объектные файлы, статические библиотеки, `prefix/`, NRO/NSP/ELF, логи, `persist.dat`, чужие игровые данные и `GameDataFolder`. Они генерируются при сборке или принадлежат владельцу игры. `mc4_nx` использовался только как образец архитектуры другого порта и для сборки Oni не нужен.

Сохранять структуру каталогов и имена: относительные пути и симлинки рассчитаны именно на неё.

## 2. Проверенное состояние

На реальной консоли с Atmosphère подтверждены:

- запуск через установленный HOME-forwarder;
- главное меню и музыка;
- начало новой игры и обучение на складе;
- NPC, игровые объекты, двери и их коллизия;
- игровые звуки, включая шаги и стрельбу;
- управление двумя стиками;
- автоматическое обновление установленного NSP при замене NRO.

Последние изменения сборки 202611050514 — камера 0.4, отключение файловых логов и новое назначение D-pad (вверх reload, вниз drop, вправо punch, влево lookmode) — собраны, но отдельно на консоли ещё не подтверждены. Полный цикл autosave → выход → перезапуск → Load Game тоже требует проверки на консоли. Код сохранения просмотрен, но это не заменяет аппаратный тест.

## 3. Точные upstream-источники

| Каталог | Репозиторий | Commit |
|---|---|---|
| `oni-armhf` | https://github.com/Cronocide/oni-armhf.git | `86c32d517eeba651a458b8b552360b9302976156` |
| `android32` | https://github.com/aks796/android32.git | `4b5e470a494c529ae77cd490c88a91bfe28828f3` |
| `libnx32` | https://github.com/aks796/libnx32.git | `35c0b5aeb84a5456ea1419d98fd833631bda4279` |
| `mesa32` | https://github.com/aks796/mesa32.git | `b02c9c5f9cf0b08c6e49d4c0ee52a2d8bfd7fd42` |
| `gl4es` | https://github.com/ptitSeb/gl4es.git | `bc4314d8369f169d3fa81c5ed1b46b3dba4e74a5` |

Дополнительный референс, не входящий в комплект: https://github.com/Kaays/mc4_nx.git, commit `7b66156759c276890fee7d1f771263bf095bbbe5`.

В `libnx32`, `mesa32` и `gl4es` локальных правок нет. В `android32` изменён один файл. Все остальные отличия от upstream перечислены ниже.

## 4. Архитектура и важные ограничения

Движок собирается как **ILP32/AArch32**, не LP64/AArch64. Дисковые форматы и структуры Oni содержат 32-битные указатели и offsets; перевод на 64 бита потребует отдельной большой работы и сломает совместимость данных.

Цепочка рендера:

```text
Oni OpenGL 1.x → gl4es → Mesa GLES2 → nouveau → Switch GPU
```

Платформенный Linux-слой Oni сохранён. Поверх него находится минимальный SDL2-шим `oni-armhf/SwitchSupport/`, который связывает движок с NWindow/EGL, контроллерами libnx и аудиовыводом runtime.

`oni_nx/runtime` — симлинк на `../android32`.
`oni_nx/portlibs32` — симлинк на `../mesa32/prefix`.

APK, Java и JNI для этой игры не используются. Движок статически линкуется в NSP. Игрок должен сам скопировать розничную Windows-версию `GameDataFolder` на SD.

## 5. Чистая сборка

Требуются Linux с Docker и доступ к образам:

- `ghcr.io/vita2hos/devcontainer/vita2hos:latest` — AArch32, libnx32, Mesa и движок;
- `devkitpro/devkita64` — 64-битный NRO-launcher.

Из корня этой папки:

```bash
cd libnx32
./build.sh

cd ../mesa32
./build.sh

cd ../oni-armhf
docker run --rm --user $(id -u):$(id -g) \
  -v "$PWD/..:/src" -w /src/oni-armhf \
  ghcr.io/vita2hos/devcontainer/vita2hos:latest \
  bash -lc 'make -f Makefile.switch -j2'

cd ../oni_nx
./build.sh

cd launcher
./build.sh
```

Результаты:

- движок: `oni-armhf/build-switch/liboniengine.a`;
- 32-битная программа: `oni_nx/oni_nx.nsp`;
- номер сборки: `oni_nx/oni_nx.build`;
- устанавливаемый/запускаемый launcher: `oni_nx/launcher/oni_nx.nro`.

Комплект проверен полной сборкой по этой последовательности: libnx32, Mesa32, движок, NSP и NRO собрались успешно. Проверочные артефакты затем удалены из source-only копии.

Если изменился только `oni_nx/source` или launcher, пересобирать libnx32/Mesa/движок не нужно. Если изменились глобальные флаги `Makefile.switch`, Makefile не отслеживает такие изменения автоматически: выполнить `make -f Makefile.switch clean-switch`, затем полную сборку движка.

## 6. Все локальные изменения и их причины

### 6.1. `oni-armhf/Makefile.switch` — новый файл

Собирает `build-switch/liboniengine.a` из 308 объектов: движок, SDL-шим и gl4es.

Ключевые решения:

- AArch32, Cortex-A57, softfp, NEON, PIE, newlib;
- `-fno-short-enums` обязателен: ARM GCC иначе уменьшает enum, из-за чего `ONtKey` становится 2-байтовым, а `DiaryPage` получает размер 36 вместо ожидаемых 60; это ломало инициализацию;
- `-fno-strict-aliasing`, `-fwrapv`, `-fcommon` сохраняют предположения старого кода;
- `ONI_SWITCH=1`, `__SWITCH__`, при этом `UUmPlatform_Linux` намеренно сохранён;
- `main` движка переименуется в `oni_engine_main`, чтобы не конфликтовать с `main` порта;
- gl4es собирается статически с `NOEGL`, `NOX11`, `NO_GBM`, `NO_LOADER`, `NO_INIT_CONSTRUCTOR`, `DEFAULT_ES=2`: EGL-owned контекст создаёт шим, а не сам gl4es.

### 6.2. `oni-armhf/SwitchSupport/SDL2/SDL.h` — новый файл

Минимальная SDL2-совместимая декларация типов, событий, констант и функций, которые реально использует Linux-версия Oni. Это не полноценный SDL2.

### 6.3. `oni-armhf/SwitchSupport/dlfcn.h` — новый файл

Заглушка для окружения newlib без полноценного `dlfcn`; динамическая загрузка движку не нужна.

### 6.4. `oni-armhf/SwitchSupport/sdl_switch.c` — новый файл

Содержит всю платформенную адаптацию:

- SDL window представляет существующий `NWindow`, EGL surface/context создаются через Mesa32;
- перед передачей окна EGL вызывается `log_console_close()`: иначе boot console продолжала владеть буферами и прошивка падала с `LibnxError_AlreadyInitialized`;
- gl4es инициализируется после `SDL_GL_MakeCurrent`, `eglGetProcAddress` передаётся как resolver;
- реализованы SDL events, клавиатура, абсолютная и relative-мышь;
- до `padInitializeDefault()` вызывается `rt_pad_setup(1, 1)`; без него ввода на консоли не было;
- правый стик использует deadzone `6000`, дробные relative deltas накапливаются, чтобы малая чувствительность не теряла движение при целочисленном преобразовании;
- меню: скорость `0.0625 px/event`, `oni_mouse_y -= dy`;
- игровая камера: скорость `0.4 px/event`, `oni_mouse_rel_y += dy`;
- скорости и инверсии подобраны по аппаратным тестам, не менять их случайно вместе с deadzone;
- аудио Oni 22050 Hz преобразуется в 48000 Hz stereo и передаётся через weak hooks `oni_audio_out_*` в `rt_audout`;
- ресемплинг сохраняет неиспользованный PCM-остаток для следующего callback; раньше хвост выбрасывался;
- проверяется создание audio thread;
- `SDL_GL_SwapWindow` увеличивает счётчик кадров для watchdog через `oni_frame_presented()`.

Текущий mapping:

- LS → WASD; W имеет `ay=+1`, S имеет `ay=-1` — это намеренная пользовательская настройка;
- D-pad up → R (reload);
- D-pad down → E (drop weapon);
- D-pad right → F (punch);
- D-pad left → V (lookmode);
- RS → мышь/камера;
- A → Enter + ЛКМ;
- ZR → ЛКМ, удар/огонь;
- B/ZL → ПКМ;
- X → LCtrl/action;
- Y → Space/jump;
- L → Q/swap;
- R → LShift/crouch;
- L-click → CapsLock/walk;
- R-click → Tab/hypo;
- Plus → Escape;
- Minus → F1/pause.

### 6.5. `BFW_FileManager_Linux.c` — изменён

Путь: `oni-armhf/BungieFrameWork/BFW_Source/BFW_FileManager/Platform_Linux/BFW_FileManager_Linux.c`.

- `<sys/mman.h>` включается только при наличии;
- при отсутствии mmap используется существующий `BFrFile_MapClassic`;
- `munmap` также скрыт за `ONI_HAVE_MMAP`.

Причина: newlib Switch не предоставляет обычный mmap, а mapped-файлы нужны загрузчику ресурсов. Fallback читает их в память классическим способом.

### 6.6. `Oni_Platform_SDL.c` — изменён

Путь: `oni-armhf/OniProj/OniGameSource/Platform_Linux/Oni_Platform_SDL.c`.

Под `ONI_SWITCH` отключены desktop crash handler и sampling profiler, использующие `execinfo`, `ucontext`, `dlfcn`, `setitimer`; оставлены no-op entry points профиля.

Причина: этих API нет в newlib, а фатальные сигналы уже обрабатывает android32 runtime/watchdog.

### 6.7. `BFW_BinaryData.c` — изменён

Путь: `oni-armhf/BungieFrameWork/BFW_Source/BFW_BinaryData/BFW_BinaryData.c`.

Если `.sep` отсутствует, `BINA` читается напрямую из mapped `.raw` по `TMrInstance_GetRawOffset(instance) + data_index`. Такие блоки передаются загрузчику с `allocated=false`; блоки из настоящего `.sep` по-прежнему выделяются и передаются с `allocated=true`.

Причина: PC-версия объединяет separate data в `.raw`. Старый код при `separateFile == NULL` молча пропускал все BINA. Из-за этого не загружались объекты, spawn flags, trigger volumes, двери, частицы и sound-animation bindings: не было NPC/обучения, двери не имели коллизии, пропадали игровые звуки.

### 6.8. `Oni_Sound2.c` — изменён

Путь: `oni-armhf/OniProj/OniGameSource/Oni_Sound2.c`.

- `OSBD` при отсутствии `.sep` читается напрямую из mapped `.raw`, как BINA;
- `allocated=false` предотвращает освобождение указателя внутри mapped-файла;
- для ambient/group/impulse добавлен case-insensitive linear fallback при hash miss;
- добавлены диагностические сообщения поиска музыки и OSBD.

Причина: все 2718 OSBD имели `separate=0`, поэтому звуковые определения вообще не создавались. После исправления заработали меню и игровой звук. Linear fallback нужен для имён, которые обычный hash lookup в этом порту не находил.

### 6.9. `Oni_OutGameUI.c` — изменён

Путь: `oni-armhf/OniProj/OniGameSource/Oni_OutGameUI/Oni_OutGameUI.c`.

Добавлены только диагностические строки входа в музыку главного меню. Функциональной смены UI нет.

### 6.10. `BFW_Error.c` — изменён

Путь: `oni-armhf/BungieFrameWork/BFW_Source/BFW_Utility/BFW_Error.c`.

На `ONI_SWITCH` debugger/startup messages направляются в `stderr`, а не создают `debugger.txt` и `startup.txt`.

Причина: исключить постоянные записи на SD. В конечной сборке `stderr` указывает на `/dev/null`.

### 6.11. `android32/launcher/source/main.c` — изменён

Добавлен compile-time режим `RT_LAUNCHER_NO_APK`:

- скрывает APK help;
- не ищет APK;
- оставляет только `port_launcher_check()`;
- удаляет зависимость Oni launcher от Android-пакета.

По умолчанию режим равен 0, поэтому другие порты runtime не меняются. В Oni он включается через `port_config.h`.

### 6.12. `oni_nx/` — полностью новый портовый слой

- `Makefile` — параметры NSP, Title ID программы `0x01000000000010B1`, 16 MB main stack, линковка `liboniengine.a`;
- `build.sh` — подключает `../libnx32/prefix`, копирует свежий engine archive в `lib/`, вызывает Docker build runtime;
- `source/port_config.h` — имя/пакет порта, `RT_LAUNCHER_NO_APK=1`, `RT_OPENSLES=0`;
- `source/main.c` — boot без APK/JNI, проверка `GameDataFolder`, `chdir` в `/switch/oni_nx`, time/applet/setup/watchdog init, вызов `dcr_setup_update_from_nro()`, запуск `oni_engine_main`;
- там же `stdout`/`stderr` направляются в `/dev/null`, `log_init()` не вызывается: иначе движок и gl4es постоянно писали логи на SD; `/dev/null` специально поддержан `android32/source/bionic_io.c`;
- `source/audio_glue.c` — strong implementations аудио-hooks в `rt_audout` и счётчик представленных кадров;
- `source/jni_tables.c` — пустые JNI/import tables, обязательные для линковки общего runtime;
- `launcher/Makefile` — metadata и launcher runtime;
- `launcher/build.sh` — упаковка текущих NSP/build number в NRO;
- `launcher/source/oni_launcher.c` — проверка именно `GameDataFolder`, сообщения установки вместо APK;
- `launcher/icon.jpg` — иконка homebrew, не ресурс оригинальной игры.

`dcr_setup_update_from_nro()` нужен потому, что 32-битная программа запускается через собственную HOME-иконку. Замена NRO автоматически обновляет установленный NSP; без этого продолжал запускаться старый `exefs.nsp`.

## 7. Установка и сохранения

На SD:

```text
/switch/oni_nx/oni_nx.nro
/switch/oni_nx/GameDataFolder/
```

Forwarder установлен через sphaira. Использованный Title ID HOME-forwarder: `056A45AAFE0EB000`. Не путать его с NPDM program ID из `oni_nx/Makefile`.

Autosave вызывает `ONrGameState_MakeContinue()`, затем `ONrPersist_SetContinue()` и `ONrPersist_SetPlace()`. Файл:

```text
/switch/oni_nx/persist.dat
```

В нём хранятся контрольные точки, позиция, здоровье, инвентарь и настройки. После `chdir(root)` используется относительное имя `persist.dat`. При следующем запуске `ONrPersistance_Initialize()` читает тот же файл; Load Game восстанавливает выбранную точку.

Файловые debug/startup/stdout/stderr-логи отключены. Старые экземпляры можно удалить с SD. `crash.log` и системные отчёты Atmosphère остаются для редких сбоев.

## 8. Если снова нужна диагностика

Не включать постоянные логи надолго: это изнашивает SD и замедляет игру. Для временной диагностики можно вернуть `log_init(root)` и файловые `freopen` в `oni_nx/source/main.c`, а в `BFW_Error.c` изменить Switch-ветки. После исправления вернуть `/dev/null`.

При анализе старых логов сначала сверять `[boot] build ...`: ранее присылали лог от предыдущей сборки. Предупреждения `BINA/TXMP/OSBD/SNDD checksum mismatch — accepting anyway` на розничных PC-данных были некритичными; пропуск ресурсов из-за `separate=0` — критичен и уже исправлен.

## 9. Правила дальнейших изменений

1. Не переводить движок на LP64 без отдельного плана конверсии форматов.
2. Не убирать `-fno-short-enums`.
3. При изменении BINA/OSBD сохранять правильный `allocated`: mapped raw memory нельзя освобождать как malloc block.
4. Не возвращать запись stdout/stderr в закрытую boot console: это уже приводило к data abort в `ConsoleSwRenderer_drawChar`.
5. Не создавать EGL surface до `log_console_close()`.
6. При изменении чувствительности раздельно тестировать меню и relative-режим игры.
7. После изменения глобальных флагов делать чистую пересборку движка.
8. Проверять на консоли не только меню, но и новую игру, NPC, двери, звуки, autosave/load и следующий уровень.
9. Не добавлять в репозиторий `GameDataFolder`, сохранения пользователя, логи или собранные NRO/NSP.
10. Для gl4es соблюдать его `AGENTS.md`: upstream не принимает преимущественно AI-generated PR; локальная сборка не предполагает отправку таких изменений.

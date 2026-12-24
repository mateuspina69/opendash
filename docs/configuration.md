# opendash.ini

OpenDash reads its settings from `opendash.ini` in the folder of `opendash.exe` (an `opendash.ini` in the working
directory wins over it). The file is plain `key=value` lines; lines without `=` are ignored, and a path may be
wrapped in quotes. The file does not need to exist: on the first start (no `opendash.ini`), or when the game's files
are not where it says, OpenDash opens its setup screen, where the game data (the PC version or the US PS1 disc) is
chosen and every setting below can be set; `--setup` (or Setup... in the F1 window's Jogo tab) opens it again. The
game's options write back the settings changed in them.

## Game data

| Key | Values | Default |
| --- | --- | --- |
| `data` | `pc`: the installed PC version; `disc`: the USA PS1 disc image (see [ps1_disc.md](ps1_disc.md)) | `pc` |
| `dat_dir` | the PC version's `dat/` folder | `C:/Program Files (x86)/Capcom/Dash2/dat` (Linux: the same path in `~/.wine/drive_c`) |
| `exe` | the PC version's `dash2.exe` (OpenDash reads its per-stage tables) | `dash2.exe` next to `dat_dir` |
| `disc` | the PS1 disc's `.cue` (its `.bin` tracks next to it); needed by `data=disc`, and it also provides the English text and voices with `data=pc` | none |
| `lang` | `jp` (the PC version's text), `en` (from the PS1 disc), or the code of a language pack in `lang_dir` | `jp`; `en` with `data=disc` |
| `voice_lang` | the voices' language apart from the text's: `jp` (PC), `en` (the disc), or a language pack with voices | the text's |
| `lang_dir` | the folder of the language packs (one subfolder per language code) | `lang/` next to `opendash.exe` |
| `subtitles` | `1`: subtitles for the voiced lines with no text window, from the language pack; `0`: none | `1` |
| `subtitles_direct` | `1`: with voices in another language than the text, the subtitles translate what is spoken (where the pack has it); `0`: the script | `1` |
| `ps1_music` | PC version with `disc` set: `1` the PS1 disc's music in place of the PC version's recordings (the staff roll's song: `credits_music`) | `0` |
| `extended_music` | PC version: `1` the dat folder's music; `0` the originals from a `musicas-originais` folder next to `dat` | `1` |
| `credits_music` | the staff roll's song: `jp` (the PC version's) or `us` | `jp` |
| `haptics` | **experimental:** a DualSense's actuators' strength, 0 (off) to 2 | `0` |
| `story_save` | the save whose story state free play (F2, the stage browser) starts from: a slot number (`DASH2-NN.DAT` next to `dash2.exe`, only read), a path, or `none` | `DASH2-00.DAT` when it exists |

With `lang=jp`, the text is whatever the `.DAT` files hold. **Experimental:** OpenDash recognises the `.DAT` files of the
dash2eng fan patch by their font and lays their English text out properly. Keep the original `dash2.exe`: the patch's
executable is not needed, and the banks kept in the executable (menus, item names, Data's hints) stay in Japanese. Not
every screen is known to work with the patch.

## Video

| Key | Values | Default |
| --- | --- | --- |
| `display` | `windowed`, `borderless`, `exclusive` | `windowed` |
| `texture_pack` | **experimental:** the texture pack's folder: the pages' larger images (see [texture_pack.md](texture_pack.md)); a relative path is from the exe's folder | `textures/` next to the exe, when present |
| `texture_dump` | **experimental:** the folder the pages missing from the texture pack are written to, the upscaler's input (see [texture_pack.md](texture_pack.md)); a relative path is from the exe's folder | none |
| `window` | the window's size, `WxH` (pixels) | 1280x720 |
| `fullscreen_mode` | the exclusive full screen's mode, `WxH@Hz` | the desktop's |
| `aa` | `auto`, `none`, `dlss`, `fsr`, `xess`, `nis` (each upscaler only when its DLL is next to the exe and the GPU supports it; outside Windows FSR 3.1 is built from the SDK), `msaa` (4x), `ssaa` (2x2 supersampling; both on any GPU, `aa_quality` has no say) | `auto` |
| `aa_quality` | `native`, `quality`, `balanced`, `performance` | `native` |
| `ray_tracing` | `1`: the sun's shadows ray-traced where the graphics card supports it; `0`: from a shadow map | `1` |
| `vsync` | `1`: frames wait for the display's refresh; `0`: as fast as the GPU goes (tearing; the game's speed is unchanged) | `1` |
| `fog` | `remaster`, `classic`, `off` | `remaster` |
| `fog_distance` | the remaster fog's distance scale, 0.25 to 4 | `1` |
| `fog_source` | the PS1 disc's stages: `opendash` OpenDash's fog on every stage, `ps1` only what the disc has | `opendash` |
| `water` | `remaster`, `classic` (the original screen wave in the flooded rooms) | `remaster` |
| `weather` | `remaster`: the snow falls in the world; `classic`: the game's screen layers | `remaster` |
| `dissolve` | `1`: the scenery between the camera and the characters in focus fades around them | `1` |
| `clearance` | `1`: the player's model is drawn out of the walls it sinks into | `1` |
| `particle_lights` | `1`: shots, explosions and the other additive effects light the opaque surfaces near them; `0`: only the light painted in the textures | `0` |

## Game

| Key | Values | Default |
| --- | --- | --- |
| `button_style` | the gamepad prompts: `playstation`, `xbox`, `steamdeck`, `switch` | `playstation` |
| `text_size` | the text windows and menus: `grande` (large), `medio` (medium), `pequeno` (small) | `medio` |

## Improvements

OpenDash's changes to how the game plays (F1, the setup screen). In co-op the host's choice counts.

| Key | Values | Default |
| --- | --- | --- |
| `improvements` | `0`: none of the ones below, the game plays as the original; `1`: the ones turned on | `1` |
| `moving_fire` | `1`: with the fire button held, running, turning or stopping does not interrupt the shots | `1` |
| `shot_cancel` | `1`: a tap forward cuts the end of the shot's animation, as in the original (which always has it, so it only counts with `moving_fire=1`) | `1` |
| `steady_lock_on` | `1`: no new lock-on through walls, and a hit does not break the lock | `1` |
| `quick_exits` | `1`: areas are left with a short fade, without the original's wipe | `1` |
| `quick_door_exits` | `1`: doors leave by the quick exit, without the original's wipe and fades | `0` |
| `dark_dungeons` | `1`: the dungeons' rooms get dark with distance, as on the PS1 (in co-op, each player's own choice) | `0` |

## Controls

`keys`, `pad` and `mouse` hold the bindings of the key configuration screen. The game writes them when the
bindings are changed in its options; they are not meant to be edited by hand. Without them the default bindings
are used.

## Netplay

See [netplay.md](netplay.md). A session (`net=host` or `net=join`) is co-op: the host's loaded game is the session's,
and a client follows it with no save of its own.

| Key | Values | Default |
| --- | --- | --- |
| `net` | `off`, `host`, `join` | `off` |
| `net_port` | the host's UDP port | `27460` |
| `net_join` | the host's `ip:port`, with `net=join` | none |
| `net_name` | this player's name | none |
| `net_key` | the session key; the host refuses players with a different key | none |
| `coop_gate` | a story gate in a session: `wait` until everyone has come, or `teleport` the others to it | `wait` |

## Overrides

Environment variables win over the file: `OPENDASH_DATA`, `OPENDASH_DAT_DIR`, `OPENDASH_EXE`, `OPENDASH_DISC`,
`OPENDASH_LANG` and `OPENDASH_LANG_DIR`. Command-line options win over both: `--setup` (the setup screen), `--lang`, `--aa`, `--aa-quality`, `--vsync`,
`--host`, `--join`, `--net-name` and `--net-key`.

## Examples

The PC version installed somewhere else:

```ini
dat_dir=D:/Games/Dash2/dat
exe=D:/Games/Dash2/dash2.exe
```

The PS1 disc, without the PC version:

```ini
data=disc
disc=D:/Games/Mega Man Legends 2 (USA).cue
```

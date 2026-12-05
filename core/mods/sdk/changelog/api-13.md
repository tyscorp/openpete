### Per-game SDK names

The per-game SDK (`openpete_sdk_symbols.h`, `openpete_sdk_wrappers.h`, `openpete_game_structs.h` and the name table behind `api->override_name`) follows the Spyro 2 and Spyro 3 decompilations to newer revisions. The built executables and overlays are byte-identical, so every address is unchanged; names the decompilations replaced are removed, with no alias. A mod using a removed name fails to compile against the api 13 SDK, or, for a name passed to `api->override_name`, fails to resolve at load. Spyro 1's SDK is unchanged.

Added:

| Game | Function names (`OP_FNADDR_*`) | Overlay ids (`OP_OVLID_*`) | Named globals (`OP_GADDR_*`) | Wrapper families (`OP_OVERRIDE_IMPL_*`) |
|---|---|---|---|---|
| Spyro 2 | 38 | 0 | 14 | 0 to 9 |
| Spyro 3 | 1598 | 1518 | 40 | 67 to 117 |

The Spyro 2 function names are its maths, vector and SPU library functions (`Atan2`, `Sin`, `Cos`, `VecAdd`, `VecNormalizeToSize`, `SpuInit`, `SpuSetVoiceAttr` and others). Each newly named function keeps its `func_<ADDR>` name as an alias, so a mod written against the address name still builds.

#### Spyro 3: renamed function

| Removed | Replacement | Address |
|---|---|---|
| `GetIntrMask` (`OP_FNADDR_GetIntrMask`) | `SetIntrMask` (`OP_FNADDR_SetIntrMask`) | 0x8005C7B8 |

#### Name-table rows ending in `.NON_MATCHING`

The name table carried a row `<name>.NON_MATCHING` for each function the decompilation also built from a non-matching C body. Spyro 2 drops 197 such rows and gains 32; Spyro 3 drops 249. Pass the name without the suffix (or the function's new name at the same address) to `api->override_name`.

#### Spyro 3: renamed and removed types (`openpete_game_structs.h`)

| Removed | Replacement |
|---|---|
| `PauseData2` | `DB` (the global is `g_DB`, `DB[2]`) |
| `CdLoc` | `CdlLOC` |
| `PathTag`, `PathNode` | `PathData` |
| `OvlHeader` | none; the moby update tables of the level overlays are the globals `g_MobyUpdate_level_<N>` |

#### Spyro 2: renamed globals

| Removed | Replacement | Address |
|---|---|---|
| `OP_GADDR_D_80064F14` | `OP_GADDR_g_CheatCodes` | 0x80064F14 |
| `OP_GADDR_D_80067020` | `OP_GADDR_g_SoundTablePtr` | 0x80067020 |
| `OP_GADDR_D_80067068` | `OP_GADDR_g_SpuDefinitionsPtr` | 0x80067068 |
| `OP_GADDR_D_80067E84` | `OP_GADDR_g_Camera` | 0x80067E84 |
| `OP_GADDR_D_80068370` | `OP_GADDR_g_Pad` | 0x80068370 |
| `OP_GADDR_D_80069A10` | `OP_GADDR_g_ActiveSounds` | 0x80069A10 |
| `OP_GADDR_D_80069FF0` | `OP_GADDR_g_Spyro` | 0x80069FF0 |
| `OP_GADDR_D_8006A91C` | `OP_GADDR_recordedInputs` | 0x8006A91C |
| `OP_GADDR_D_8006A95C` | `OP_GADDR_g_PsyqPad` | 0x8006A95C |

#### Spyro 2: globals now fields of `g_Camera`

Each name below addressed a byte range of `g_Camera` (type `Camera`, 0x1F4 bytes, in `openpete_game_structs.h`); read it as `OP_GADDR_g_Camera` plus the offset, or through the `Camera` field at that offset.

`OP_GADDR_D_80067E98` +0x14, `OP_GADDR_D_80067EAC` +0x28, `OP_GADDR_D_80067EB0` +0x2C, `OP_GADDR_D_80067EB4` +0x30, `OP_GADDR_D_80067EC4` +0x40, `OP_GADDR_D_80067EC8` +0x44, `OP_GADDR_D_80067ECA` +0x46, `OP_GADDR_D_80067ECC` +0x48, `OP_GADDR_D_80067ED0` +0x4C, `OP_GADDR_D_80067ED4` +0x50, `OP_GADDR_D_80067ED8` +0x54, `OP_GADDR_D_80067EDC` +0x58, `OP_GADDR_D_80067EE0` +0x5C, `OP_GADDR_D_80067EE4` +0x60, `OP_GADDR_D_80067EEC` +0x68, `OP_GADDR_D_80067EF0` +0x6C, `OP_GADDR_D_80067EF4` +0x70, `OP_GADDR_D_80067F00` +0x7C, `OP_GADDR_D_80067F04` +0x80, `OP_GADDR_D_80067F08` +0x84, `OP_GADDR_D_80067F14` +0x90, `OP_GADDR_D_80067F18` +0x94, `OP_GADDR_D_80067F1C` +0x98, `OP_GADDR_D_80067F20` +0x9C, `OP_GADDR_D_80067F24` +0xA0, `OP_GADDR_D_80067F28` +0xA4, `OP_GADDR_D_80067F2C` +0xA8, `OP_GADDR_D_80067F30` +0xAC, `OP_GADDR_D_80067F34` +0xB0, `OP_GADDR_D_80067F38` +0xB4, `OP_GADDR_D_80067F3C` +0xB8, `OP_GADDR_D_80067F40` +0xBC, `OP_GADDR_D_80067F44` +0xC0, `OP_GADDR_D_80067F48` +0xC4, `OP_GADDR_D_80067F4C` +0xC8, `OP_GADDR_D_80067F50` +0xCC, `OP_GADDR_D_80067F54` +0xD0, `OP_GADDR_D_80067F58` +0xD4, `OP_GADDR_D_80067F5C` +0xD8, `OP_GADDR_D_80067F60` +0xDC, `OP_GADDR_D_80067F64` +0xE0, `OP_GADDR_D_80067F68` +0xE4, `OP_GADDR_D_80067F6C` +0xE8, `OP_GADDR_D_80067F70` +0xEC, `OP_GADDR_D_80067F74` +0xF0, `OP_GADDR_D_80067F78` +0xF4, `OP_GADDR_D_80067F7C` +0xF8, `OP_GADDR_D_80067F80` +0xFC, `OP_GADDR_D_80067F84` +0x100, `OP_GADDR_D_80067F88` +0x104, `OP_GADDR_D_80067F8C` +0x108, `OP_GADDR_D_80067F90` +0x10C, `OP_GADDR_D_80067F94` +0x110, `OP_GADDR_D_80067F98` +0x114, `OP_GADDR_D_80067F9C` +0x118, `OP_GADDR_D_80067FA0` +0x11C, `OP_GADDR_D_80067FA4` +0x120, `OP_GADDR_D_80067FA8` +0x124, `OP_GADDR_D_80067FAC` +0x128, `OP_GADDR_D_80067FB0` +0x12C, `OP_GADDR_D_80067FB4` +0x130, `OP_GADDR_D_80067FB8` +0x134, `OP_GADDR_D_80067FBC` +0x138, `OP_GADDR_D_80067FC0` +0x13C, `OP_GADDR_D_80067FC4` +0x140, `OP_GADDR_D_80067FC5` +0x141, `OP_GADDR_D_80067FC6` +0x142, `OP_GADDR_D_80067FC7` +0x143, `OP_GADDR_D_80067FC8` +0x144, `OP_GADDR_D_80067FC9` +0x145, `OP_GADDR_D_80067FCA` +0x146, `OP_GADDR_D_80067FCB` +0x147, `OP_GADDR_D_80067FCC` +0x148, `OP_GADDR_D_80067FD0` +0x14C, `OP_GADDR_D_80067FD4` +0x150, `OP_GADDR_D_80067FD8` +0x154, `OP_GADDR_D_80067FDC` +0x158, `OP_GADDR_D_80067FE4` +0x160, `OP_GADDR_D_80067FE8` +0x164, `OP_GADDR_D_80067FEC` +0x168, `OP_GADDR_D_80067FF0` +0x16C, `OP_GADDR_D_80067FF4` +0x170, `OP_GADDR_D_80068000` +0x17C, `OP_GADDR_D_80068004` +0x180, `OP_GADDR_D_80068008` +0x184, `OP_GADDR_D_80068028` +0x1A4, `OP_GADDR_D_8006802C` +0x1A8, `OP_GADDR_D_80068030` +0x1AC, `OP_GADDR_D_80068034` +0x1B0, `OP_GADDR_D_80068038` +0x1B4, `OP_GADDR_D_8006803C` +0x1B8, `OP_GADDR_D_80068048` +0x1C4, `OP_GADDR_D_8006804C` +0x1C8, `OP_GADDR_D_80068050` +0x1CC, `OP_GADDR_D_80068054` +0x1D0, `OP_GADDR_D_80068058` +0x1D4, `OP_GADDR_D_8006805C` +0x1D8, `OP_GADDR_D_80068060` +0x1DC, `OP_GADDR_D_80068064` +0x1E0, `OP_GADDR_D_80068068` +0x1E4, `OP_GADDR_D_8006806C` +0x1E8, `OP_GADDR_D_80068070` +0x1EC, `OP_GADDR_D_80068072` +0x1EE, `OP_GADDR_D_80068074` +0x1F0

#### Spyro 2: globals now fields of `g_PsyqPad`

Each name below addressed a byte range of `g_PsyqPad` (type `PsyqPad`, 0x8 bytes, in `openpete_game_structs.h`); read it as `OP_GADDR_g_PsyqPad` plus the offset, or through the `PsyqPad` field at that offset.

`OP_GADDR_D_8006A95D` +0x1, `OP_GADDR_D_8006A95E` +0x2, `OP_GADDR_D_8006A95F` +0x3, `OP_GADDR_D_8006A960` +0x4

#### Spyro 2: globals now fields of `g_Spyro`

Each name below addressed a byte range of `g_Spyro` (type `Spyro`, 0x2C4 bytes, in `openpete_game_structs.h`); read it as `OP_GADDR_g_Spyro` plus the offset, or through the `Spyro` field at that offset.

`OP_GADDR_D_80069FF4` +0x4, `OP_GADDR_D_80069FF8` +0x8, `OP_GADDR_D_80069FFC` +0xC, `OP_GADDR_D_80069FFD` +0xD, `OP_GADDR_D_80069FFE` +0xE, `OP_GADDR_D_8006A000` +0x10, `OP_GADDR_D_8006A001` +0x11, `OP_GADDR_D_8006A002` +0x12, `OP_GADDR_D_8006A004` +0x14, `OP_GADDR_D_8006A005` +0x15, `OP_GADDR_D_8006A006` +0x16, `OP_GADDR_D_8006A007` +0x17, `OP_GADDR_D_8006A008` +0x18, `OP_GADDR_D_8006A009` +0x19, `OP_GADDR_D_8006A00A` +0x1A, `OP_GADDR_D_8006A00B` +0x1B, `OP_GADDR_D_8006A00C` +0x1C, `OP_GADDR_D_8006A00D` +0x1D, `OP_GADDR_D_8006A00E` +0x1E, `OP_GADDR_D_8006A010` +0x20, `OP_GADDR_D_8006A011` +0x21, `OP_GADDR_D_8006A012` +0x22, `OP_GADDR_D_8006A013` +0x23, `OP_GADDR_D_8006A014` +0x24, `OP_GADDR_D_8006A018` +0x28, `OP_GADDR_D_8006A01C` +0x2C, `OP_GADDR_D_8006A020` +0x30, `OP_GADDR_D_8006A040` +0x50, `OP_GADDR_D_8006A044` +0x54, `OP_GADDR_D_8006A048` +0x58, `OP_GADDR_D_8006A04C` +0x5C, `OP_GADDR_D_8006A050` +0x60, `OP_GADDR_D_8006A054` +0x64, `OP_GADDR_D_8006A058` +0x68, `OP_GADDR_D_8006A05C` +0x6C, `OP_GADDR_D_8006A060` +0x70, `OP_GADDR_D_8006A064` +0x74, `OP_GADDR_D_8006A068` +0x78, `OP_GADDR_D_8006A06C` +0x7C, `OP_GADDR_D_8006A070` +0x80, `OP_GADDR_D_8006A074` +0x84, `OP_GADDR_D_8006A078` +0x88, `OP_GADDR_D_8006A07C` +0x8C, `OP_GADDR_D_8006A080` +0x90, `OP_GADDR_D_8006A084` +0x94, `OP_GADDR_D_8006A088` +0x98, `OP_GADDR_D_8006A08C` +0x9C, `OP_GADDR_D_8006A090` +0xA0, `OP_GADDR_D_8006A094` +0xA4, `OP_GADDR_D_8006A098` +0xA8, `OP_GADDR_D_8006A09C` +0xAC, `OP_GADDR_D_8006A0A0` +0xB0, `OP_GADDR_D_8006A0A4` +0xB4, `OP_GADDR_D_8006A0A8` +0xB8, `OP_GADDR_D_8006A0AC` +0xBC, `OP_GADDR_D_8006A0B0` +0xC0, `OP_GADDR_D_8006A0B4` +0xC4, `OP_GADDR_D_8006A0B8` +0xC8, `OP_GADDR_D_8006A0BC` +0xCC, `OP_GADDR_D_8006A0C0` +0xD0, `OP_GADDR_D_8006A0C4` +0xD4, `OP_GADDR_D_8006A0C8` +0xD8, `OP_GADDR_D_8006A0CC` +0xDC, `OP_GADDR_D_8006A0D0` +0xE0, `OP_GADDR_D_8006A0D4` +0xE4, `OP_GADDR_D_8006A0D8` +0xE8, `OP_GADDR_D_8006A0DC` +0xEC, `OP_GADDR_D_8006A0E0` +0xF0, `OP_GADDR_D_8006A0E4` +0xF4, `OP_GADDR_D_8006A0E8` +0xF8, `OP_GADDR_D_8006A0EC` +0xFC, `OP_GADDR_D_8006A0F0` +0x100, `OP_GADDR_D_8006A0F4` +0x104, `OP_GADDR_D_8006A0F5` +0x105, `OP_GADDR_D_8006A0F6` +0x106, `OP_GADDR_D_8006A0F8` +0x108, `OP_GADDR_D_8006A0F9` +0x109, `OP_GADDR_D_8006A0FA` +0x10A, `OP_GADDR_D_8006A100` +0x110, `OP_GADDR_D_8006A104` +0x114, `OP_GADDR_D_8006A108` +0x118, `OP_GADDR_D_8006A110` +0x120, `OP_GADDR_D_8006A118` +0x128, `OP_GADDR_D_8006A11C` +0x12C, `OP_GADDR_D_8006A128` +0x138, `OP_GADDR_D_8006A12C` +0x13C, `OP_GADDR_D_8006A130` +0x140, `OP_GADDR_D_8006A134` +0x144, `OP_GADDR_D_8006A138` +0x148, `OP_GADDR_D_8006A13C` +0x14C, `OP_GADDR_D_8006A140` +0x150, `OP_GADDR_D_8006A144` +0x154, `OP_GADDR_D_8006A148` +0x158, `OP_GADDR_D_8006A14C` +0x15C, `OP_GADDR_D_8006A150` +0x160, `OP_GADDR_D_8006A154` +0x164, `OP_GADDR_D_8006A158` +0x168, `OP_GADDR_D_8006A15C` +0x16C, `OP_GADDR_D_8006A164` +0x174, `OP_GADDR_D_8006A168` +0x178, `OP_GADDR_D_8006A16C` +0x17C, `OP_GADDR_D_8006A170` +0x180, `OP_GADDR_D_8006A174` +0x184, `OP_GADDR_D_8006A178` +0x188, `OP_GADDR_D_8006A17C` +0x18C, `OP_GADDR_D_8006A180` +0x190, `OP_GADDR_D_8006A184` +0x194, `OP_GADDR_D_8006A188` +0x198, `OP_GADDR_D_8006A18C` +0x19C, `OP_GADDR_D_8006A1AC` +0x1BC, `OP_GADDR_D_8006A1AD` +0x1BD, `OP_GADDR_D_8006A1AE` +0x1BE, `OP_GADDR_D_8006A1B0` +0x1C0, `OP_GADDR_D_8006A1B1` +0x1C1, `OP_GADDR_D_8006A1B2` +0x1C2, `OP_GADDR_D_8006A1B4` +0x1C4, `OP_GADDR_D_8006A1B8` +0x1C8, `OP_GADDR_D_8006A1BC` +0x1CC, `OP_GADDR_D_8006A1C0` +0x1D0, `OP_GADDR_D_8006A1C4` +0x1D4, `OP_GADDR_D_8006A1C8` +0x1D8, `OP_GADDR_D_8006A1CC` +0x1DC, `OP_GADDR_D_8006A1D0` +0x1E0, `OP_GADDR_D_8006A1D4` +0x1E4, `OP_GADDR_D_8006A1D8` +0x1E8, `OP_GADDR_D_8006A1DC` +0x1EC, `OP_GADDR_D_8006A1E0` +0x1F0, `OP_GADDR_D_8006A1E4` +0x1F4, `OP_GADDR_D_8006A1E8` +0x1F8, `OP_GADDR_D_8006A1EC` +0x1FC, `OP_GADDR_D_8006A1F0` +0x200, `OP_GADDR_D_8006A1FC` +0x20C, `OP_GADDR_D_8006A200` +0x210, `OP_GADDR_D_8006A204` +0x214, `OP_GADDR_D_8006A208` +0x218, `OP_GADDR_D_8006A20C` +0x21C, `OP_GADDR_D_8006A210` +0x220, `OP_GADDR_D_8006A214` +0x224, `OP_GADDR_D_8006A218` +0x228, `OP_GADDR_D_8006A219` +0x229, `OP_GADDR_D_8006A21A` +0x22A, `OP_GADDR_D_8006A21C` +0x22C, `OP_GADDR_D_8006A220` +0x230, `OP_GADDR_D_8006A224` +0x234, `OP_GADDR_D_8006A228` +0x238, `OP_GADDR_D_8006A22C` +0x23C, `OP_GADDR_D_8006A230` +0x240, `OP_GADDR_D_8006A234` +0x244, `OP_GADDR_D_8006A238` +0x248, `OP_GADDR_D_8006A23C` +0x24C, `OP_GADDR_D_8006A240` +0x250, `OP_GADDR_D_8006A244` +0x254, `OP_GADDR_D_8006A248` +0x258, `OP_GADDR_D_8006A24C` +0x25C, `OP_GADDR_D_8006A250` +0x260, `OP_GADDR_D_8006A254` +0x264, `OP_GADDR_D_8006A258` +0x268, `OP_GADDR_D_8006A25C` +0x26C, `OP_GADDR_D_8006A260` +0x270, `OP_GADDR_D_8006A264` +0x274, `OP_GADDR_D_8006A268` +0x278, `OP_GADDR_D_8006A26C` +0x27C, `OP_GADDR_D_8006A270` +0x280, `OP_GADDR_D_8006A28C` +0x29C

#### Spyro 2: removed globals with no replacement

| Removed | Address | Names still at the address |
|---|---|---|
| `OP_GADDR_D_800106F4` | 0x800106F4 | - |
| `OP_GADDR_jtbl_800106F0` | 0x800106F0 | - |

#### Spyro 3: renamed globals

| Removed | Replacement | Address |
|---|---|---|
| `OP_GADDR_levelIndex` | `OP_GADDR_g_LevelIndex` | 0x8006C58C |
| `OP_GADDR_pauseData2` | `OP_GADDR_g_DB` | 0x8006FBFC |
| `OP_GADDR_D_level_17_80083EEC` | `OP_GADDR_g_MobyUpdate_level_17` | 0x80083EEC |
| `OP_GADDR_D_level_28_800862D4` | `OP_GADDR_g_MobyUpdate_level_28` | 0x800862D4 |
| `OP_GADDR_D_level_16_800866F8` | `OP_GADDR_g_MobyUpdate_level_16` | 0x800866F8 |
| `OP_GADDR_D_level_36_800867F4` | `OP_GADDR_g_MobyUpdate_level_36` | 0x800867F4 |
| `OP_GADDR_D_level_40_800872B4` | `OP_GADDR_g_MobyUpdate_level_40` | 0x800872B4 |
| `OP_GADDR_D_level_48_8008753C` | `OP_GADDR_g_MobyUpdate_level_48` | 0x8008753C |
| `OP_GADDR_D_level_18_80088184` | `OP_GADDR_g_MobyUpdate_level_18` | 0x80088184 |
| `OP_GADDR_D_level_38_80088504` | `OP_GADDR_g_MobyUpdate_level_38` | 0x80088504 |
| `OP_GADDR_D_level_25_800898D4` | `OP_GADDR_g_MobyUpdate_level_25` | 0x800898D4 |
| `OP_GADDR_D_level_45_80089AB8` | `OP_GADDR_g_MobyUpdate_level_45` | 0x80089AB8 |
| `OP_GADDR_D_level_27_80089BE0` | `OP_GADDR_g_MobyUpdate_level_27` | 0x80089BE0 |
| `OP_GADDR_D_level_15_80089D24` | `OP_GADDR_g_MobyUpdate_level_15` | 0x80089D24 |
| `OP_GADDR_D_level_26_8008ADD8` | `OP_GADDR_g_MobyUpdate_level_26` | 0x8008ADD8 |
| `OP_GADDR_D_level_10_8008B688` | `OP_GADDR_g_MobyUpdate_level_10` | 0x8008B688 |
| `OP_GADDR_D_level_37_8008BA38` | `OP_GADDR_g_MobyUpdate_level_37` | 0x8008BA38 |
| `OP_GADDR_D_level_12_8008BD18` | `OP_GADDR_g_MobyUpdate_level_12` | 0x8008BD18 |
| `OP_GADDR_D_level_35_8008C4CC` | `OP_GADDR_g_MobyUpdate_level_35` | 0x8008C4CC |
| `OP_GADDR_D_level_20_8008C550` | `OP_GADDR_g_MobyUpdate_level_20` | 0x8008C550 |
| `OP_GADDR_D_level_13_8008C5CC` | `OP_GADDR_g_MobyUpdate_level_13` | 0x8008C5CC |
| `OP_GADDR_D_level_30_8008D2D8` | `OP_GADDR_g_MobyUpdate_level_30` | 0x8008D2D8 |
| `OP_GADDR_D_level_47_8008DF5C` | `OP_GADDR_g_MobyUpdate_level_47` | 0x8008DF5C |
| `OP_GADDR_D_level_21_8008F6A0` | `OP_GADDR_g_MobyUpdate_level_21` | 0x8008F6A0 |
| `OP_GADDR_D_level_31_8008FAF8` | `OP_GADDR_g_MobyUpdate_level_31` | 0x8008FAF8 |
| `OP_GADDR_D_level_42_8008FEBC` | `OP_GADDR_g_MobyUpdate_level_42` | 0x8008FEBC |
| `OP_GADDR_D_level_46_80091B40` | `OP_GADDR_g_MobyUpdate_level_46` | 0x80091B40 |
| `OP_GADDR_D_level_11_80091ED4` | `OP_GADDR_g_MobyUpdate_level_11` | 0x80091ED4 |
| `OP_GADDR_D_level_44_80093E5C` | `OP_GADDR_g_MobyUpdate_level_44` | 0x80093E5C |
| `OP_GADDR_D_level_41_80096324` | `OP_GADDR_g_MobyUpdate_level_41` | 0x80096324 |
| `OP_GADDR_D_level_23_800963E4` | `OP_GADDR_g_MobyUpdate_level_23` | 0x800963E4 |
| `OP_GADDR_D_level_43_80096464` | `OP_GADDR_g_MobyUpdate_level_43` | 0x80096464 |
| `OP_GADDR_D_level_24_80096B68` | `OP_GADDR_g_MobyUpdate_level_24` | 0x80096B68 |
| `OP_GADDR_D_level_34_8009886C` | `OP_GADDR_g_MobyUpdate_level_34` | 0x8009886C |
| `OP_GADDR_D_level_14_800996EC` | `OP_GADDR_g_MobyUpdate_level_14` | 0x800996EC |
| `OP_GADDR_D_level_22_8009B090` | `OP_GADDR_g_MobyUpdate_level_22` | 0x8009B090 |
| `OP_GADDR_D_level_32_8009D030` | `OP_GADDR_g_MobyUpdate_level_32` | 0x8009D030 |
| `OP_GADDR_D_level_33_8009F264` | `OP_GADDR_g_MobyUpdate_level_33` | 0x8009F264 |
| `OP_GADDR_D_level_50_800A0654` | `OP_GADDR_g_MobyUpdate_level_50` | 0x800A0654 |

#### Spyro 3: removed globals with no replacement

| Removed | Address | Names still at the address |
|---|---|---|
| `OP_GADDR_jtbl_level_27_800746E8` | 0x800746E8 | `OP_GADDR_D_level_25_800746E8`, `OP_GADDR_jtbl_level_15_800746E8`, `OP_GADDR_jtbl_level_26_800746E8` |


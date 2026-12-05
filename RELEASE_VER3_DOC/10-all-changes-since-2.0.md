# Everything in 3.0.0 since 2.0.0

One line each; the tags are the ones in the code's comments and the log lines, so you can search for them. The full
working notes, with the logs each one came from, are in [devlog/](devlog/) (`PHASE1-PERF-AND-ROADMAP.md`, sections
in brackets, and `AUDIT.md`).

## Crash fixes
- **PG1b / PG1c, MX_IX_GUARD, EXT_REF_RACE, DECOMMIT_PARTIAL**: guards in the actor job lists and the awareness object
  array's free list (a hard `SIGSEGV` at `0x1000000010`, 101.log), a race on external references, partial decommits (§26, §32).
- **MG_CLEAR**: a memory-guard emergency that stayed stuck after memory came back, freezing the game in hitches (§23).

## PS5 memory
- **IMPORT_EVICT_FIX**: the game's memory pool imports thrashing on pause-menu exits and turn-backs (§20).
- **ZONE_FULL_LOAD**: textures of an area loaded at full size and the old ones purged behind the black screen (§24).
- **SWAP_TUNE**: the cold store aged active-area memory out after 60 s (a 121 ms hitch); 180 s now (§27).
- **MC1**: the world unloading after the Load menu (§37).

## Visual bugs
- **CM2b, LIGHT_HIST, HANDLE_ALIGN**: Bongo Bongo's and the water's 15 Hz flashing, the cubemap rounds' alignment (§15, §16).
- **FS_WAIT / CD2, PR_WAIT + FS_WAIT2 + PIPE_BRIEF_WAIT**: King Zora's cyan + black one-frame flashes (cold pipelines), Jabu-Jabu (§22, §25).
- **ASTC weight LUT (upstream #2909)**, **UPLOAD_GPU_CAP off**: black floor flashes (§19).
- **LENS_FG1**: the Lens of Truth's eye ring jumping and splitting (§36).

## Hitches and CPU
- **ASTC_NO_IMPORT, GPU_UNSWIZZLE_BC + TILE_SEQ_WC, DEAD_SAFE_PACE + KR_PACE**: the four big turn-hitch causes in 78.log (§18).
- **ALPHA_CACHE + MT_ALPHA**: 180° snap turns in Hyrule Field (§21).
- **ACT6c**: syscalls and identity chunks in the actor motion (Kokiri overlook CPU) (§31).
- **PR_WAIT_CAP**, **PK_START_FIRST + PK_LRU + WORKER_PRIO**: pipeline wait caps, priority inversions and redundant
  play-file writes (§33, §34).
- **HK1**: `HOS_HANDHELD_LOD`, `HOS_HANDHELD_FOLIAGE`, `HOS_HANDHELD_FOG`, the game's handheld LOD, foliage and volume fog
  docked too (§33).
- **ENV_INIT**: environment switches read before they were set (§14).

## Frame generation (FSR 3.1 frame interpolation, new in 3.0)
- **FSR3_HUD1, FSR3_MEM1, FSR3_CUT1, FSR3_PERF1–4, FSR3_INP1**: AMD FSR 3.1 frame interpolation on the HUD-less 3D, its
  memory guard, clean holds on camera cuts and menus, and its cost (§8, §9, §11, §13).
- **ACT1, ACT3, ACT4, ACT5, ACT6, ACT6b, ACT2**: actor motion for Link's hair, face, arms and boots, every limb, held
  objects and moving props, boulders that took each other's places (§10, §12, §28, §30). See [06](06-how-fg-sees-motion.pdf).
- **HB3, HB4, HB5**: speech bubbles and pickups sliding at 60, fades no longer taken for moving HUD (§16, §17, §35).
- **HUD1_CROP**: the HUD ghosting in handheld and cropped swapchains (§29).
- **FL2, FI_NEAR_GUARD, FI_OF_GUARD**: area-entry fades double-exposed, the faded Link in crawlspaces (§35).
- **CAM_CUT1**: a clean reset on every camera cut (§36).
- **LL1D**: low latency pacing on in the code, [07](07-lowlat-default.md) (§37).
- **HB7 + HB8 (+ HB_LOG)**: the R2 / Shoot Arrow prompt, [02](02-r2-prompt-hud-tracking.pdf) (§39).
- **FX1, off**: glowing effects shown from the real frame, [03](03-poe-souls-and-glowing-effects.pdf) (§40).

## Picture
- **MB1**: motion blur for the raw 30, [05](05-motion-blur.md) (§38).

## Builder, profiles, docs
- [08](08-builder-profiles-docs.md).

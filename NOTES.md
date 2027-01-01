# Longshot Oberon: notes

What the [README](README.md) says in short, in full: every part built for this port with its switch, the faults found on the way, and what earlier releases brought, with their numbers as measured then.

- [Custom implementations](#custom-implementations)
- [My own manual fixes and tests](#my-own-manual-fixes-and-tests)
- [Earlier releases](#earlier-releases)

## Custom implementations

Built for this port, for the base PS5. Each has a switch to turn it off. They are listed by area.

### Memory: 12 GB for the game, the driver and every texture

- **Memory guard** (`host/ps5/win32_ps5.c`). At start a 128 MB *parachute* of memory is taken and held. Under the
  texture reserve (768 MB free since 2.0), new textures are made smaller. Under 384 MB (since 2.0) the renderer enters *emergency* mode and drops textures unused for a
  few frames. If memory still runs out, the parachute is handed back at once. Under 192 MB for 2 seconds after that, or
  under 64 MB at any point, the title saves its caches and closes itself. This is the reason a memory problem ends the
  game and never takes the whole console down. (`HOS_PS5_MEM_GUARD`, `_PARACHUTE_MB`, `_MEM_LOW_MB`, `_MEM_FLOOR_MB`)
- **Swap file, the cold store** (`HOS_PS5_SWAP`, Longshot Oberon in-house). Game memory untouched for 180 s while
  comfortable (`>= 1,024 MiB` free) is written to `cache/longshot_swap.bin` and its memory given back while free memory
  is under 1,536 MiB. In 3.1.0, **pressure-tiered cold storage** (`SWAP_PRESS_TIER`) steps the age down to 90 s under
  1,024 MiB and 60 s under the 768 MiB texture reserve (pausing for 3 s on any read-back outside emergency) so cold pages
  from earlier areas reclaim promptly during the town and flute transitions without thrashing active areas. It
  releases its lock while writing (`HOS_PS5_SWAP_YIELD`).
- **Dynamic decommitted-unit trimming under pressure** (3.1.0, `KEPT_PRESSURE`, Longshot Oberon in-house). Keeps up to
  256 MiB of decommitted guest units while free memory is comfortable (`>= 1,024 MiB`), and trims down to 64 MiB under
  1,024 MiB (32 MiB under 512 MiB or emergency) in 4 → 2 → 1 MiB aligned passes so idle guest units don't starve RADV.
- **Pre-zeroed direct memory & atomic scratch mapping** (3.1.0, `PS5_ZERO_BEFORE_MAP` / `SWAP_RO_RECLAIM_NOTE`, Longshot
  Oberon in-house). Newly committed and decommitted guest units are zeroed in a private VA outside RADV's address windows
  before mapping, using atomic `MAP_FIXED` replacement so no unmapped hole or multi-thread zeroing race can fault.
- **VRAM compaction wake after purges & fast on-screen texture restoration** (3.1.0, `PS5_COMPACT_PRESS` /
  `PS5_RESTORE_VISIBLE`, Longshot Oberon in-house). Compaction tracks actual PS5 direct-memory room (`< 1,024 MiB`) and
  wakes right after area or large budget purges instead of sitting on half-empty 16 MB blocks. When memory recovers above
  `restore_room`, pressed textures currently on screen (largest first, byte-paced like `TP6` and registered in
  `tp_remaking`) restore in seconds instead of minutes, and crushed `32×32` aux (normal/roughness) maps upgrade once to
  `512×512` immediately instead of staying stuck below 1,024 MiB.
- **Zero reclaim.** Every 20 seconds, game memory that held only zeros on two looks goes back to the pool. Memory
  handed to the GPU or to file reads is never touched. In early runs it gave back about 400 MB. (`HOS_PS5_ZERO_RECLAIM`)
- **Cold-memory meter.** It measured how much game memory stays untouched for 1, 5 and 10 minutes, which is what showed
  that a swap file would pay off. (`HOS_PS5_COLD`)
- **Texture reserve and budget.** 768 MB is always kept free for the game (1 GB before 2.0), the renderer's texture budget is 1,536 MB
  (1,280 before 3.2.0), and textures are capped at 1536 texels (1024 before 3.2.0; built in since 3.3.0), a single one at
  2048 (4.7.0, `RX_VK_TEX_MAX_DIM_2D`). Arrays over 1536 are held back in code, because 2048 for all of them once crashed the whole console. (`HOS_PS5_TEX_RESERVE_MB`, `RX_VK_VRAM_MB`, `RX_VK_TEX_MAX_DIM`)
- **Dedicated images only at about 1 MiB and up, and only while memory is short.** An "every image dedicated" experiment
  at 2 MiB and up once crashed the console into safe mode, so this rule is fixed.
- **Textures don't age in pause and menu frames.** Opening the inventory no longer evicts the world's textures, which
  removed the unpause hitch. (`RX_VK_EVICT_PAUSE_AGE`)
- **Packed shader code freed** once a program is loaded: about 100–120 MB of heap. (`RX_VK_DROP_PACKED`)
- **Depth images never filled from game memory**, which never holds their contents. One 2400×2400 shadow map upload went
  from 36 ms to nothing. (`RX_VK_DEPTH_UPLOAD`)
- **Close after shader preparation.** The translation's heap is not given back, so a start that translated shaders
  closes cleanly instead of playing on with gigabytes missing. (`RX_VK_PS5_PREPARE_STAY=1` keeps playing)
- **Zero-filled data (.bss) kept under 176 MB**, with the check at the link. Above about 188 MB the console refuses
  to start the title, and on one firmware the refusal crashed the console's system process. Large tables live on the
  heap instead. (`PS5_BSS_LIMIT_MB`)
- **Pipelines of areas left behind let go** (2.0, `RX_VK_PIPE_AREAS=3`, `0` turns it off). A new area is recognised by a
  burst of new textures after a quiet load; the pipelines of the area three areas back are destroyed once the GPU is done
  with them, and the shader modules made again for them are let go after a minute unused (`RX_VK_PR_MODULES=0` keeps
  them). Heap growth per new area ~100–130 MB → ~24 MB over a 12-area session. (Idea: me!)
- **Smaller GPU imports** (2.0, `RX_VK_IMPORT_CHUNK_MB=2`). The game's memory handed to the GPU is imported in 2 MB
  pieces instead of 16: memory pinned by imports 2.0–3.1 GB → 1.2 GB, which is what ended the blurry-market textures.
- **Less heap churn** (2.0, `RX_VK_HEAP_KEEP`, `RX_VK_HEAP_KEEP2`). zstd contexts and shader-module buffers kept per
  thread, video frames' 3 MB buffers recycled, written-page lists and the skinned-draw list reused: about 4 GB less
  allocated and freed a session, and less memory stranded inside the heap.
- **Texture eviction that follows free memory** (2.0, `RX_VK_EVICT_SLIDE`): how long unused textures are kept slides with
  free memory, capped at 64 textures / 64 MB a pass, which halved the long frames of a 180° turn.
- **Kept-ready pipelines let go under pressure** (2.0, `RX_VK_KEPT_READY_PRESSURE_MB`) and rebuilt on a worker later.
- **More texture room on the base console** (3.2.0, Longshot Oberon in-house, measured over logged PS5 runs). Textures may be
  up to 1536 texels (`RX_VK_TEX_MAX_DIM=1536`, full-size 1365×1365 terrain arrays), the texture budget is 1536 MB
  (`RX_VK_VRAM_MB`) inside a 3072 MB render pool (`HOS_PS5_RENDER_MB`), compaction starts at 384 MB
  (`RX_VK_COMPACT_MB`), cold store aims for 1024 MB free (`HOS_PS5_SWAP_WANT_MB`, so nearby textures stay in memory
  during turns) and kept-ready pipelines are let go only under 960 MB (`RX_VK_KEPT_READY_PRESSURE_MB`).
- **Longshot 4.1 memory and texture work** (3.2.0, ported from Longshot v4.1.0 / nightly-1356, as also carried by
  ProjectReLink v0.7.9.5): SIEVE texture eviction (#2810, `RX_VK_EVICT_SIEVE`), a disk cache of ASTC alpha kinds and
  shared ASTC hashing (#3259, `cache/longshot_astc_kinds.bin`), dead GPU-import reclamation (#3438, `RX_VK_DEAD_IMPORTS`),
  overlapping memory-pool lookup and tracking (#3435) and merged readback refreshes (#3494).
- **Built-in defaults** (2.0). The tested memory and performance values are set in the title itself, after
  `longshot_env.txt` is read and never over a line in it.
- **Short-lived render targets in memory of their own** (3.3.0, `RTSMALL1`, Longshot Oberon in-house). The game gives each
  character near the camera a shadow map whose size changes every frame, about 49 images made and destroyed a second.
  Made between the frame's large targets, they left gaps those couldn't use: 31 blocks (496 MB) held 198 MB of images,
  and the textures went without that ~300 MB (evicted and rebuilt all the time: the hitches). Targets under ~2 MB now go
  to 8 MB blocks of their own. On the same route, frames over 40 ms went from 7.8 to 4.8 per 5 s with the 1536-texel
  textures. (`RX_VK_TARGET_SMALL_POOL=0` turns it off)
- **1536-texel textures built in** (3.3.0): a console whose `longshot_env.txt` lacked the line ran at 1024 unnoticed;
  1536 is now the default without it. `RX_VK_TEX_MAX_DIM=1024` still lowers it.

- **Memory given back while you play** (4.0.0, `PIN1`, `HOS_PS5_PIN_COUNT=0` turns it off, Longshot Oberon in-house). Every
  piece of game memory ever read from a file or handed to the GPU stayed marked as in use for the whole session, so the cold
  store could write out less and less (87% of its chunks blocked after a while) and free memory sank with play time. Uses are now
  counted and let go. Reading cold memory back is also about four times as fast (runs of up to 2 MiB).
- **A heap of its own for large blocks** (4.0.0, `BIGHEAP1`, `HOS_PS5_BIG_HEAP=0`, Longshot Oberon in-house): blocks of 16 KB to
  1 MB no longer leave holes between small ones, and their memory goes back when it is empty.
- **Packed shader code read when needed** (4.0.0, `LAZYDISK1`, `RX_VK_LAZY_FILE=0`, Longshot Oberon in-house): about 316 MB that
  were held in memory are read from the cache file instead.
- **Textures come back after a turn** (4.0.0, `TURNKEEP1`, `SMALLBACK1`, Longshot Oberon in-house): what was just on screen is
  kept longer, and textures made small while memory was short return to full size sooner.

### GPU: RADV on Oberon

- **AMD FSR 4 on the base console** (4.6.0, `F4L1`, `RX_VK_FSR4=0` turns it off). AMD has no FSR 4 for this GPU, which has neither the matrix units nor the dot product
  instruction it is made for. What runs is FSR 4.1.2 Lite, AMD's small INT8 network, as compute shaders whose dot products are made over into plain arithmetic: the picture
  is AMD's own bit for bit. It is built into the title, takes the same depth, motion and camera jitter as FSR 3.1, and feeds frame generation as FSR 3.1 does. See
  [`third_party/fsr4_lite`](third_party/fsr4_lite/NOTICE.md).
- **Sony's QSSR on the base console** (4.7.0, experimental, `QSR1`, `RX_VK_QSSR=0` turns it off). The PS5 Pro's upscaler, out of the player's own `libScePsmlMfsr2b.prx` in the title's `qssr` folder. The
  library writes commands for the GPU and expects a newer version of Sony's graphics library than the Vulkan driver starts. So a copy of it is marked for this title, a few of its calls come to ours, and its
  commands for a frame go over a place that the renderer keeps for them in the driver's command stream, between the upscaler's passes (`host/ps5/qssr.c`, `gpu/vk/vk_qssr.cpp`). Every packet is checked before
  it goes out. It takes the same depth, motion and camera jitter as FSR 4, and its time follows the size it works at: 1.8 ms at 1440p from 0.90, 2.85 ms at 4K from 0.75, which is where the render scale
  stops with it at 4K (`RX_VK_QSSR_MOST`). FSR 3.1 draws wherever it can't.
- **HDR10 with the driver as it is** (4.6.0, `HDR1`, `HOS_PS5_HDR=0` never asks for it). The driver registers its screen buffers as 8-bit SDR ones. HDR10's are the same four
  bytes a pixel in the same tiles under another format's name, so the link puts three small functions in front of the console's video calls, which name them HDR10 (`host/ps5/hdr_ps5.c`).
  If the console refuses, the same buffers go in as SDR at once, so there is always a picture.
- **Better textures** (4.6.0, `TQ1`, `TP7`). The console's GPU can't read the game's ASTC textures, so they are encoded anew on the GPU. Solid ones went into BC1; with memory to
  spare they now go into BC7, and both encoders were rewritten, for about 60% less error on test pictures. All of a texture's levels are made side by side in one go. `RX_VK_ASTC_BC7_ROOM_MB=0`: BC1 always.
- **The missing walls** (4.6.0, `TW1`, #68, #71). 4.5.0's leaner shaders looked up the game's pointers in a table that left out four gigabytes of its addresses, and
  walls, floors and plants whose data lay there were drawn white, black or not at all. The table covers them now. Only the pipelines of the shaders concerned are built once more.
- **Pools made ahead** (4.6.0, `DP2`, `RX_VK_DESC_POOL_SPARES=0`). Walking into a busy place made up to 300 descriptor pools in a few frames, between the draws. A worker makes them ahead now.
- **Mesh shaders as compute** (`RX_VK_FORCE_MESH_FALLBACK=1`, `RX_VK_FB_MULTI=1`). PS5_Mesa describes every PS5 GPU as
  GFX10.3, but the base console has GFX10.1-style primitive shaders and no mesh shaders, so the native task/mesh path
  hangs the GPU on the first 3D frame. Task and mesh programs run as compute shaders instead. A GPU-side gate draws their
  indirect draws record by record, which brings back the GPU-culled foliage.
- **The driver's NGG geometry path off** (`RADV_DEBUG=nongg`, set on every PS5; `HOS_PS5_NGG=1` keeps it). It is the
  same mismatch: with NGG on, long passes of lit draws stalled the GPU (the village gate, the night market's pine tree)
  until the console killed the title. Off, the hang was gone and the frame rate was unchanged.
- **GPU-hang watchdog.** After 3 seconds without a finished submission the title ends itself, with a GPU state dump in
  the log. (`RX_VK_GPU_HANG_SEC=3`). This also helps by not letting the console hard crash during any GPU hangs which
  could cause irreversible system corruption (reported by a tester on the early PS5_Hookshot - a crash caused a system restore)
- **Camera-turn textures, low resolution first** (2.0, `RX_VK_TEX_FIRST_SMALL_MB=24`). Past 24 MB of new textures in one
  frame, the rest are made at 256 texels and made again at their own size once the camera settles, largest on screen
  first. Real hitches dropped by about a third.
- **The exposure meter always read on time** (2.0, `RX_VK_METER_WAIT`). With late readbacks on, the meter's result could
  be a frame old and lit surfaces (water, glass under the guide's light) flashed in long sessions.
- **Reflection cubes redrawn in rounds** (2.0, `RX_VK_CUBEMAP_ROUNDS`): the two alternating cubes no longer go stale out
  of step, which made daytime water flash.
- **Async compute frame generation** (3.1.0, `RX_VK_FG_ASYNC=1`, `AC1`, Longshot Oberon in-house). Runs AMD FSR 3.1
  frame interpolation on the PS5's dedicated async compute queue (queue family 1) alongside graphics (queue family 0),
  taking ~3–4.5 ms/frame off the graphics queue as measured then.
- **FSR 3.1 reactive mask for water & effects** (3.1.0, `RX_VK_REACTIVE` / live menu toggle, Longshot Oberon in-house).
  Generates a reactive mask for water bodies, ripples, rain, smoke, fire and sparks so FSR 3.1 keeps them crisp without
  sizzling distant terrain.
- **PS5-safe in-game settings menu & live controls** (3.1.0, Longshot Oberon in-house on top of upstream Longshot's menu).
  Opened via `Touchpad + Options`, hides PC-only and OOM/softlock-prone options, and adds live PS5 controls for Render
  scale (`1.00–0.35` in `0.05` steps), Sharpness, Reactive mask, Frame generation (`Off` / `2x`), and Game frame rate cap
  (`30 fps` / `Unlocked`), plus restart-time Output resolution that switches the PS5 HDMI display mode automatically.
- **60 fps Load / Save / Autosave pickers & start-menu occlusion guard** (3.1.0, `MC1/G8` + `OCM1`, Longshot Oberon
  in-house). Runs the save/load/autosave pickers at native 60 fps under `HOS_MENU_60=1` and keeps occlusion queries armed
  across start-menu exits so world geometry never briefly unloads.
- **Refreshed console PGO profile** (3.1.0, `ps5/profiles/vk.profdata`, Longshot Oberon in-house). Re-recorded on a base
  PS5 for 3.1.0; updated profile-generation steps are in [PGO_AND_THINLTO.md](PGO_AND_THINLTO.md).
- **The ranch grass kept** (3.2.0, `LL1`, Longshot Oberon in-house). The mesh fallback's record buffer is 96 MB
  instead of 64: dense grass filled it in the colour pass, so blades drawn in depth were dropped in colour and showed
  the sky (white clumps in the horse's cutscene). Only the fallback programs are translated again; the rest of a prepared
  cache stays (`ps5/shader_stamp_pin.txt`).
- **Characters wait for their pipeline** (3.2.0, `RX_VK_CHAR_PIPE_SKIP=0`, Longshot Oberon in-house): a skinned draw is
  no longer skipped while its shader compiles, which flashed the hero white/cyan on entering water. Plus a missing compute
  barrier in the mesh-fallback indirect conversion.
- **Rain kept under FSR 3.1** (3.3.0, `REACTIVE5`, `RX_VK_REACTIVE_DETAIL`, Longshot Oberon in-house). The reactive mask
  gives thin streaks that stand above their surroundings (rain, sparks) a strength of their own (30 built in), so FSR no
  longer averages the graveyard's rain away. Broad layers (mist, water's surface, distant haze) keep the plain mask, so
  nothing far away warps.
- **Frame generation's fade model only for fades that move** (3.3.0, `FL3`, Longshot Oberon in-house). A dim that holds,
  like the old temple text box's spotlight, is no longer taken for a fade: the made frames' light shafts and walls
  flickered at 30 Hz while the box was up. Fades that move (a skipped cutscene, an area's fade) keep it.
- **FSR 3.1 without its jitter** (3.3.0, `RX_VK_FSR_JITTER=0` in the shipped `longshot_env.txt`). Some of the game's effect layers (the hall of light's platform glow, the shine on water) are
  drawn without the scene's jitter, and FSR dropped them for a frame several times a second. Edges are a touch less smoothed; Sharpness covers the softness.

- **Lossless close-up and crawl hole fix** (4.0.2, `JL1`, `RX_VK_LOSSLESS_TRUST=0` turns it off, Longshot Oberon in-house): the
  game fades out what comes close to the camera but keeps it in its depth and motion; the guide now checks that motion against
  the pictures before using it. See [LOSSLESS.MD](LOSSLESS.MD#ghosting-and-judder).
- **Less input delay with frame generation** (4.0.2, `QL1`, `RX_VK_ANTILAG_QUEUE` and `HOS_VI_SCREEN_RATE=0`, Longshot Oberon
  in-house): the 30 and 60 caps follow the screen's 59.94 Hz, and the swapchain no longer holds frames waiting to be shown.
- **A count draw of zero draws nothing** (4.0.2, `UP4244`, from upstream #4244, `RX_VK_COUNT_ZERO=0` turns it off).
- **Lossless Scaling 3.3 and its LSFG 4** (4.0.1, `LSG6`, `RX_VK_LOSSLESS_VERSION=3` keeps 3.1 with the new DLL, Longshot Oberon
  in-house): the new DLL carries its shaders only as Direct3D bytecode, so the title translates them on the console. See
  [LOSSLESS.MD](LOSSLESS.MD#lsfg-4-lossless-scaling-33).
- **Lossless Scaling frame generation** (4.0.0, `LSG1` to `LSG5`, Longshot Oberon in-house, after lsfg-vk). See
  [Lossless frame generation](README.md#lossless-frame-generation) and [LOSSLESS.MD](LOSSLESS.MD).
- **The frozen water town** (4.0.0, `FBRUN1`, `RX_VK_FEEDBACK_RUNS=0`, Longshot Oberon in-house): its snow is drawn in long
  runs that read the picture they write, and each draw got a pass of its own. Such runs now stay in one pass, and the mesh
  fallback's draws go in batches (`FBATCH1` to `FBATCH3`, after Longshot #3490): GPU 42–47 → about 14 ms a frame.
- **The ice cave flicker** (4.0.0, `BANKCACHE1`, Longshot Oberon in-house): a shader could be handed old words of a cached uniform
  bank, so the icicles lost their light every other frame.
- **Fades to black and Game Over under frame generation** (4.0.0, `FL4`, `FL5`, Longshot Oberon in-house): no white dots, outlines
  or flashing.

### CPU: the replay and the game's threads

- **Native thread-local storage** for the runtime and the renderer. The SDK's compiler wrapper emulates TLS, which made
  every access a library call. With native TLS each access is one load. It needed its own linker layout, because the
  console's loader rejects 64-byte TLS alignment. (`PS5_NATIVE_TLS`)
- **Native 60** (4.5.0, `RX_VK_TURBO=1`, Longshot Oberon in-house). The game and the renderer work on two frames at once, in the order the console itself does it, each on cores of its own. A draw that is much like
  the last one goes a short way, what the next draws need is fetched ahead, the GPU's passes keep its caches, and frames are handed to the screen by a thread of their own. About 4.4 µs a draw now, from 8.4 in 3.0.0.
  Each part has an off switch in `longshot_env.txt`.
- **Renderer profile-guided optimisation for the console** (`PS5_VK_PGO`). A counting build writes its profile on the
  console (`host/pgo_rt.c`), and the release build is optimised with it: replay 11.2–11.6 → 10.7 µs a draw when it came in. The profile
  ships in `ps5/profiles/vk_render.profdata`.
- **ThinLTO for the renderer** (`PS5_VK_LTO=thin`): 10.7 → 10.1 µs a draw then.
- **The 4,157 hottest game functions at -O2** (Longshot's list of 680, and what a console run showed beside them), split into 16 pieces so they compile in parallel.
- **Native floating point for the game's code** (2.0, `RX_FP_NATIVE=2` at build time since 4.5.0, `recomp/fp_native.py`): the lifted
  code's floats are the host's, without the FPSR bookkeeping the game never reads. The game's CPU stopped setting the
  frame rate.
- **The game's hot code built with the console profile too** (2.0, `PS5_PGO`): one recording on the console serves the
  game's hot chunks and the renderer (`ps5/profiles/vk.profdata`; the renderer has one of its own since 4.5.0).
- **Crash guards in the game's actor jobs** (2.0, `recomp/game_patches.py`): empty entries in the actor job lists are skipped
  instead of followed, which ended a crash on entering busy areas without slowing the game's threads.
- **Locked 30, paced like a console** (the menu's frame rate cap). The game steps exactly 1/30 s each frame, and the PS5's
  video output shows each frame for two vblanks through PS5_Mesa's flip-rate call. Movies keep their own rate.
- **Leaner replay** (3.2.0, ported from Longshot v4.1.0 / nightly-1356): lean descriptor pushes and bulk push-constant
  stores (#3048, #3328), a fast texture B-tree lookup (#3001), occlusion reports listed at submit time (#3493) and
  retired render targets cleaned up by the recorder (#3328).
- **Cheaper uniform and write-back lookups** (3.3.0, ported from Longshot #2899 and #2952): eight uniform-buffer gaps kept
  a thread instead of one (`RX_VK_UB_GAP8`), and a lock-free first check of the GPU-written pages
  (`RX_VK_WB_LEARN_FAST`). Same answers, less work a draw.
- **Movies decoded ahead** (3.3.0, `VAHEAD1`, `HOS_VIDEO_AHEAD`, Longshot Oberon in-house). The AV1 pictures were decoded
  on the game's movie thread when it asked for one, so a slow picture (a cut, a fast pan) stopped the movie on it: the
  title screen's ride stuttered at the same places every time. A thread of the decoder's own now keeps up to 8 pictures
  ready (`HOS_VIDEO_AHEAD=0`: as before). The opening movie: 0 pictures skipped, the longest gap 39 ms.
- **Adult forest maze sound crash** (3.2.0, Longshot #3474, `HOS_SOUND_QUEUE_LOCK`): the game's sound-stop queue is
  locked, so bursts of stopped sounds no longer corrupt its free list.
- **Memory compares 32 bytes at a time** (4.0.1, `FM1`, `HOS_FAST_MEMCMP=0` turns it off, after PS5_Mariachii): the C library's
  `memcmp` and `bcmp` on the console compared a byte at a time; the renderer compares a lot of state with them.
- **A thread of its own for GPU submits** (4.0.0, `SUBQ1`, `RX_VK_SUBMIT_THREAD=0`, Longshot Oberon in-house). The driver's submit
  call does not return while the GPU is busy, and the renderer waited behind it for 3–10 ms a frame in heavy scenes. It no longer does.
- **Pipelines kept** (4.0.0, `PIPEKEEP1`, `WAITK1`, `VSTAND1`, Longshot Oberon in-house): pipelines of an area are no longer thrown
  away and built again on returning to it, which was the largest cause of stutters in the open field. The ones draws waited for are
  remembered for the next start.
- **Cheaper texture updates and camera turns** (4.0.0, `PARTUP1`, `COLDRUN1`, Longshot Oberon in-house): only the changed rows of a
  large texture are uploaded, and the open field's 40 MB ground set takes 4–10 ms instead of 25–28 on a turn.
- **From Longshot's nightlies up to 1648** (4.0.0): part length by how far the GPU is behind (#3903), plainer recorder packets and a
  capped render target pool (#4025), character shadow maps that keep their image (#2895).
- **Quiet log** (`HOS_KLOG=0`): only errors and crash lines go out.
- **Game-file dump for data research** (`HOS_FS_DUMP`). It made the shadow and saturation mods possible.

- **The GPU's progress counted right** (4.6.0, `SEQ1`, `HOS_PS5_SEQ=0`). The driver works out how far the GPU is from two numbers, and read them in the wrong order. A thread
  paused between the two made the count jump to a huge value for the rest of the run: everything counted as finished at once, and memory was reused while the GPU still read it. Single
  flashing frames, a HUD gone for a frame, judder and some crashes came from that.
- **One thread counts the free memory** (4.6.0, `ROOM1`, `ROOM2`, #73). Finding out how much memory is free means walking the console's whole memory map, and the render thread did it four times a
  second. The memory guard's thread does it now, away from the renderer's cores, and what is taken in between counts at once: an area's first frames used to take 400 MB before anybody looked again.

### Picture, sound and DualSense

- **The controller's speaker** (4.6.0, `SPK1`, #55). A port of [@chulinx](https://github.com/chulinx)'s
  [branch](https://github.com/chulinx/longshot-oberon/tree/feat/ps5-dualsense-speaker), after upstream Longshot's controller-speaker mod: the sounds are told apart by their
  checksums, mixed on their own and played through the console's port for the pad. By the menu, live.
- **HD rumble, light bar and triggers** (4.6.0, `HAP1`, `host/ps5/pad_feel.c`, Longshot Oberon in-house). The vibration is played as sound through the console's vibration port, one
  channel a hand. 4.7.0: the tones, the motors' stand-in and the triggers' kicks are those of [RenHDrum](https://github.com/trzz1214/RenHDrum) v0.8.1, in C
  (`host/ps5/renhdrum_ps5.c`), and what the hero does is felt in the hands, the triggers and the light bar as in
  [Pulse of Time](https://github.com/Balemuni/pulse-of-time) (`host/ps5/pulse_of_time.c`).
  The short kicks of a swing or a hit go only to a trigger that is pulled (`HAP5`, in 4.7.0 from its second zip on). On one nobody touched they
  could not be felt, and its motor was heard running out and back at every swing (`HOS_PS5_TRIGGER_PULSE_UNTOUCHED=1`: as before).
- **The sky fix.** New half-screen depth images start at "far" (1.0) instead of 0.0, so the open field clouds no longer
  drop out for single frames and  they no longer flash.
- **Depth-comparison dummy.** Empty shadow-map slots read as lit, not black: correct shading where the game binds none.
- **Native 5.1 surround sound** (3.1.0, by [@mtp-24](https://github.com/mtp-24)). Opens the PS5's 8-channel `sceAudioOut`
  port when 5.1 is selected (`Speaker layout` in the in-game menu or `HOS_AUDIO_CHANNELS=6`), with automatic downmix to
  stereo if the console refuses the 8-channel port or Stereo is chosen.
- **DualSense gyro for motion controls** (3.1.0, ported from [@morpheus302](https://github.com/morpheus302)'s
  [PS5_Grapnel](https://github.com/morpheus302/PS5_Grapnel/blob/v0.2.1/host/posix/hos_sdl_ps5.c)). Slingshot and bow
  motion aiming via `hos_sdl_pad_has_sensor`, `hos_sdl_pad_sensor_enable` and `hos_sdl_pad_sensor` on
  `scePadSetMotionSensorState` (`HOS_PS5_MOTION=0` turns it off).
- **DualSense microphone for the flute** (3.1.0, ported from [@morpheus302](https://github.com/morpheus302)'s
  [PS5_Grapnel](https://github.com/morpheus302/PS5_Grapnel/blob/v0.2.1/host/posix/ps5_mic.h), using
  [@mihawk-99](https://github.com/mihawk-99)'s `PS5_RetroArch` method). `hos_sdl_mic_*` on `sceAudioIn` (player 1's port,
  background capture thread, mute and silence states honoured, toggled from Audio → Microphone). Your voice never leaves
  the console.
- **Cutscenes follow their movie** (3.2.0, `MS1`, `HOS_MOVIE_SYNC`, Longshot Oberon in-house; reported by
  [@thisisdeta](https://github.com/thisisdeta), #24). When the AV1 decoder drops pictures to keep up, the cutscene's frame
  count now follows the picture on screen and reaches the movie's last frame, so the ending goes on to "The End" and the
  villain cutscene stays in step. `HOS_MOVIE_SYNC=0` turns it off.
- **Gyro aiming, Longshot's decomposition** (3.2.0, Longshot #2558): heading and tilt are taken apart and filtered
  (`HOS_MOTION_TAU`), so aiming no longer drifts diagonal.
- **PS5 touchpad prompts** (3.3.0, reported by [@valerian-constantin](https://github.com/valerian-constantin) and
  [@bluegaterune](https://github.com/bluegaterune)). The game's Minus prompts (the Threads of Time and others) show the
  touchpad, not the Create button, and the Basic Controls page draws its touchpad, d-pad and L/R lines on the right
  parts of the PS5 controller.
- **Chinese, Japanese and Korean in the settings menu** (3.3.0, reported by [@Master-Leee](https://github.com/Master-Leee)):
  Noto Sans CJK (OFL 1.1, `title/fonts/`), loaded only for the language in use, and for the names in the language rows as you get to them.
- **Separate saves per PS5 user** (3.3.0, opt-in, suggested by [@novais1st](https://github.com/novais1st)):
  `HOS_PS5_SAVE_PER_USER=1` gives each console user saves of their own and all guests one shared save; the saves from
  before go to the first user to start with it on. Off, every user shares one save, as before.
- **Minimal start-up screen** (3.3.0, opt-in, `RX_VK_MINIMAL_LOADSCREEN=1`): the shader and pipeline start-up screen as
  black with the game's own emblem loading icon in the corner, like a console title. The icon is made from your game
  file by the builder (`recomp/loading_icon.py` → `loading_icon.bin`) and never shipped.
- **Black props fixed.** The shader translator's guest page table now starts at the PS5 heap's address (16 GB), so the
  black boxes and props and the missing grass are gone.

### The builder

- `build.sh` and the bundled `deps/`. A self-contained clang/lld 18, Python 3.12 with the build's packages, and every
  PS5 library prebuilt, so a build needs nothing from the PC but bash and coreutils.
- It can check the game file (title, update and the hash of every file it reads; skipped by default since 3.0, see
  [What you need](README.md#what-you-need)) and lifts the game with Longshot's hot list. It makes the shader list and
  the PS5 button prompts from the game's own files, builds with the console profile and ThinLTO, and lays out the title
  with the shipped settings and mods.
- Checked against the development build: from the same `.nup`, the builder produces identical game code, an identical
  shader list and identical prompts.
- **`build.cmd`, the Windows builder** (2.0): the same steps in Python (`ps5/win_build.py`, `ps5/tools/link.py`) with the
  Windows tools in `deps/windows/`. Builds are reproducible: source paths are relative to the tree, `__FILE__` is mapped,
  so Windows and Linux builds from the same zip make a byte-identical `eboot.bin` (checked for 2.0, every one of its 502 objects).
- **A faster start with the shaders ready** (3.2.0, by [@feliperugai](https://github.com/feliperugai), #26). The
  pipeline notes are read with positioned reads instead of ~117,000 seeks, and the bar moves on these starts:
  "Loading pipelines" 24 s at 0% → 12.7 s.
- **macOS builder** (3.2.0, by [@yimengfan](https://github.com/yimengfan), #28; untested by me). `build.sh` runs on
  Apple Silicon macOS with Homebrew's LLVM/LLD; see [Build on macOS](README.md#build-on-macos).
- **The shipped `longshot_env.txt` on every build** (3.3.0): `build.sh` kept an existing one in `dist/`, so new
  defaults never reached it (`longshot_env.previous.txt` keeps the one it replaces). `build.cmd` always did.
- **Building over an old folder** (4.6.0, `SF1`, #63). The builder compiled every source file it found, also the ones an older release had left in the folder, and stopped at `host/oot_state_tap.c`. The folders name their files now
  (`sources.txt`), and what is not named is left alone. Checked over each of the 17 releases before this one: always the same list of files to build.
- **The game file found for you** (2.0): the `.nup` beside `build.sh` / `build.cmd` when none is named, and on the
  console `game.nup` in the title folder itself, besides PS5_Lichii's folders and `HOS_PS5_NUP`.

## My own manual fixes and tests

Everything here was found and confirmed by me playing on a base PS5 with a kernel log (klog) running: more than 150 logged runs.
Each change was TESTED AND FIXED on its own, with a backup and an off switch, and the logs are the evidence.

| Problem | What was seen | Cause | Fix |
|---|---|---|---|
| GPU hang on the first 3D frame | Black screen, console GPU reset | Native mesh shaders on a GPU without them (see above) | Mesh programs as compute (`RX_VK_FORCE_MESH_FALLBACK`) |
| Out of memory at the first area change | Opening the door to the first forest: free memory hit 5 MB, GPU protection fault, the system UI restarted | 7–8 GB of game memory plus the driver's buffers plus textures over 12 GB | Memory guard, zero reclaim, texture reserve, compaction with 16 MB image blocks |
| Whole-console crash | The console restarted | `RX_VK_TEX_MAX_DIM=2048` | Texture size capped in code: 1024, then 1536 since 3.2.0 (built in since 3.3.0); arrays never over 1536 |
| Console into safe mode | Needed a system reinstall | Every image of 2 MiB and up given dedicated memory | ~1 MiB rule, only while memory is short |
| Black props, black boxes, missing grass | All over the world | Every pointer the shaders loaded from a game pool read 0: the translator's page table covered 64 GB and 508 GB, the PS5 heap is at 16 GB | Page table window at the heap's address (found by translating the programs offline and reading their SPIR-V) |
| Voices missing | Narration and voice lines silent | Romfs paths with `//` | Longshot #1346 |
| Title refused to start, console system process crashed | "Not enough flexible memory to load executable" | .bss over the console's flexible memory | Tables to the heap, 176 MB check at the link |
| Clouds flashing in the open field | Clouds gone for single frames | Recreated half-size depth images started at 0.0, so the clouds failed their depth test | The sky fix (see above). It took 30+ test runs: every other rule tried either whitened the world or broke after the old temple |
| White world frames | Single white frames, worst in the market | An experimental second read of the game's render conditions | That experiment switched off for good |
| The old temple light rays flashing | The rays flickered | An exposure-meter reading that came back zero reused a stale result | That hold switched off |
| GPU hang on lit draws | Freeze, then the title killed: the village gate route and the night market's pine tree | RADV's NGG geometry path on GC 10.1.3 | NGG off. Ruled out on the way, one run each: resolution, the breakable crates, cold store, VRAM compaction, texture eviction, the light-list loop, memory, occlusion queries, draw state, vertex data, any single program, shader loops, primitive binning |
| The game stops before "The End" (3.2.0) | After the credits, the grown hero alone in an empty scene; the villain cutscene out of step (#24, @thisisdeta) | The movie decoder dropped 102 of the last movie's 7,343 pictures to keep up, the cutscene's 7,343-frame timeline never caught up and never reached its last frame | The cutscene's frame count follows the picture shown (`MS1`) |
| White grass in the horse's cutscene at the ranch (3.2.0) | White/cyan clumps where grass should be | The mesh fallback's 64 MB record buffer filled in the colour pass of dense grass: blades written to depth were dropped in colour and the sky showed through | 96 MB buffer, only the fallback shaders translated again (`LL1`). Ruled out first: depth bias, LOD, foliage, mods, culling and barrier switches |
| A wall lighting up as you approach | One building lit far too bright | The lit shaders' local-light list held up to ~24,000 lights a cell | First held by `RX_VK_LIGHT_CAP`, which made water flash in long sessions; no longer seen with the later fixes, the cap off (`0`) |
| Camera-turn hitches | 30–100 ms frames when turning | Hundreds of textures uploaded in one frame | Layer-batched uploads, ASTC read in place (2.6 GB not copied a session), the upload budget, the ASTC decoder with LDS scratch |
| Unpause hitch | A stall after the inventory | Textures evicted as "unused" during the pause | Pause frames don't age textures |
| Docked 1080p in the market | Two memory emergencies | 130–450 MB more for the renderer at native 1080p | From 3.0 to 4.6.0 the shipped setup was docked 1080p with the 3D at 0.9 (1746×982) upscaled by FSR 3.1, for much less memory; native 1440p costs another ~500 MB. Since 4.7.0 it is 1440p with the 3D at 0.9 |
| Slow frames from the present | ~3 ms waiting on the present's copy | A submission of its own | The present's copy merged into the frame's last submission |
| Crash entering the town | A crash on the area's entry, in the game's actor jobs | An empty entry in an actor job list, followed | Empty entries skipped (2.0, the crash guards) |
| Water and glass flashing in long sessions | A light flash on reflective surfaces, also lit by the guide | The exposure meter's readback read a frame late | The meter always waits (2.0) |
| Daytime water flashing | Water flashed on some turns | The two alternating reflection cubes stale out of step | Cube faces redrawn in rounds (2.0) |
| Blurry market textures | Thousands of textures made small a session | 2–3 GB of game memory pinned by GPU imports | 2 MB import pieces (2.0): 2 a session |
| Heap growing with every area | ~100–130 MB more per new area | Pipelines and shader modules of every area visited kept | Areas left behind let go (2.0) |
| Neighbouring-area preload loop | A reload loop at the canyon gate | The preloaded neighbour's choice flickering | Longshot #1814 / #1870 and ReLink's "hold only a flip back" rule |
| Hitches with 1536-texel textures (3.3.0) | ~8 frames over 40 ms every 5 s, textures evicted and rebuilt all the time | Short-lived render targets fragmented their 32 MB blocks: 496 MB of blocks for 198 MB of images | Small targets in blocks of their own (`RTSMALL1`): 4.8 per 5 s |
| Title screen movie stuttering (3.3.0) | The ride across the open field stopped at the same places every time | The AV1 decode ran on the game's movie thread, a slow picture held it | Pictures decoded ahead on a thread of their own (`VAHEAD1`) |
| Rain fading under FSR (3.3.0) | The graveyard's rain gone while the camera held still | Thin streaks gave a reactive mask of only 0.02–0.04 | A boost for thin streaks (`REACTIVE5`) |
| The old temple text box flicker (3.3.0) | Light shafts and walls switching brightness every other frame | Frame generation's fade model applied to the box's uneven spotlight | Only fades that move use it (`FL3`) |
| The hall of light water and platform flicker (3.3.0) | A glow layer gone every 3, 3, 4 frames | FSR 3.1's 10-step jitter: effect layers without the scene's jitter dropped in 3 of its steps | `RX_VK_FSR_JITTER=0`. Ruled out first: frame generation, the reactive mask, occlusion queries, the reflection cube, late light records, 30 vs 60 fps |
| Lossless jelly up close and in crawl holes (4.0.2) | Shards and wobble on the walls near the camera, also near the hero's head | The game fades what is close to the camera out of the picture but not out of its depth and motion, and the guide moved the visible stone by them | The guide checks the game's motion against both pictures first (`JL1`) |
| Input delay with frame generation (4.0.2) | Frame generation felt late | The 30 cap ran a thousandth faster than the 59.94 Hz screen: the swapchain stayed full, each frame 2–3 refreshes behind | Caps at the screen's rate, presents wait for room (`QL1`) |
| Inventory editor not updating (4.0.1) | Unlock, relock and amounts shown only after closing and reopening the menu; an amount moved by one whatever the presses | Every edit went into one slot the game takes once a frame | Edits queued and the card updated at once (`INV2`) |
| Frozen water town at 16 fps (4.0.0, #47) | GPU at 42–47 ms a frame, 290–510 passes | The snow's draws each read the target they write, and each got a pass of its own | Such runs kept in one pass (`FBRUN1`), the mesh fallback in batches: about 30 fps, GPU about 14 ms |
| Icicles flickering in the ice cave (4.0.0, #47) | The icicles dark every other frame, also without frame generation | A cached uniform bank marked as checked although only its first part was: the icicles read another draw's light data | The cache remembers how much was compared (`BANKCACHE1`). Ruled out first: the light tables, culling, late readbacks, occlusion queries, barriers |
| Memory shrinking over a session (4.0.0, #45) | Free memory from about 1.5 GB to 630–900 MB, then blurry ground and hitches | Memory read from files or handed to the GPU stayed marked as in use for good | Uses counted and let go (`PIN1`), large blocks in a heap of their own |
| Below 30 in busy places (4.0.0) | 3–10 ms a frame lost while the GPU was not late | The driver's submit call blocks while the GPU works, and the renderer held a lock over it | Submits on their own thread (`SUBQ1`) |
| The hero see-through in 180° turns with Lossless (4.0.0) | the hero transparent, doubled, his shield juddering for a few frames | The picture moves too far between two frames to be followed | Those frames made from the game's motion and depth (`LSG5`) |
| Walls and floors white, black or missing (4.6.0, #68, #71) | Dungeon walls gone, with 4.5.0's leaner shaders on | The leaner shaders' check for the game's pointers was four gigabytes short, and what lay beyond was read as zeros | The second window of addresses added (`TW1`). Ruled out: the copies the console's order binds (a watch for exactly that never saw one) |
| Short stalls in busy places (while testing 4.6.0) | 57 to 58 fps where 60 held before, up to 8 ms at a time | The memory guard's thread went before the game's at every look, a game thread moved to the recorder's core, and the recorder waited for it: 226 times in 9 minutes | The guard on cores of its own, ahead only while memory is short (`ROOM2`) |
| Single flashing frames, judder, crashes (4.6.0) | A frame of the wrong picture or without the HUD now and then, the picture shaking, a crash after minutes | The driver read the two numbers its count of the GPU's progress comes from in the wrong order. A thread paused between them broke the count for the rest of the run, and memory was used again while the GPU still read it | The numbers read in the right order (`SEQ1`) |
| The title closing on an area change (4.6.0, #73) | Closed at 60 MB free while an area loaded | The free memory was up to a quarter of a second old, and the guard gave up at the same look at which its reserve would have saved it | What is taken counts at once, and the reserve goes first (`ROOM1`, `GUARD2`) |

Also measured and dropped, so nobody has to try them again: keeping textures longer (no gain at 4.0; since 4.6.0 they stay longer only while memory is free), tiered texture shrinking
(memory emergencies), a CPU core mask (9% slower), a descriptor fast path (not worth it).

## Earlier releases

**4.6.0: AMD FSR 4, HDR10, sharper textures, the missing walls back, and the controller's speaker.** AMD FSR 4 is now the default in the Upscaler row, beside FSR 3.1 and Off. The picture can go to an HDR TV as real HDR10. Textures keep far more of their colour and fine detail while there's memory for it. Walls and floors that 4.5.0 left white or see-through in some places are drawn again. A cause of random flashing frames, judder and crashes is fixed, and closing on area changes is reduced or possibly eliminated. New in the menu, off at first: the controller's speaker, its fine vibration, light bar and triggers. The shader cache is kept.

**4.5.0: Native 60 fps, stable - and it's the default now.** The game runs at its own 60 frames a second, with no generated frames, and that is the shipped profile (1080p, 90% render scale; 1440p since 4.7.0). The game and the renderer run on cores of their own, in the console's own frame order, and the renderer does far less per draw. Frame generation to 120 Hz stays available from the in-game menu, and costs much less. If you come from a release before 4.5.0, re-lifting the game on PC takes a while, and the console rebuilds a small shader pipeline the first time you open it (no more than ~10 minutes).

**4.0.2: no more jelly up close or in crawl holes with Lossless, and less input delay with frame generation.** Close to the hero's head and in crawl spaces, Lossless frames no longer break into shards and wobble, and frame generation's frames reach the screen about 30 ms sooner.

**4.0.1: Lossless Scaling 3.3 (LSFG 4) supported, a debug menu fix.** The `Lossless.dll` of Lossless Scaling 3.3 works: its new LSFG 4 runs, and LSFG 3.1 still runs from the DLL of 3.2.2 and earlier. The Debug tab's inventory editor shows a change the moment you make it, and an amount moves by as many as you pressed.

**4.0.0: Lossless Scaling frame generation, a smoother locked 30, and memory that no longer fills up over long sessions.**
Frames can be made by Lossless Scaling from your own `Lossless.dll`, with a guide written for this port that takes away its ghosting and judder.
The renderer no longer waits inside the graphics driver, used memory is given back while you play, the frozen water town went from about 16 to 30 fps, and the ice cave's icicles no longer flicker.

**3.3.0: fewer hitches with full-size textures, a smooth title screen, rain kept under FSR, frame-generation flicker fixes, CJK menu fonts and PS5 touchpad prompts.**
Short-lived render targets get memory of their own, so the textures keep theirs: with the 1536-texel textures (now built in) a logged route went from 7.8 to 4.8 frames over 40 ms per 5 s.
The game's movies decode ahead on a thread of their own, so the title screen's ride no longer stutters. Rain stays visible under FSR 3.1, the old temple text box and the hall of light's water no longer flicker, and the settings menu draws Chinese, Japanese and Korean.
Updating from 3.2.0 keeps your whole shader cache: nothing is translated again.

**3.2.0: the ending and the ranch cutscene fixed, a faster start, Longshot 4.1 memory and texture ports, and a macOS builder.**
The final cutscene reaches "The End" again, the horse's cutscene at the ranch keeps its grass, and a start with the shaders already prepared leaves "Loading pipelines" in about half the time, with a bar that moves.
Updating from 3.1.0 keeps your shader cache: only the ~2,300 mesh-fallback (grass) shaders are translated again, once, while you play.

**3.1.0: async compute frame generation, live in-game settings menu (`Touchpad + Options`), DualSense gyro & mic, and 5.1 surround.**
The game runs at a locked 30 and AMD FSR 3.1's frame interpolation runs on the PS5's async compute queue (`RX_VK_FG_ASYNC=1`), saving ~3–4.5 ms/frame on the graphics queue (~13–20 ms GPU time per 33.3 ms frame, 0 late frames).
**The town and flute warps hold full-size textures** with 0 low-memory emergencies, pressure-tiered cold storage, and fast on-screen texture restoration.
Render scale, sharpness, reactive mask, frame generation (Off / 2x), frame rate lock (30 / Unlocked), DualSense gyro/mic, and more can all be tuned live from the in-game menu.

What changed in 3.0.0 and how: [RELEASE_VER3_DOC](RELEASE_VER3_DOC/).

**3.0.0, its shipped profile** (`3b`: base PS5, docked 1080p, the 3D at 0.9 (1746×982) upscaled to 1080p by FSR 3.1,
locked 30 + frame generation to 60; 9 logged runs on the console, the first forest, the open field, the village, the town,
crawlspaces and ghost hunting):

| | Locked 30 (the game's own frames) | Frame generation 60 (what you see) |
|---|---|---|
| Frames | 29,441 | 44,416 |
| Pacing | 92.5% of the 160 five-second play windows at 29.5 fps or above | 97.1% shown 12–17 ms apart (a steady 60 on a 60 Hz TV); 30 late per 1,000 |
| Hitches | 16.8 frames over 40 ms per 1,000 (2.0.0: 31.6) | the same frames: a game frame that's late is late in both |
| Made by FSR 3.1 | | 86.5% of the frames between (the rest are clean repeats on camera cuts, menus and loads) |
| GPU | 17.5 ms a game frame (median; 19.8 at the 90th percentile) of the 33 ms a frame has at 30 | included |
| Memory | 0 emergencies | 0 emergencies |

Median 1,631 draws a frame in those runs. Routes differ between runs and versions, so compare loosely.

**2.0.0** (same profile without frame generation, 3D at 1536×864):

| Run | Average fps | Frames over 40 ms (per 1,000) | Memory |
|---|---|---|---|
| Locked 30, 12 areas by save loads | 29.6 | 31.6 | Heap grows ~24 MB per new area (was ~100–130) |
| Unlocked, long session | 46.7 (median 46.8, worst 10%: 37.3) | 9.9 | 0 emergencies, lowest free 773 MB |

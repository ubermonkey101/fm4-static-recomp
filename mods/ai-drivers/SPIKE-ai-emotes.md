# Spike: AI drivers that react to the player (emotes and behaviour)

Research spike, 2026-12-07, branch `spike/ai-emotes`. Investigation and logging only: nothing
here builds the feature. Every address is **Rev 1** (the title update this port runs).

The spike code is `src/ai_spike.cpp` (+ two hooks in `src/game_hooks.cpp`), all behind
`--fm4_ai_spike_log=true` and off by default. Evidence comes from three scripted Quick Races
(default car and track: Bernese Alps, 12 cars) driven by `tools/race.ps1`; logs and memory dumps
are in `.local/spike/run{1,2,3}-runtime.log` and `run{1,2,3}.bin` (not committed).

## Summary

| # | Question | Result |
|---|----------|--------|
| 1 | Per-car state (position, speed, race position, names) | **PASS** for position, velocity, progress, human/AI; race position PASS (computed from progress); **names PARTIAL** (lookup path found, not read live yet) |
| 2 | Player actions (hits, overtakes, off track) | **PASS** for contacts (who, how long, how hard) and overtakes; **off track PARTIAL** (wall contacts are seen; the game's off-track distance is not located) |
| 3 | AI behaviour and whether changes stick mid-race | **PASS**: aggression and its 15 derived passing values live in the per-driver CPassingDriver; a mid-race write plus the game's own blend function sticks to the end of the race. The effect on driving was not measured yet |
| 4 | Screen projection and emoji drawing | **Projection PARTIAL** (camera objects found, view/projection matrix not located yet). **Colour emoji glyphs FAIL**; an **image atlas works** with what the SDK already has, but needs an emoji image set (a new asset dependency: your call) |

Nothing found blocks the feature. Phases 1 and 3 can be built on what is known now; phase 2 needs
the camera matrix first.

## 1. Per-car state: PASS (names PARTIAL)

Object graph per car (all found by vtable scan of guest memory, 12 of each per race, player
included):

| Class | vtable | Notes |
|-------|--------|-------|
| `CCarDynamics` (physics) | `0x8200316C` | The car the physics substep hook already sees (`r30`). `+0x10` world position (float3, y up), `+0x20` 3x3 orientation (16-byte rows), `+0x50` world velocity m/s, `+0x60` angular velocity, `+0x960` collision interface (vt `0x820080B4`) |
| `CAICar` | `0x82003010` | One per car, the player's too. `+0x818` -> dyn `+0x960` (so dyn = `[+0x818] - 0x960`). `+0x14` is 0 for the human car, 1 for AI. `+0x868` float lap fraction (0.000171 per metre = 5.84 km lap), `+0x86C` int waypoint index (~2 per metre), `+0x880` a copy |
| `CPassingDriver` | `0x8218486C` | The AI's racing/overtaking brain, 816 bytes. `+0x1C` -> CAICar, `+0x4C` -> CMetaAIDriver. Tunables at `+0x2CC`.. (section 3) |
| `CMetaAIDriver` | `0x821848DC` | 416 bytes. `+0x48` -> CPassingDriver, `+0x4C` -> its 1676-byte AI config copy (skills, temperament) |
| `CAIDrivatar` | `0x82002DB4` | 12 of them, `+0x1C` -> CAICar |
| `CHumanDriver` | `0x82002360` | 1, `+0x4` -> the player's CAICar |
| `CCar` | `0x8200DCF4` | Car/model object; `CPlayer +0x98` -> CCar |
| `CPlayer@Forza2` | `0x82006E34` | 12, driver identity (below) |
| `CRaceFeatComponent` | `0x820031FC` | `+0x20` -> `CPassFeat` (`0x82001CD4`), `+0x88` -> the local CPlayer. The game's own "pass" feat tracking: a possible cheaper overtake source |
| `CCrashRecoveryDriver` | `0x821847E0` | 12, the reset-to-track logic |

Logged each second (run 3, `t=` race clock):

```
AI spike: roster #0 player: CAICar 41FD5320 CCarDynamics 40654BF0 CPassingDriver 41FD5CF0 CMetaAIDriver 2E305680 (vt 821848DC) aggression 1.00
AI spike: t=18.1 player #0 (player) pos (-13.0,-7.2,-6.1) 4 km/h odometer 8 m aggression 1.00 blended[0] 3
```

- **Position, speed:** PASS, direct reads from CCarDynamics.
- **Race position:** PASS by sorting `laps completed + CAICar+0x868`. The game's own standings
  object was not found; sorting 12 floats per frame costs nothing.
- **Names:** PARTIAL. `CPlayer` vtable slot 9 returns `*(*(CPlayer+0xA8)+0x10)`, the AIPlayers
  row Id that `sub_8248EA48` feeds to `SELECT SkillModifier,AggroModifier FROM AIPlayers WHERE Id=%u`;
  the gamedb `AIPlayers` table holds FirstName/LastName (and the car is the CCar at `CPlayer+0x98`).
  Still to do: confirm live (the spike's `--fm4_ai_spike_fields=82006E34:A8>10:w:aiplayerid`
  reads it) and match CPlayer to CAICar (via `CPlayer+0x98` CCar, the CCar-to-CAICar link is the
  missing piece). Player list singleton word at `0x82DC3830`.

## 2. Player actions: PASS (off track PARTIAL)

**Contacts** come from the collision sound entry `CCollisionAudio` slot 7, `sub_82937278`
(vtable `0x821561F8`), hooked as `Fm4AiSpikeCollisionAudio` (`fragments-rev1.toml`):
`(this, a, b, matA, matB, r8, v9*, v10*, ...)`, where `a`/`b` are `CCarDynamics+0x960` of the two
cars (`b = 0` for the world: walls, barriers), `r6/r7` the material pair (7/7 car on car) and
`v9.x` the impact intensity (11 to 26 seen). It fires every frame during a scrape, so the spike
merges a contact until 0.5 s of quiet:

```
run1: collision sound a=417C0960(vt 820080B4) b=406B6E20(vt 820080B4) r6=7 r7=7 ... v9=(26.21,...)   <- car on car
run3: t=49.99 contact #0 (player) with world: 27.00 s, peak 16.3, 3060 sounds
```

It runs on a different thread than the main loop (the spike guards the roster with a mutex).
"How hard" = peak `v9.x`; closing speed from the two velocities is a second measure. "Who hit
whom" (the rammer vs the rammed) is not in the call; use relative velocity along the line between
the cars (the one moving into the other).

**Overtakes:** PASS. The spike compares each AI car's along-track offset to the player's, inside
10 m sideways / 30 m along, held 0.5 s:

```
run3: t=32.38 overtake: #4 passed player (21 vs 44 km/h, 4.5 m apart sideways)
```

Weakness seen: it skips when the player is below 3 m/s (missed passes while stuck on a wall). The
feature should instead order cars by race progress (section 1) and report swaps between
neighbours; `CPassFeat` is the game's own version, worth reading in phase 1.

**Off track:** PARTIAL. Wall and barrier hits are seen (contacts with `b = 0`). Grass/gravel is
not: the game has an off-track distance (`HandOfGodReset OffTrackAmountMeters0/1` in the tunable
loader `sub_823EE230`, `AutoSteer DistanceOffTrack`), but the field was not located. CAICar
candidates around `+0xA80` and `+0xE68..+0xF08` differ between the AI and the player, but they look
uninitialised for the human car rather than meaningful. Next step: read where the AutoSteer/HOG
code reads its off-track input, or log the tyre surface type (the surface names are in the
material table). The user's real-hardware run below will tell more.

## 3. AI behaviour: PASS (change sticks; on-track effect not yet measured)

**Where the AI settings come from** (gamedb tables, loaded at race setup `sub_823B8598` into a
1676-byte config on its stack, then copied per driver):

- `AISkills` -> `sub_824577D8`: OfflineTractionAssist `+56`, BrakingMin/Max `+36/+40`,
  CorneringMin/Max `+44/+48`, DistBehindForMaxPerf `+52`, NominalTorqueScale `+68`,
  NominalCheatLevel `+72`, DistBehindForTorqueBoost `+60`, TorqueBoostCheatLevel `+76`,
  FarBehindTorqueBoost `+64`; rubber bands `sub_824575A0`, line choices `sub_82457088`.
- `AITemperaments` -> `sub_82457BE0`: byte `+1628`, floats `+1636..+1672`
  (Passing_AggressionLevel, StartPassAtImpactTime, TrailingDistance, CarClearance,
  TrackEdgeClearance, Scripted/InteractionLine/LowRelVel probabilities).
- `AIPlayers` HiredSkill/Aggro plus SkillModifier/AggroModifier per named driver;
  `MPAIDifficultyMap`, `TrackSpecificAI`, `AIDiff`, `AIRubberbands`.

**Per-driver objects:** factory `sub_82A9DE48` -> CMetaAIDriver ctor `sub_82A9D880` (makes the
CPassingDriver, ctor `sub_82A97300`), CAIDrivatar ctor `sub_82AA5910`. `sub_82A98AD8` copies the
config to `meta+0x4C`, MiscDriver_Pass to `meta+108`, and 40 bytes of temperament to the
CPassingDriver:

| CPassingDriver | Value |
|-|-|
| `+0x2CC` | aggression (0..1) |
| `+0x2D0` | start pass at impact time |
| `+0x2D4` | trailing distance |
| `+0x2D8` / `+0x2DC` | car clearance / track edge clearance |
| `+0x2E8` / `+0x2EC` / `+0x2F0` | scripted / interaction line / low relative velocity probabilities |
| `+0x2F4..+0x32C` | 15 values blended by `sub_82A91C08`: `A[i]*aggr + B[i]*(1-aggr)`, A at `0x82D9B10C` (aggression 1), B at `0x82D9B144` (aggression 0) |

`sub_82A9CC30` (called from the per-frame `sub_82A9DB80`) reads the aggression live and rewrites
`blended[0]` each frame, which is why `blended[0]` drifts per car in the log.

**Live test (run 3):** at t=40 the spike wrote aggression 0 into all 11 AI drivers and called
`sub_82A91C08` on each through `CallGuest`:

```
AI spike: #1 aggression 1.00 -> 0.00; blended 1.5,0.75,1,0.1,3,0.0447,0.4,... -> 5,5,1,0.7,3.3,13.4,0.7,...
```

The new values held until the end of the race (nothing re-reads the config). **PASS for "a
mid-race change takes effect and is not cached at race start"**, for the passing/temperament
side. Not yet measured: whether the cars drive differently (needs a race where the player is
among the AI), and the skill side (braking/cornering scales in the meta config: probably read
live through `meta+0x4C`, untested).

**Quick Race default:** every AI used temperament row 1 (aggression 1.0), so "make a driver
aggressive" has no room upward there; "give way" (lower aggression, bigger car clearance) does.
Career races may use other rows.

**Project Forza Plus 4** (guide/project-forza-plus-internals.md) changes difficulty only through
data: "Harder AI" copies of the mode databases in `gamedb.slt` that differ in the AI driver
skill rows, plus AI upgrades in `GameTunableSettings.ini`. It does nothing at run time, so it
neither helps nor conflicts; a per-driver run-time change stacks on whatever database is loaded.

## 4. Display: projection PARTIAL, emoji via image atlas

**Projection:** the camera objects exist (`CCamBumperHigh 0x82004B7C`, `CCamDriver 0x82004D0C`,
`CCamHood 0x82004E44`; also in the class list `CCamCockpit 0x820581AC`, `CCamFollow 0x82057F4C`,
`CPresentationCamera 0x8214C904`) and the shaders take `g_ViewMatrix` / `g_ProjectionMatrix` /
`ViewProj` / `CameraPos`. A search of the dumped camera objects for an orthonormal 4x4 whose
position is near the player found nothing: the view matrix lives elsewhere (render view object,
or built per frame). Ways to get it in phase 2, cheapest first:

1. The head-motion mod already hooks the camera layer evaluator (`sub_82345D10`) and its output
   transform; reuse that hook for the active camera's world transform, plus the FOV (`CameraFov`,
   `FOVScale` tunables) for the projection.
2. Read the vertex shader constants the game uploads for `g_ViewMatrix` (host side, in the GPU
   command processor) for the main scene pass.

Once known, `src/tonemap_debug.cpp`'s ImGui path draws over the frame; projecting 12 points
per frame is trivial.

**Emoji:** colour emoji glyphs **FAIL**: the prebuilt SDK's ImGui 1.92.5 rasterises with
stb_truetype (no FreeType, so no colour fonts) and is built with 16-bit `ImWchar` (no
`IMGUI_USE_WCHAR32`, so no code points above U+FFFF, where nearly all emoji are). Changing either
means rebuilding the SDK. **Image atlas works** with what is there: `rex::ui::DecodeImageRGBA`
(PNG via stb) plus `ImmediateDrawer::CreateTexture(w, h, filter, repeat, rgba)` from
`ReXApp::immediate_drawer()`, drawn with `ImDrawList::AddImage`. (Assumed: `ImTextureID` is the
`ImmediateTexture*`, as in Xenia's ImGui drawer; check in phase 1.)

That needs a set of emoji images: **a new dependency, your decision**. Options:

| Set | Licence | Note |
|-----|---------|------|
| Twemoji (jdecked/twemoji fork) | graphics CC-BY 4.0 | Flat, readable when small; attribution in THIRD_PARTY_NOTICES |
| Noto Emoji (Google) | Apache 2.0 (images) | Rounder 3D-ish look; PNGs at 32-512 px |
| OpenMoji | CC-BY-SA 4.0 | Outline style; share-alike applies to the images |
| Draw our own ~12 faces | ours | No dependency; a few hours of work, plainer look |

**Decision (2026-12-07): Twemoji** (jdecked/twemoji, graphics CC-BY 4.0), credited in
THIRD_PARTY_NOTICES.md. Not downloaded yet.

Only about 10 to 15 images are needed (angry, smug, scared, thumbs up, waving, crash, etc.), packed
into one small PNG atlas in `assets/` (mods never ship game files; these are not game files).

## Effort per phase

| Phase | What | Estimate | Needs first |
|-------|------|----------|-------------|
| 1 | Corner feed: "😠 Hamilton: you rammed me", "👍 you passed cleanly" from contacts, overtakes (progress ordering), names; ImGui panel with the emoji atlas | 2-3 days | Names live check, emoji set decision, off-track field (or ship without off-track) |
| 2 | Emotes floating over cars (world -> screen, fade, occlusion ignored or by distance) | 2-3 days | Camera matrix + FOV (section 4) |
| 3 | Behaviour: per-driver grudge/respect state -> aggression, car clearance, trailing distance through `+0x2CC..` and `sub_82A91C08`; decay over time; optional skill nudges | 3-5 days | A measured run showing aggression 0 vs 1 changes driving near the player; check what `sub_82A9CC30` overrides each frame |

Phase 3 risks: Quick Race AI is already at maximum aggression (no room up without editing the
blend tables or writing the blended values directly); rubber banding may hide changes; the AI
might "give way" in ways that look broken (braking on straights). Tune by logs.

## Plan (approved 2026-12-07)

1. Turn the spike into a mod module `src/ai_reactions.cpp` (logic in plain classes with unit
   tests: contact merging, overtake by progress, grudge state), cvar `--fm4_ai_reactions`.
2. Phase 1 with a chosen emoji set; real-hardware test of contacts, passes, names.
3. Locate the camera matrix (reuse the head-motion camera hook), then phase 2.
4. Measured aggression test, then phase 3 behind its own cvar.

## Phase 1 status: works on real hardware (2026-12-07)

`--fm4_ai_reactions=true` (off by default; Rev 1). `--fm4_ai_reactions_log=true` adds a line per
car per second.

| Part | Where |
|------|-------|
| Contacts, race order and passes, grudges, the feed (no game or UI code) | `src/ai_reactions_logic.*`, tests in `tests/ai_reactions_test.cpp` |
| Game reads: CAICar constructor hook `Fm4AiCarCreated` (`0x82A9E7C0`, r31), stepped cars, the collision sound hook (renamed `Fm4CollisionAudio`) | `src/ai_reactions.cpp`, `src/game_hooks.cpp`, `fragments-rev1.toml` |
| Overlay: an ImGui dialog that exists only while lines are on screen (a registered dialog makes the UI thread present on its own) | `src/ai_reactions_overlay.cpp`, `src/fm4_app.h` |
| 13 Twemoji 72x72 PNGs, turned into a header by CMake | `assets/twemoji`, `CMakeLists.txt`, `THIRD_PARTY_NOTICES.md` |

How it decides (all in `Director`, `src/ai_reactions_logic.cpp`):

- **Contacts** with the player are merged until 0.5 s of quiet. The car moving more into the other,
  a frame before the contact, is to blame. A hit is medium or hard by closing speed (2 and 5 m/s)
  or by the sound's impact strength (25 and 50), whichever says more.
  Player rams an AI: 😒 light, 😠 medium, 🤬 hard, 😤 "Again?!", 😡 "That's 3 times now!"; each
  medium or hard ram adds a grudge. AI hits the player: 😬/😅 "Oops!", 💥 "Sorry, my bad!".
- **Passes** come from the race order (laps + `CAICar+0x868`), counted once the player sets off
  (3 m/s); a swap must hold 0.75 s within 30 m. Player passes cleanly: 👍/👏; within 5 s of hitting
  that car: 😡 "Dirty pass!" (grudge); holding a grudge: 😤 "I'll get you back.". AI passes the
  player: 👋 "See ya!", or 😏 "Payback!" with a grudge.
- **Wall hits** (impact 30 or more; scraping along a wall is about 16): the nearest AI car within
  60 m laughs 😂, once per 20 s.
- Each car replies at most every 3 s, but hard hits, a third strike and dirty passes only wait
  1 s; the feed keeps 4 lines for 6 s, at the left, 30% down.

Verified (scripted Quick Races, `.local/spike/p1run*`): 12 cars found; contacts, passes and
replies logged (`P2 (#1) unamused "Easy there..."`, `P11 (#9) grimacing "Oops!"`,
`P9 (#10) wave "See ya!"`, `P11 (#2) joy "Ouch!"`); the overlay drew the line with its emoji and
removed itself after 6 s; 11 unit tests pass (compiled against a scratch Catch2 stand-in: the
prebuilt SDK has no Catch2, so `fm4_unit_tests` cannot be configured here).

Real-hardware test (2026-12-07): every reaction kind fired as intended. It showed a dirty pass
lost to the 3 s cooldown and short taps graded by a closing speed already gone (the cars had
parted); fixed with priority replies, impact grading and blame from the frame before.

Fixed on the way: the first overlay kept a font added in `OnCreateDialogs`, which the ImGui
drawer's own font setup later freed (crash in `ImFontCalcTextSizeEx`); the feed now uses ImGui's
font. Grid contacts before the start no longer count.

Known gaps and follow-ups:
- ~~Drivers are labelled by race position, not name~~: done 2026-12-08, see "Driver names".
- ~~ImGui's built-in font is small and pixelated at 720p~~: done 2026-12-08. The feed now uses
  the game's own fonts from the disc's `Media/UI/Fonts.zip`, the way the host UI does: the
  name in Swiss 721 Bold Condensed, the words in Swiss 721 Medium. If they cannot be read it
  falls back to ImGui's font and logs why. The testing markers still use ImGui's font.
  Confirmed on real hardware (2026-12-08).
- No off-track (grass/gravel) reactions; the off-track field is still not found.
- Rewinds and post-race laps are not special-cased.

## Phase 2 status: emotes over the cars, works on real hardware (2026-12-07)

Each reply's emoji also shows in a white bubble over the AI car that said it, for 3.5 s (pops in,
fades out). The corner feed stays, with the words. `--fm4_ai_reactions_overhead=false` turns the
bubbles off; `--fm4_ai_reactions_markers=true` (testing) tags every AI car on screen with its
race position and logs the camera and each car's screen position once a second.

**The camera.** The game keeps its camera as a row-vector (Direct3D) view matrix followed by the
vertical field of view in degrees, the aspect ratio, and the near and far planes:

```
+0x00  view matrix, 16 floats (columns: right, up, ahead; last row the translation)
+0x40  field of view (y, degrees)   50.5 grid, 62 start, 54-56.3 chase (it widens with speed)
+0x44  aspect                       1.778
+0x48  near                         0.3
+0x4C  far                          7500
```

Found with `--fm4_ai_spike_camera_at=<s>` (a whole-memory search for a matrix whose eye is near
the player, rechecked 3 times; the copies the renderer makes have no field of view after them).
There are several such structs (grid, start, chase), at addresses that change between runs
(`0x400DDF20` most often), and old ones stay in memory unchanged after the game moves on. So the
mod searches 0x40000000-0x50000000 (all of them were there; the rest of memory only if that has
none) for the signature, 16 MB per frame (about 3 ms), keeps the candidates whose eye is within
80 m of the player, and uses the nearest one whose view **changes**; one that stays still for
0.4 s while the player drives is dropped as a leftover. No pointer path to it was found (the
pointer scan showed only heap pointers), so there is no fixed address to read.

Projection (`Project`, `PlaceOverCar` in `src/ai_reactions_logic.cpp`): view space = [world 1] *
view, x right, y up, z ahead; screen x = (x / (z tan(fov/2) aspect) + 1) / 2, screen y =
(1 - y / (z tan(fov/2))) / 2. No mirroring: a test drew both and the unmirrored markers sat on
the cars. The bubble goes 1.7 m above the car's position, 1.2 m across, clamped to 5-12% of the
screen height, and only between 2.5 and 160 m ahead.

Verified (`.local/spike/p2m3`, `p2b3`): markers on every visible car; the start's two "See ya!"
waves drawn over the red and silver cars that passed, following them over the next frames; the
camera handed from the start camera to the chase camera 0.4 s after the player set off. 17 unit
tests pass (camera parsing, projection, placement, the bubbles).

Real-hardware test (2026-12-07): the bubbles and the test markers lined up with the cars.

Known gaps: a bubble can show over a car hidden behind a wall (no depth test); it is also drawn
with the cockpit and bumper views but those were not tested; replays and photo mode are not
handled (the camera is then far from the player, so the bubbles simply stop).

## Phase 3: measured aggression test (2026-12-07)

`--fm4_ai_spike_measure=60` measures the AI's driving for 60 s from the moment the player sets
off. Scripted Quick Races (full throttle, the player last on the grid). Every AI car was set to
aggression 0 before the start, or left at the Quick Race default of 1. The value held to the end
of every run.

| Run | AI-AI contacts | AI-AI passes | Side by side (car-s) | Closest when side by side | Following gap | Under 12 m behind |
|-----|---:|---:|---:|---:|---:|---:|
| 0 (try0) | 2 | 26 | 25.0 | 2.62 m | 22.3 m | 19% |
| 0 (1) | 2 | 22 | 21.5 | 2.73 m | 22.3 m | 14% |
| 0 (2) | 2 | 27 | 41.7 | 2.67 m | 25.0 m | 10% |
| 0 (3) | 2 | 19 | 29.1 | 2.82 m | 21.4 m | 17% |
| 1 (1) | 2 | 16 | 33.7 | 2.28 m | 25.9 m | 12% |
| 1 (2) | 2 | 29 | 36.7 | 2.43 m | 21.1 m | 22% |
| 1 (3) | 5 | 30 | 33.1 | 1.94 m | 24.2 m | 13% |

The only clear difference: at aggression 0 the AI leaves about **0.5 m more room** side by side
(2.62-2.82 m against 1.94-2.43 m, no overlap), and the one run with more AI-AI contacts was at
aggression 1. Passes, following gaps and pace (about 2400 m per car in 60 s either way) differ
no more than run to run. So the setting works but is **subtle**: on its own it would not read as
"this driver is out to get me".

**Stronger settings (2026-12-08).** The Quick Race car clearance (`CPassingDriver+0x2D8`) is
already 0.1 m for every AI (0.45 on one passing driver, probably the player's), so it can only go
up. Pokes are rewritten every frame by the spike; the game never wrote the field back.

| Run | AI-AI contacts | AI-AI passes | Side by side (car-s) | Closest when side by side | Following gap | Under 12 m behind |
|-----|---:|---:|---:|---:|---:|---:|
| clearance 0.1 (default, poked) | 3 | 29 | 29.6 | 2.48 m | 22.6 m | 14% |
| clearance 3 (1) | 2 | 26 | 56.3 | 2.76 m | 22.2 m | 16% |
| clearance 3 (2) | 1 | 27 | 23.6 | 2.79 m | 22.4 m | 17% |
| aggression 2 (1) | 0 | 22 | 9.0 | 2.88 m | 24.4 m | 12% |
| aggression 2 (2) | 3 | 21 | 48.9 | 2.25 m | 22.3 m | 15% |
| give way: aggression 0, clearance 3 (1) | 0 | 38 | 25.9 | 2.98 m | 20.8 m | 15% |
| give way: aggression 0, clearance 3 (2) | 1 | 20 | 13.5 | 2.39 m | 22.5 m | 18% |

Aggression 2 extrapolates the blend into nonsense (negative values such as -70 and -13.3 in the
15 blended passing values) without driving any differently. Clearance 3 m gives about the same
extra room as aggression 0 (2.76-2.79 m) and slightly fewer contacts, but give way (both) is no
clearer than either alone. **None of the passing/temperament levers makes a change bigger than
the noise between runs**, beyond about half a metre more room side by side. Pace never changed
(about 2400 m per car per minute in every run): these values only shape passing, not speed.

So a grudge cannot be shown through the passing settings in a way a player would notice. The
untested levers that would show are on the skill side (the meta config at `meta+0x4C`: braking
and cornering scales, torque cheat and boost levels), which change pace: an aggrieved driver that
visibly chases the player down, or a respectful one that backs off.

**Pace (2026-12-08).** Each driver's skill is in its own copy of the race config
(`CMetaAIDriver+0x4C` points to 1676 bytes; `sub_824577D8` writes the `AISkills` row from
+280, so BrakingMin is at +316 ... TorqueBoostCheatLevel at +356). Quick Race values differ per
driver: braking and cornering 0.79-1.0, DistBehindForMaxPerf 1-15, NominalTorqueScale 1, the
cheat and boost levels 0. `--fm4_ai_spike_skill=<offset>=<value>|*<factor>,...` changes them in
every AI (offsets into the +280 block); the game never wrote them back.

AI distance per car in the 60 s window (default runs: 2376-2431 m, mean about 2410):

| Change | When | AI driven mean | Second half (after the change) |
|--------|------|---:|---:|
| none | | 2410 m | 1387 m |
| braking and cornering x0.8 | before the start | 2307, 2287 m (-5%) | |
| torque scale 1.3 | before the start | 2464, 2482 m (+2.5%) | |
| torque scale 1.6 | 32 s in | 2443 m | 1400 m (no change) |
| braking and cornering x0.7 | 32 s in | 2334 m | 1311 m (-5.5%) |
| braking and cornering x1.15 | 32 s in | 2445 m | 1401 m (no change) |

So **pace is the lever that shows**, with one limit that shapes phase 3: braking and cornering
are read live but only **slow** a car (above about 1 the AI is already at the grip limit);
torque speeds a car up but is read only at the start. Mid-race a grudge can make a driver back
off, not chase harder. The cheat and torque boost fields, changed 30 s in (second half against 1387 m by default):

| Change | Second half |
|--------|---:|
| NominalCheatLevel 1 | 1379 m |
| NominalCheatLevel 3 | 1369 m |
| TorqueBoostCheatLevel 1, DistBehindForTorqueBoost 0, FarBehindTorqueBoost 2, DistBehindForMaxPerf 0 | 1381 m |

No change. But the boost is the game's catch-up for cars behind (most likely behind the
player), and in these runs every AI car was far **ahead** of the scripted player, who hit a wall
early, so the boost may never have had a reason to apply. Whether it works for an AI car behind
the player is still open; it needs a race where the player leads some of the AI.

Limits of this test: the scripted player hit a wall early (about 700 m driven against 2400 m), so
the player was not among the AI and AI-player behaviour was not measured; and Quick Race AI is
already at aggression 1, the top of the blend.

## Phase 3 status: behaviour built, works on real hardware (2026-12-08)

`--fm4_ai_reactions_behaviour=true` (off by default; needs `--fm4_ai_reactions=true`). A reply
now also sets the replying driver's mood for a while (`Moods` in `src/ai_reactions_logic.cpp`):

| Reply | Mood | For | Changes |
|-------|------|-----|---------|
| The AI hit you hard ("Sorry, my bad!") | sorry | 8 s | braking and cornering x0.85, aggression 0, car clearance 3 m |
| The AI touched you ("Oops!") | sorry | 4 s | the same |
| You passed it cleanly | giving room | 5 s | aggression 0, car clearance 3 m |
| A dirty pass, or a ram with a grudge of 2 or more | fired up | 20 s | aggression 1, the game's catch-up boost on (TorqueBoostCheatLevel 1, no distance needed, x2 far behind) |
| It passed you holding a grudge ("Payback!") | back to normal | | |

A calmer mood does not cut a fired-up one short. Each change is written into that driver only,
and its own values go back when the mood ends and when the race ends.

How it reaches the drivers: a new hook `Fm4AiDriverConfigured` (`0x82A98B88`, r31 = the
CMetaAIDriver, after `sub_82A98AD8` copied its config) collects the drivers. At set-off each
is matched to its car through CPassingDriver (`meta+0x48`, its `+0x1C` is the CAICar) and its
settings are saved. Aggression is re-blended by calling `sub_82A91C08`, as the spike did.

Verified (`.local/spike/p3-sorry`, `p3-room`, `p3-fired`, with
`--fm4_ai_reactions_behaviour_test=sorry|room|fired`, which puts every AI driver in that mood 5 s
after set-off): 11 of 11 drivers found; read back after each change, e.g. "braking max 0.842
(was 0.990), aggression 0.00, clearance 3.00"; the game's values back after 8 s and 5 s. 21 unit
tests pass. In plain scripted races the player falls behind before touching anyone, so moods
from real replies were not seen here.

Real-hardware test (2026-12-08): the tester reported that it all seemed to work (no log was
sent back, so how strong each mood looked is not measured).

What is known to show and what is not: "sorry" costs about 5% pace and leaves more room, so the
car visibly drops back; "giving room" is subtle (about half a metre more side by side);
**"fired up" may do nothing**: the boost had no effect with the AI ahead of the player, and
nobody has tested it with a fired-up car behind the player.

## Driver names (2026-12-08)

The feed now shows the AI driver's name (for example "T. Dyshlova") in place of the race
position, and the log line adds it: `P9 (#8 T. Dyshlova) wave "See ya!"`. Before a name is
found the feed falls back to "P9".

Where the names are:

- Every driver, the player included, is a CPlayer (vtable 0x82006E34). Its +0x80 is a string
  value (vtable 0x8200267C) with the UTF-16BE text at +4 and the length + 1 at +8, for example
  "(AI) M. Collins". The player's +0x80 is 0. +0xA8 is a row whose +0x10 is the AIPlayers id.
- CPlayer +0x98 is a CCar. CCar +0x2D8C points back to the CPlayer, and CCar +0x2DB0 holds the
  car's position, the same as CCarDynamics +0x10.
- Nothing searched links a CPlayer or CCar to its CAICar, CCarDynamics, CPassingDriver,
  CMetaAIDriver or drivatar (whole-memory pointer search included). So the mod matches them by
  position (within 0.5 m).

How the mod finds them: once per race, from the time the cars appear, it searches guest memory
16 MB per frame for the CPlayer vtable. It keeps an object only if its CCar points back to it
and has a name value. Each one is matched to the car at that position. The search takes under
a second on the grid. In a test race all 11 AI cars were named before the start
(`AI reactions: names found for 11 of 11 AI cars`).

The spike's `LogDriverNames` and `LogCarNames` (run with `fm4_ai_spike_log`) log what this was
found from.

## Varied words and fewer lines on screen (2026-12-08)

Each kind of reply has 4 to 6 ways of saying it (`kSorry`, `kSeeYa`, ... in
`src/ai_reactions_logic.cpp`). One is picked at random, never the same one twice in a row. The
emoji and the meaning stay the same.

Not every reply is shown now (`ShowGate`). Every reply still counts: it is logged and still
sets moods. For 8 s after a reply is shown (`fm4_ai_reactions_quiet_seconds`), the next one is
shown with a 35% chance (`fm4_ai_reactions_repeat_chance`). With two shown in that time the
chance is 35% squared (about 12%), and so on. The replies that matter most are always shown:
the AI hitting you hard, a hard ram, a third strike and a dirty pass. A hidden reply's log line
ends `(not shown, chance 0.35)`. A test race showed "Later!", then hid "Coming through!" 0.8 s
later. 24 unit tests pass.

## Spike cvars (diagnostics only)

| Cvar | Default | Use |
|------|---------|-----|
| `fm4_ai_spike_log` | false | Master switch: roster, per-second car lines, events |
| `fm4_ai_spike_events` | true | Contacts and overtakes |
| `fm4_ai_spike_raw_collisions` | false | Every collision sound call (very chatty) |
| `fm4_ai_spike_period` | 1.0 | Seconds between car lines |
| `fm4_ai_spike_dump` | "" | File for raw object dumps (`AISP` records) |
| `fm4_ai_spike_fields` | "" | Extra fields to log, `<car\|vtable>:<off>[><off>]:<f\|f3\|w\|h\|b>:<label>,...` |
| `fm4_ai_spike_poke` | "" | Writes `<vtable>:<off>=<float>\|<n>i` after `fm4_ai_spike_poke_after` s |
| `fm4_ai_spike_aggression` | -1 | If >= 0, sets every AI's aggression and re-blends after `poke_after` s |
| `fm4_ai_spike_skill` | "" | `<offset>=<value>\|*<factor>,...` into every AI's skill config (AISkills block, config+280) after `poke_after` s; logs the fields then and at the measurement's end |
| `fm4_ai_spike_measure` | 0 | If > 0, measures the AI's driving for that many seconds from set-off and logs a `MEASURE` summary |
| `fm4_ai_spike_camera_at` | 0 | If > 0, searches memory for the camera that many seconds into a race and logs what fits |

## R1: speeding up a driver (2026-12-08): PASS with torque, called directly

**How the skill config reaches the car.** `sub_82A94F78(meta, 0)` applies the meta driver's
config. The game calls it only at set-up: from the CMetaAIDriver constructor, the config copy
`sub_82A98AD8`, and a few set-up paths. It is not per-frame code, which is why changing the
config mid-race did nothing.

- **Gates:** it runs only if config+0 is not -1 and the byte at config+361 is set. In Quick
  Race, +0 is 2 and +361 is 1.
- **Traction assist:** `sub_82AA05E8(meta+64, OfflineTractionAssist)`.
- **The catch-up boost:**
  - It runs only if DistBehindForTorqueBoost (config+340) is above a constant, apparently 0.
  - Behind its target, a car gets a torque factor of FarBehindTorqueBoost (+344) when far back,
    or a blend between that and 1 when closer.
  - The target comes from `sub_82A90EB0`: the leading car of type 0 or 2 in the same group,
    in practice the player.
  - **Setting DistBehindForTorqueBoost to 0 turns the boost off.** The mod's fired-up mood did
    exactly that.
- **Torque:** `sub_82A91A70(meta, f1 = factor)` sets the car's torque to NominalTorqueScale
  (+348) × factor. It skips the call when the result equals meta+208, the last value set, and
  writes through `car[2072]` (vtable +84).
- **Cheat level:** `sub_82AA0C50(drivatar = meta+80, level)`. The level is an integer, loaded
  with `lwz` from NominalCheatLevel (+352) or TorqueBoostCheatLevel (+356). The earlier tests
  wrote floats there.
  - It sets drivatar+696 = level and +700 = 0.1 × level.
  - It sets +132 = 1 + 0.025 × level and +140 = 1 + 0.05 × level.
  - +132 and +140 are the cornering and braking skill: a driver read +132 = 0.9475, its
    CorneringMin. So a cheat level only raises skill above 1, which does nothing (the AI is at
    the grip limit).
  - The game also resets them later.

**Measured.** 60 s scripted Quick Races, with the change 32–38 s after set-off. Each car's pace
after the change is divided by its pace before. The spike gained `i<offset>=` and `b<offset>=`
writes, `--fm4_ai_spike_reapply` (calls `sub_82A94F78(meta, 0)` again),
`--fm4_ai_spike_torque_call=<factor>` (calls `sub_82A91A70`) and
`--fm4_ai_spike_only=odd|even` (a control group in the same race). The slow name search is
now behind `--fm4_ai_spike_names`, because it held up the pre-race scene.

| Change (odd cars / even cars) | Changed against control | Effect |
|---|---:|---:|
| Torque 2.0, re-applied: odd / even | +8.7% / -0.1% | **+4.3%** (odd cars' own gain +4.4%) |
| Torque 1.3, re-applied: odd / even | +6.4% / -2.9% | **+1.8%** (odd cars' own gain +4.7%) |
| Cheat level 1, 3, 6, config only (never applied) | no change | none |
| Cheat level 3, re-applied (level took, multipliers 1.075 and 1.15) | no change | none |
| Cheat level 10 with torque 1.5, re-applied | ratio 1.32 against 1.29–1.31 | small, with the level reset later |
| Torque 1.3, config only | 2387 m against 2410 m | none |

The odd cars gain about 4.5% on their own between the halves, the same in both pairs. That is
grid order, which is why each change was run on both halves.

**What works:** call `sub_82A91A70(meta, factor)`. Torque 2.0 gives about +4% pace on this
track, a power-limited gain (corners stay at the grip limit), so it shows most on straights and
out of slow corners. To speed a driver up for a while, call it with the factor and later call it
again with the factor it had (meta+208 / NominalTorqueScale).

## R3: steering the line (2026-12-08): FAIL for this lever

**The line follower.**
- `CMetaAIDriver+0x3C` is the car's `CAIDrivatar`. Its `+68` is the line follower, the same
  object as `meta+0x50`. Its `+788` points back at its `CAICar`.
- `sub_82AA1350` updates it every frame, steering along line `+760` while the byte `+756` is
  set, and along the racing line otherwise.
- `sub_82AA06D0(meta, on, force)` sets those two fields. On sets the line to the car's index
  mod 8.
- The passing states (`sub_82A95F10`, `sub_82A96188`, `sub_82A963F0`, `sub_82A969C0`) call it
  with on = 0 or 1. Nothing else chooses a line.
- The follower's `+132`/`+140` are the cornering and braking skill from R1.

**The line table.** It is a fixed object at `0x82E11670`; `sub_82AA66E8` maps a point index to
a record.
- Every line shares the racing line's first 162 points (record 8).
- Each line 0–7 then has its own run (records 11–18: 95, 89, 83, 77, 71, 64, 58, 52 points).
- A second run follows (records 19–26: 30, 36, 47, 48, 54, 61, 67, 30 points).
- The racing line continues in records 9–10.
- These runs are staggered merges: the **start-grid lines**, one per grid column, that join the
  racing line. They are not lanes across the track.

**Measured.** Probe `--fm4_ai_spike_lane=<n>` forced odd cars onto line n from 35 s to 45 s,
writing the follower every frame. Even cars were the control. Scripted Quick Race, Bernese Alps.

| Line | Odd cars' mean move across | Even cars' | Odd cars' speed while forced / after |
|---|---:|---:|---|
| 0 | 13.8 m (8–18 m right) | 2.1 m | 27–81 / 8–42 km/h (controls 126–166) |
| 3 | 7.9 m | 5.7 m | 56–93 / 15–62 km/h |
| 7 | 8.2 m | 4.6 m | 18–73 / 2–29 km/h |

The write steers the car at once, toward its grid line, which is off the road mid-lap. The cars
left the road and nearly stopped.

**Result.**
- A per-car line index exists and acts at once, but the only other lines are the grid lines.
  There is no left or right lane to put a car on, so blocking and letting by cannot use it.
- How the AI moves across to pass or avoid is still unknown. It must offset its target around
  the racing line: the car clearance and track edge clearance at `CPassingDriver+0x2D8`/`+0x2DC`
  are the lead.
- The probe stays in `src/ai_spike.cpp`, off by default: `fm4_ai_spike_lane`, `_lane_at`,
  `_lane_seconds`.
- Per-period dumps of each car's dynamics (kind 3), passing driver (4), meta driver (5) and
  follower (6) go to `--fm4_ai_spike_dump`.

## R3b: offsetting the steering target (2026-12-08): PASS

**Where the AI steers.**
- The clearances at `CPassingDriver+0x2D8`/`+0x2DC` only feed its speed: `sub_82A91C08` blends
  them into 15 values and `sub_82A976D8` (the follow state) turns them into a target speed.
  They do not move the car across.
- The follower's steering is `sub_822F8498`. It asks its line for the point ahead (line vtable
  `+4`), copies it to the stack at `r1+144`, and steers at it through `sub_822ECDB8`; steer =
  clamp(`+740` × the result).
- Byte `+688` switches it to an override target (point `+640`, direction `+624`). Only the
  passing code sets it (`sub_82A95AD0`, from `CPassingDriver+0x8B0`). Writing a point ahead on
  the racing line there every frame made the cars crawl (0–10 km/h while held), so that path
  is not a plain "steer here".

**The lever.** A mid-function hook at `0x822F8660` (`Fm4AiSteerTarget`, r1/r3/r31), after the
line's point is copied and before the steering loads it. It adds N metres to the left of the
car's direction of travel for the chosen followers. Probe: `--fm4_ai_spike_offset=<m>` with
`fm4_ai_spike_only`, `_lane_at`, `_lane_seconds`. It also logs `LATERAL` every 0.2 s: each AI
car's distance from its own line's target, sideways.

**Measured.** Odd cars shifted from 35 s to 45 s; even cars are the control. Scripted Quick Race,
Bernese Alps, full throttle. "Change" is the car's sideways distance from its own line, during
minus before.

| Offset | Odd cars' change | Even cars' | Odd cars' speed held / controls |
|---:|---:|---:|---|
| +4 m | +4.49 m (+2.2 to +6.0) | +0.01 m | 107–153 / 110–139 km/h |
| −4 m | −4.61 m (−2.8 to −5.8) | −0.20 m | 87–132 / 117–155 km/h |

- The cars hold the offset, at racing speed, and return to the line when released.
- ±3 m runs measured against the field's spread instead of each car's own line were too noisy
  to read (that measure, `r3_lane.py`, swings ±5 m on its own).

**Result.** A per-car lateral offset around the racing line works. E6 (moving across to block,
moving to the outside to let the player by) can build on it.
- Not yet checked: larger offsets, the track edge (the offset is not clamped to the road), and
  how it fights the AI's own avoidance when the player is alongside.
- The hook is Rev 1 only (`config/rexglue/analysis/fragments-rev1.toml`).

## E6: blocking and letting by, checked in scripted races (2026-12-09)

Built on R3b (`src/ai_steering.cpp`, wired in `src/ai_reactions.cpp`). Scripted Quick Race, Bernese
Alps, 150 s each, reactions on. `fm4_ai_steering_test` forces every chased AI car to block or
move aside.

| Race | Moves | Cancels | Furthest (mean / max) | Speed while offset | Wall and car contacts |
|---|---:|---:|---|---|---:|
| Steering off | - | - | - | - | 7 |
| Natural moods | 40 blocks | 0 | 1.43 / 2.60 m | 132 km/h, 0 of 194 under 60 | 6 |
| Forced block | 40 blocks | 0 | 1.56 / 2.70 m | 123 km/h, 3 of 265 under 60 | 4 |
| Forced aside | 70 aside | 2 (slow, both at the start) | 2.24 / 2.50 m | 115 km/h, 8 of 279 under 60 | 3 |

- All 11 AI drivers' followers were found, and the hook moved 21,000–33,000 targets per race.
- Moving across added no wall or car contacts.
- Blocks stay under the 3 m limit because the offset shrinks in corners and holds once the chaser
  is alongside.
- Not checked yet: blocking and moving aside against a human player.

## Career meta spikes (2026-12-11)

Step 1 of the career meta plan: can a mod see and change the career's field, grid, payout,
player car and pad input? Diagnostics only, all off by default (`src/ai_career_spike.cpp`, three
Rev 1 hooks in `config/rexglue/analysis/fragments-rev1.toml`). Tested on a **copy** of the
player's profile in `.local/state-test` (the real save was only read), muted, in career event
LOTUS Club Showcase (Events.Id 72), race Iberian Short Circuit Reverse, Lotus Elise '05 A598.

| # | Question | Result |
|---|----------|--------|
| S1 | Which AI drivers a career race draws, and do they recur | **PASS**: one SQL query per rank, deterministic; the same 7 drivers in every run |
| S2 | Can a mod reorder the start grid before the cars are placed | **PASS**: reversing the slot bytes put the player 3rd instead of 6th, on the STARTING GRID screen and on track |
| S3 | Where the race payout is added, can a mod add to it | **PASS**: one add per finished race, right before it is saved |
| S4 | Player car PI and class at race start; upgrade purchases | **PASS** from the game's own SQL text (no new hook) |
| S5 | Can an overlay take the D-pad on the pre-race screen without the menu moving | **PASS** on PC and Deck |

### Spike cvars

| Cvar | Default | Use |
|------|---------|-----|
| `fm4_ai_spike_sql_log` | false | Log every SQL statement the game prepares (first 3 of each text, then every 500th) |
| `fm4_ai_spike_grid_log` | false | Log each start grid as the game ordered it |
| `fm4_ai_spike_grid_reverse` | false | Reverse that grid (S2 test) |
| `fm4_ai_spike_credits_bonus` | 0 | Add this many CR to every race's winnings (S3 test, **test profiles only**) |
| `fm4_ai_spike_pad_grab` | false | In menus the D-pad moves a test panel and the game never sees it (S5) |
| `fm4_ai_spike_autopilot` | false | Test driver: follows the AI car ahead on the grid at `fm4_ai_spike_autopilot_pace` (0.75) of its speed, so a scripted test can finish a race. Needs `fm4_car_radar` |

### S1: the field draw

Hook `Fm4SqlParse` at **0x82C25478** (sqlite3RunParser, found from the "unrecognized token"
string at 0x821C2CB0), r4 = the SQL text. gamedb.slt is plain SQLite. At career race load:

1. `SELECT Data_Car.Id AS Ordinal, BucketId, ClassID, PerformanceIndex, CountryID, ColorSequence
   FROM EventParticipants INNER JOIN Data_Car ... WHERE EventID=72 ... ORDER BY Priority`: the cars.
2. `SELECT AIPlayers.Id, Name, Rank FROM AIPlayers INNER JOIN List_Country ... WHERE RegionID=2
   AND Rank=<n>`, once for each n = 1..7: the drivers. Then `UPDATE AIPlayers SET isUsed = 1 WHERE
   Id=13..19`, `SELECT SkillModifier, AggroModifier ...`, `SELECT AISkillEasy, AITemperamentEasy
   FROM Events WHERE Id = 72` (the difficulty setting picks the column), `SELECT * FROM
   StartGridPositions WHERE id=177 ORDER BY StartIndex`.
- gamedb has 48 AIPlayers, exactly one per (RegionID 1-3, Rank 1-16), and events have 7-11
  opponents, so **the field is ranks 1..N of the event's region: the same drivers recur in every
  event of that region.** Every run here drew M.Rossi, P.Muller, J.Evans, M.Weber, G.Esposito,
  S.Johansson and J.Russo, in two different races of the event.
- The event id is in the queries (72); its races are Races 2930-2933.
- Payout data: `Events.CashPrize`, `EventBonuses`, `SELECT Length, WinningsScalar FROM Tracks`,
  and the config values RaceWinnings / CreditsPerMile / MaxBaseCreditsPerRace (loader
  sub_823EE230). First place here paid 5,600 CR, the event 21,900 CR in all.
- The profile already keeps AI standings: `Profile0_Career_AIHistory` has TotalWinnings,
  NumVictories, NumPodiums and NumRaces for each AI driver. Also Profile0_Career_EventResults
  and RaceResults.
- A season roster can be made by rewriting the Rank or RegionID in that query text before it is
  parsed (the hook has the text), with no new hook.

### S2: the start grid

CGridOrderingComponent (vtable 0x82003094), slot 2 = **sub_824903B0**: builds 12-byte entries
{car object, sort key, race settings}, sorts them (sub_82484868), moves the human to index
settings+0x222, and writes each car's slot as a byte at **object+0x30C8** (team at +0x30C9;
stores at 0x82490820, or 0x824907F0 with team interleave). Hook `Fm4GridSlotsAssigned` at
**0x82490828**, just after the stores: r31 = first entry, r30 = end.
- Career race: ordering type (settings+0x21D) 6, keys 1..7 for the AI in rank order and 0 for the
  player, human index (settings+0x222) 5: the player starts 6th of 8.
- Reversing the bytes there (slot = n-1-slot) gave the reversed grid on the STARTING GRID screen
  (J.Russo 1st ... M.Rossi 8th, the player 3rd) and on track. A restart orders it again and the
  hook runs again.
- The float at object+0x3278 read 0.5 for every car: it is not the PI here.
- The per-car start-grid line (R3) is not needed for this; any order can be written.

### S3: race payout

A finished race is booked by **sub_8249CE20**: it reads the winnings from the results object
(+0x54) into r11 at 0x8249CE5C, adds the credits (get sub_823E5700) and sets them with
sub_82405FC0 (which caps at 999,999,999). Hook `Fm4RacePayout` at **0x8249CE60** changes r11.
Measured with a 1,000 CR bonus: `race winnings 1474 CR, paying 2474 CR`. The race winnings
screen lists the game's own amounts, so a bonus needs its own line in our panel.
- Other credit adds use sub_824145F8 (r3 = the credits object, r4 = the amount; 4 callers). The
  level-up reward comes from sub_824A3C68: with a hook there, 25,000 CR was paid as 26,000, and
  the career screen showed exactly the expected total (260,742 + 1,484 + 26,000 = 288,226).
- sub_82697788, the profile's own add, is **not** called for a race payout.

### S4: player car PI, class and upgrades

The garage table holds them and the game writes them as SQL text the S1 hook already sees:
- Current car: `SELECT * FROM Profile0_Career_Garage WHERE Id=10` (Id = garage slot; also
  `Profile0_LastUsedGarageId`).
- After an upgrade: `UPDATE Profile0_Career_Garage SET ClassID = 5, PerformanceIndex =
  0.527683079243, SpeedRating = ...` and one `INSERT INTO Profile0_Career_PurchasedParts
  (GarageId, PartEnum, PartId, ManufacturerId, PricePaid) VALUES (10, 19, 85003, -1, 0)` per part
  (11 parts for the auto-upgrade seen here, PricePaid 0 for it).
- PI is stored as a fraction. The shown number interpolates in `CarClasses` (Id,
  MaxPerformanceIndex, MaxDisplayPerformanceIndex): class 5 (A) runs 0.4177 = 500 to 0.53 = 600, so
  0.527683 shows as **598**, which matches the screen.
- So a mod can count upgrade purchases (and what they cost) from the PurchasedParts inserts, and
  read PI/class at race start from the garage row; no hook on the upgrade confirm scene is needed.

### S5: taking the D-pad on the pre-race screen

`NotePadRead` runs in the three XInputGetState hooks (Fm4PadReadA/B/C): while
`fm4_ai_spike_pad_grab` is on and the game is in menus it reads the D-pad edges, moves a test
"rival picker" (target 1-8, LEFT/RIGHT) drawn by the AI reactions overlay, and clears the D-pad
bits before the game sees them.
- PC, pre-race menu: DOWN, DOWN, RIGHT were logged as taken and the menu did not move; with the
  grab off one DOWN moved START RACE to STARTING GRID. The panel showed target 8 of 8.
- Caveat: the left stick still moves the menu (only the D-pad is taken), and a grabbed press no
  longer wakes the faded menu.
- Steam Deck, career menu: the same. Five D-pad presses went to the panel and the menu cursor
  stayed on CARS; with the grab off it moved again. (Scripted presses, not the physical D-pad.)

### Test driver

`src/ai_autopilot.cpp` (spike only) records the path of the AI car nearest ahead on the grid
every 2 m with its speed, steers to a point 8-40 m ahead on it and holds a share of the AI's speed,
braking for slower points up to 160 m ahead. It writes the left stick and triggers in the pad
hooks. The test car never went over about 74 km/h (why was not looked into), so it finishes
last, but it finishes: 3 laps of Positano in 6 minutes.

## Career season in the game (2026-12-11)

Found while building it (`src/ai_career.cpp`), on the copied test profile, muted:

- **Scenes:** the race menu constructors' hooks give the scene; its vtable (Rev 1, seen at run time)
  is **0x82043F3C** CPreRace and **0x82044444** CPostRace, in place by the next tick.
- **Grid entries** at `Fm4GridSlotsAssigned` are not the CPlayers the name search finds later: their
  name is still empty there, and +0xA8 is a float (105.0), not a pointer to the AIPlayers row.
  The sort key is the draw's order, so key n = the n-th `UPDATE AIPlayers SET isUsed = 1` id, 0 = the
  player. Checked on the STARTING GRID screen: all 8 names as written.
- **Laps and first prize** come from a table made from gamedb (`ai_career_data.inc`): laps x track
  length x WinningsScalar x 0.9387, to 50 CR (4,900 CR for race 2930, as the game shows).
- **Order of a race:** SQL, grid hook (+2 s), cars (+1 s), pre-race menu (+7 s), set off, the last
  lap's end, the post-race menu, and the payout when CONTINUE is pressed. RESTART runs the grid hook
  again without a payout.
- Captures through `Save-RaceCapture` have no overlay; use `tools/capture-window.ps1` with the
  window restored.

### World Tour races (2026-12-11)

- Every career race starts with `SELECT TargetClass,PittingProfileId,NumberOfDrivers,CareerTypeId FROM
  Events WHERE Id=`. Event List then reads its race by id (`SELECT TrackId,NumLaps,TimeOfDayIndex FROM
  Races WHERE Id=`), World Tour by track (`SELECT Id,NumLaps FROM Races WHERE TrackId= AND EventId=`).
- World Tour shortens races and can run them in heats. Race settings +0x4 = track, **+0x244 = the laps
  really run** (2 where the table says 7). Each heat has its own grid, results and payout; heat 2 reuses
  the draw (no new `isUsed` updates). Season: one heat = one race.
- First prize from the table, scaled by laps: 5,100 for a heat the game pays 4,500 for.
- Track Day and 1-on-1 events (CareerTypeId 11, 41, 15, 16) are not position races: left out.

### Reactions after the race (2026-12-11)

- The player's log of an older build: a World Tour race whose laps were not known never "finished" for
  the mod. The post-race menu came up and reactions went on for 14 s, until the next grid. A finish by
  the post-race menu needed a season plan (`WantsFinish`); now CPostRace ends any race, and no race
  starts while it is up (the cars still roll behind it).
- Scripted input takes the triggers with a value: `RT=1`. One unknown control drops the whole file.

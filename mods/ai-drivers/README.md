# AI drivers mod

Everything the AI drivers do because of the player, as one mod: one switch on the launcher's MODS page
(**AI DRIVERS**, game option `--fm4_ai_reactions`), with its parts as settings on that mod's page.

- **Reactions:** AI drivers answer rams, passes and near misses with a line and an emoji, in the
  feed and in a speech bubble over the car (driver's name, words, trimmed in the car's colour;
  rivals get a jagged frame and a RIVAL tab). Radio chatter and moments between AI drivers. At most
  one reply to the player every 2.5 s however many drivers are near (`--fm4_ai_reactions_spacing`);
  replies to the player's contact and crashes always show.
- **Rivals and friends:** a driver who races the player enough becomes a rival or a friend, at
  random, the odds set by its temperament (gentlemen and rookies lean friend, hotheads and sulkers
  rival), how clean the racing was and the player's reputation. At most two of each a race. A
  friend compliments the player in its own voice, answers a clean pass with praise, and usually
  moves over when the player closes in (green frame, handshake). Wronged enough, a friend turns
  rival. Both carry over between career races.
- **Memory (career only):** grudges, rivalries and the player's reputation carry between career
  races (`data/profiles/<profile>/ai-drivers.txt`). A Quick Race starts neutral and saves nothing.
- **One-word names** (`--fm4_ai_custom_names`, on): all 109 named AI drivers go by a short name that
  tells their personality: Fury is a hothead, Duke a gentleman, Sprout a rookie, Sage a veteran,
  Gloom a sulker. Each driver keeps its name in every race and every screen (opponents, grid, HUD,
  results, speech bubbles). The pool is the table in `src/ai_names.cpp`; personalities and what
  drivers remember still go by the game's own names. Changes take effect at the next race load.
- **Driving changes** (`--fm4_ai_reactions_behaviour`): moods, nerves, stress and brake-point
  mistakes, fatigue, defending, giving places back, blue flags, the pack, rivals' boosts, the rubber
  band and corners learned from the player change pace, aggression, room and torque.
- **Skill held in the car** (driving changes): the game rolls each driver's braking and cornering
  skill at random (0.69 to 0.99 in Quick Race) and rolls it again in traffic. The mod instead holds
  every driver at the middle of its range (the top when far behind the player), never below the
  **AI skill floor** (`--fm4_ai_skill_floor`, 0.8), times **AI skill** (`--fm4_ai_skill_scale`, 1)
  and the moods and boosts, and puts skill and torque back every tick when the game changes them.
  Torque is capped at `--fm4_ai_torque_cap` (x2.5). The rubber band pushes every car behind the player
  (from 0.3 s back, full at 4 s); with the player outside the top 3 and 3 s or more back, the cars
  ahead ease off (`--fm4_ai_band_slow_field`).
- **Blocking and letting by** (`--fm4_ai_steering`): defending drivers move across, scared or lapped
  ones move aside; rookies do it sloppily.
- **Debug view** (`]` in a race): every driver's state, frozen while paused. The debug overlay
  (F3) has the AI section's sliders that multiply each behaviour (x0 to x3); **All boosts** scales
  every artificial boost at once (corner learning, rubber band, shaking off stress, charging, rivals).
- **AI difficulty** (its own F3 section): every difficulty number as a slider for the session
  (skill floor and x, torque cap, the rubber band's gaps and strengths, easing off, braking
  mistakes; `--fm4_ai_band_*`, `--fm4_ai_mistake_*`), and a table of each driver now: its gap, the
  rubber band's and the mod's settings, the braking and cornering skill held in the car against
  the game's roll, its torque, and how often the game changed them back.

## Files

| Folder | What |
|---|---|
| `src/` | The mod's code: `ai_reactions.cpp` (hooks into the race, the game thread), `ai_reactions_overlay.cpp` (drawing), the logic in `ai_reactions_logic`, `ai_drama`, `ai_pressure`, `ai_racecraft`, `ai_steering`, `ai_field`, `ai_paddock`, `ai_lines`, and `ai_spike` (testing diagnostics) |
| `assets/ai-lines.txt` | What the drivers say, by situation and voice; built into the game |
| `assets/twemoji/` | The emoji images (Twemoji, CC-BY 4.0: `THIRD_PARTY_NOTICES.md`); built into the game |
| `tests/` | Unit tests (`fm4_unit_tests`, tag `[ai_reactions]`) |
| `PLAN-ai-drivers.md` | The design and each tuning round |
| `SPIKE-ai-emotes.md` | What was found in the game (addresses, fields, measurements) |

The game's hooks for the mod stay with the others: `src/game_hooks.cpp` and
`config/rexglue/analysis/fragments-rev1.toml` (Rev 1 only). `CMakeLists.txt` builds the mod from this
folder (`FM4_AI_DRIVERS`), and `tools/package-mod.ps1` packs its `src` and `assets` with the other mods.

## Logs

The game log's `AI reactions:`, `AI steering:`, `AI mistakes:`, `AI rivals:`, `AI friends:`, `AI learning:` and
`AI overlay:` lines.

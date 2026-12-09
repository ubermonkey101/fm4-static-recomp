# AI drivers mod

Everything the AI drivers do because of the player, as one mod: one switch on the launcher's MODS page
(**AI DRIVERS**, game option `--fm4_ai_reactions`), with its parts as settings on that mod's page.

- **Reactions:** AI drivers answer rams, passes and near misses with a line and an emoji, in the
  feed and in a speech bubble over the car (driver's name, words, trimmed in the car's colour;
  rivals get a jagged frame and a RIVAL tab). Radio chatter and moments between AI drivers.
- **Memory (career only):** grudges, rivalries and the player's reputation carry between career
  races (`data/profiles/<profile>/ai-drivers.txt`). A Quick Race starts neutral and saves nothing.
- **Driving changes** (`--fm4_ai_reactions_behaviour`): moods, nerves, stress and brake-point
  mistakes, fatigue, defending, giving places back, blue flags, the pack, rivals' boosts, the rubber
  band and corners learned from the player change pace, aggression, room and torque.
- **Blocking and letting by** (`--fm4_ai_steering`): defending drivers move across, scared or lapped
  ones move aside; rookies do it sloppily.
- **Debug view** (`]` in a race): every driver's state, frozen while paused. The debug overlay
  (F3) has the AI section's sliders that multiply each behaviour (x0 to x3).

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

The game log's `AI reactions:`, `AI steering:`, `AI mistakes:`, `AI rivals:`, `AI learning:` and
`AI overlay:` lines.

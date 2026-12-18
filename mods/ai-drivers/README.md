# AI drivers mod

Everything the AI drivers do because of the player, as one mod: one switch on the launcher's MODS page
(**AI DRIVERS**, game option `--fm4_ai_reactions`), with its parts as settings on that mod's page.

- **Reactions:** AI drivers answer rams, passes and near misses with a line and an emoji, in the
  feed and in a speech bubble over the car (driver's name, words, trimmed in the car's colour;
  rivals get a double frame and a RIVAL tab). Only rivals and friends chat (the radio, gestures, words
  between drivers, their own mistakes); everyone else speaks only to what the player does to them or
  they do to the player. Nothing is said once the player has taken the flag. At most
  one reply to the player every 2.5 s however many drivers are near (`--fm4_ai_reactions_spacing`);
  replies to the player's contact and crashes always show.
- **Rivals and friends:** at most three rivals and one friend. One new rivalry or friendship every
  two to four finished career races, after the flag, with the driver the player raced the most
  (passes, contact, time spent close) in two of them or more. Which of the two is random, the odds
  set by its temperament (gentlemen and rookies lean friend, hotheads and sulkers rival), how clean
  the racing was and the player's reputation. A notice says so at the flag and at the top of the
  result: the driver's own words, then what changes. Races without any racing between them cool a
  rivalry or friendship until it ends (also told), and a cooled rival gives way to a new one. A
  friend compliments the player in its own voice, answers a clean pass with praise, and usually
  moves over when the player closes in (green frame, handshake). Wronged enough, it is a friend no
  longer. Rivals and friends have their names beside their marks, over the cars and on the radar.
- **How rivals and friends drive:** a rival weaves to defend whenever the player is close behind,
  and keeps at it for a while; a friend never defends against the player. No sour line follows
  straight after a warm one unless there was contact. The cars directly ahead and behind carry a
  name label (with CLOSING IN when the one behind is charging). A faster crash costs more reputation.
- **One lap more** (`--fm4_ai_extra_lap`, on): every lapped race, career or Quick Race.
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
- **Career season** (`--fm4_ai_career`, on; career races only): the career is
  one long season against the same named drivers. A BRIEFING button on top of the pre-race
  menu (highlighted by default), a start-of-race objective line and the debrief on the post-race
  screen (always shown, with CONTINUE highlighted) each say it in
  the paddock's words first (`assets/career-lines.txt`), then what it means in plain words
  (`src/ai_gist`). The cards look like the game's own menus. Every number behind them is in the F3
  **Career** section, and nothing is computed per frame.
  - **Points and ratings:** 25-18-15-12-10-8-6-4-2-1, and a rating from 1500 that gives each
    driver's expected place.
  - **Grid by standing** (`--fm4_ai_career_grid`): the championship's order, the leader on pole, the player included.
  - **One target:** pick one driver to beat. None is picked for you: down starts at the top of the
    list, up at the bottom, A makes one the target, closes the briefing and moves the menu to START
    RACE. Without a target there is no target pay.
  - **Money** (all in the F3 sliders): finishing pays about a third of what a race usually pays;
    beating the target from 3rd makes up the rest (12 % more for every place the target should finish ahead of you, 12 % less behind, 0.5 to 1.6 times), from 1st about 10 % more than usual, and a rival
    target beaten from 1st about 20 % more. A friend target pays half. It is added when the race is
    booked (CONTINUE), and the game's own earnings screen after it shows it: the place's row the
    finishing pay, DIFFICULTY becomes "TARGET BEATEN: NAME" (or missed), RACE FEATS the rival bonus,
    no damage, and the total paid.
  - **Estimated finish:** the likeliest place and a range, from where the player finished in past career
    races (the latest count most, and the drivers' memory covers those from before the season), how
    often they beat each of these drivers, and the ratings. With few races the card says so. Momentum
    and bounties go by the same place.
  - On the cards an emoji means one thing: a dagger a rival, a handshake a friend, each with a RIVAL or
    FRIEND tag; rival rows are red, and the target has the target mark. The race and the radar use the same colours.
  - **Grudges** (0 to 3 flames): beaten closely or hit, a driver comes back harder; it cools off.
  - **A field that learns:** every race raises the field level; drivers the player beats study them.
  - **Momentum** (-3 to +3) and driver **form**: beat expectations and the field wakes up, do worse and
    it relaxes.
  - **Rival upgrades:** teams upgrade on their own, when the player does, and pull ahead when the
    player does not; a driver in a better car has a wrench. A team's steps stop at the top of the
    class the player's car is in, and its car's PI (the pause menu's list) shows the steps it got.
  - In the race, icons only: a white reticle on the target, flames, a wrench, on the bubbles and the radar.
  - **OTHER DRIVERS** (`--fm4_ai_other_drivers`): Play Career's GO RACE has it in place of RIVALS
    (online only): every driver of the season by the championship, how they feel about the player
    (rival, friend, grudge), their form and their car against the player's. Up and down scroll, B
    goes back.
  - **Debrief:** on the post-race menu: the winnings, the championship, and what the race changed,
    with rivalries and friendships highlighted. A rivalry or friendship never ends mid race.
  - **News:** in later races the drivers bring those changes up when they are near the player (a
    grudge, new parts, a rivalry or friendship, a bounty, the player's run): one thing each, at most
    five a race, `news.*` in `assets/ai-lines.txt`. Kept for three races.
  - The F3 **Career** section has the standings, the last races and every number as a slider
    (`--fm4_ai_season_*`); **AI difficulty** lists where each driver's skill and torque come from.
    All season skill changes together stop at x1.15 and torque at x2.5.
  - Kept in `data/profiles/<profile>/career-season.txt`, with a log of the last 20 races. A race
    counts when its winnings are paid: restarting or quitting changes nothing. Delete the file to
    start a new season.

- **Quick Race briefing** (`--fm4_ai_quick_race`, on): the same card before a Quick Race. Three drivers
  at random are the player's rivals (the usual rival driving, dagger) and one more is their friend
  (moves over, compliments, handshake); any one of the field is the target. The estimated finish comes
  from the career's past races. The results card says how it went. No credits, and neither the season
  nor the drivers' memory changes.

## Files

| Folder | What |
|---|---|
| `src/` | The mod's code: `ai_reactions.cpp` (hooks into the race, the game thread), `ai_reactions_overlay.cpp` (drawing), the logic in `ai_reactions_logic`, `ai_drama`, `ai_pressure`, `ai_racecraft`, `ai_steering`, `ai_field`, `ai_paddock`, `ai_lines`, and `ai_spike` (testing diagnostics) |
| `src/ai_season` | The career season's rules and its file: plain code, `tests/ai_season_test.cpp` |
| `src/ai_career` | The season in the game: SQL, grid, menus, picker, payout, cards, the F3 section; `ai_career_data.inc` is generated from gamedb (drivers, and each race's laps and first prize) |
| `assets/career-lines.txt` | What the paddock says, by situation; built into the game |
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

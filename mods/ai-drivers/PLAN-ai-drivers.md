# AI drivers as people: plan (2026-12-08)

Builds on the AI reactions mod (`SPIKE-ai-emotes.md`). The goal is drivers with personalities
and memories that race like people: nerves, racecraft, rivalries that last between races, and a
reputation for the player.

## What the game lets us change (measured, see SPIKE-ai-emotes.md)

| Lever | Works? |
|-------|--------|
| Pace down (braking and cornering skill x0.7 to x0.85) | Yes: about -5%; past that it looks broken |
| Pace up (skill above 1, or the cheat levels, which only raise it) | No effect |
| Aggression 0 to 1 (re-blended through `sub_82A91C08`) | Yes |
| Room to other cars (clearance, metres) | Yes, subtle |
| The game's catch-up boost | Only behind the player, and only applied at set-up (R1) |
| Torque, through the meta driver's setter `sub_82A91A70` | Yes: x2 about +4% pace, x1.3 about +2% (R1) |
| Steering, racing line, running wide | Not found |

So a few features need a research spike first (R1 to R3 below). Until a spike passes, its
feature ships in the form the working levers allow, and this plan says so.

## Phase A: drivers as people

- **A1 Personalities.** Each driver gets a fixed temperament from a hash of their name, so the
  same driver is the same person in every race:
  - hothead
  - gentleman
  - rookie
  - veteran
  - sulker

  The temperament sets:
  - how fast a grudge builds and fades
  - respect
  - confidence (nerve)
  - how long moods last
  - when they get fired up
  - their own phrase lists
- **A2 Racing incidents.** A contact where no one is to blame gets "Racing incident" and builds
  no grudge.
- **A3 Grudges fade and flare.** A grudge fades with time. When that driver is near the player
  again, it can flare back into a mood.
- **A4 Rivalries that last.** Each driver's grudge and respect are saved by name, along with
  wins and losses against the player. The file is `ai-drivers.txt` in `fm4_config_root`, or the
  log folder. It is plain text, so no new library is needed.
  - At the start, a rival says "You again."
  - A rival the player beat comes back better next race. That needs a speed lever (R1); until
    then they come back with aggression 1 and less room.
- **A5 Reputation and its UI.** One score from -100 (dirty) to +100 (clean), saved between races.
  - It goes up for clean passes, give-backs and fair fights.
  - It goes down for rams and dirty passes.
  - Racing incidents do not change it.
  - The UI is a small meter with a CLEAN / FAIR / ROUGH / DIRTY label. It shows at the start and
    whenever the score changes.

## Phase B: pressure, nerves, fatigue

- **B1 Proximity.** For the player and every AI pair, track who is close behind or alongside and
  for how long.
- **B2 Player skill.** Estimate how strong the player is from their pace against the field.
- **B3 Nerves.** Pressure makes each driver roll a reaction. The roll is weighted by temperament
  and confidence, the player's skill, and the pursuer's reputation:
  - **Focus:** a short speed burst. Needs R1; until then aggression 1.
  - **Fear:** prone to mistakes. Pace dips work now; running wide needs R2.
  - **Nothing.**
  - **Back down:** pace down, more room, lets the player through. Works now.

  Each reaction shows a bubble over the car.
- **B4 Lock in when behind.** A driver chasing a car ahead may lock in for a burst (R1).
- **B5 Fatigue.** It builds with race time, pressure and incidents, and it lowers nerve. A very
  tired driver makes mistakes: running off the road needs R2, and hitting others uses
  aggression 1 with no room, which works now.

## Phase C: racecraft

- **C1 Give-back rule.** If the player gains a place by contact and lets that car back by within
  10 s, the grudge clears ("Thanks, respect."). Otherwise it escalates.
- **C2 Blue flags.** When the player laps a car, a polite driver backs down ("Go ahead"). A
  grumpy one holds the line with aggression 1 and no room ("Make me.").
- **C3 Pack mentality.** A low reputation makes drivers near the player race harder; a high one
  gives room.
- **C4 Defending.** A driver being chased hard defends. It is weighted by personality, mood and
  the pursuer's reputation.
  - Before R3: aggression 1 and less room.
  - After R3: moves across to block.
  - The player is told when they are the one being defended against.

## Phase D: a living field

- **D1 AI vs AI rivalries.** Contacts and passes between AI cars build grudges between them.
  Only big moments reach the screen (a hard hit, a payback pass), through a stricter gate.
- **D2 Radio chatter.** Now and then a driver says something in character: tyres, fuel, the gap.
  It has the lowest priority, at most one line every 45 s.
- **D3 Body language.** Gestures over the cars: a thumbs up after a long fair fight, a glare
  after a block.

## Research spikes

Run with scripted races. Each passes or fails on a measured number.

- **R1 Speed up a car that is behind.** Try:
  - the catch-up boost with the AI behind the player
  - skill minimums raised to the maximums
  - torque scale with a re-blend
  - CPassingDriver fields

  Pass: +3% pace or better.
- **R2 Make a driver run wide.** Try a short, extreme drop in cornering and braking skill. Pass:
  the car leaves the track and comes back without looking broken.
- **R3 Steer the line.** Find the AI's lateral target or line offset, starting near the passing
  values at CPassingDriver +0x2CC. Pass: a car moves across to cover a side on command.

## Order

1. A1, A2, A3
2. A4, A5
3. B1, B2, B3 (back down and pace dips)
4. C1, C2, C3
5. D1, D2, D3
6. R1, then lock in, focus, rival improvements and fired up
7. R2, then fear and fatigue mistakes
8. R3, then blocking

Each step:
- Logic goes in plain classes with unit tests, and the glue stays thin.
- Full build, then a scripted race, then a commit.
- Hardware checkpoints come after A, after B, after C and D, and after each spike.

Driving changes stay behind `fm4_ai_reactions_behaviour`. Personalities, words and reputation
come with `fm4_ai_reactions`.

## Emoji

Seven more Twemoji images were added on 2026-12-08, downloaded from jdecked/twemoji, the same
source and licence as the first 13:

- 🤷 racing incident (in use)
- 😰 fear
- 🙏 thanks / give-back
- 🛡️ defending
- 📻 radio
- 😎 focus
- 🤝 fair fight

## Phase E: the second wish list (2026-12-08, approved)

From the first play on the launcher build. Steps in order; each ends built, tested and installed.

**E0 Frame rate.** Install 63c5fe8 (the searches now cost about 0.4 ms a frame, not 3-8 ms) and
check that fps holds the GRAPHICS page's rate (75, fifo). The cap code and the SDK runtime are
the same as the launcher's own build, so the searches are the likely cause, not the cap. If it
still misses, measure the AI tick's time per frame and log it.

**E1 End at the finish.** Reactions, bubbles, radio and the debug view stop the moment the race
ends, not when the cars stop. Finish signal: the results screen's creation, through the HUD mod's
screen hook (Fm4UiCreateScreen); fall back to the player's speed dropping after the last lap.
The feed is cleared and nothing new is queued until the next race starts.

**E2 Where reactions show.**
- Aimed at the player: in colour, above the driver who sends it whenever that car is on screen,
  in the feed when it is not. Every in-world bubble carries the driver's name.
- Between AI drivers: greyscale and about two thirds of the size, never in colour.
- Rivals: at most 2 a race, marked above their car the whole race (a small 3D tag that scales with
  distance).

**E3 Words.** A variety pass over every category, for each temperament, so no line repeats within
a race where the pool allows:
- Extra-professional drivers (veterans, gentlemen at high confidence): dry, over-formal, funny.
- Extra-amateur drivers (rookies at low confidence): flustered, over-excited, funny.
- Rivals: stronger words than anyone else.
- Radio: more topics (weather, the car, the team, the fans, the gap, strategy, banter) and more
  lines per topic.
- New categories below (shake it off, coming for you, letting you by) each get their own pool.

**E4 Behaviour (no steering needed).**
- *Stress*: one 0-1 level per driver from being pressed, contact, near misses and fatigue, fading
  over time. Nerves then follow it: **focus** when stress falls from moderate or high to low (the
  bug: nothing makes calm drivers focus now).
- *Shake it off*: at moderate stress or higher, after a random 20-60 s, a driver shakes it off:
  stress drops by about two thirds and a small boost follows (torque x1.15 for 8 s). Its own lines.
- *Coming for you*: a driver behind the player with clear road between them (no car in the gap,
  gap of 1.5 s or more) pushes: torque boost (x1.3 for 10 s, rivals x1.6). Its own lines.
- *Rubber band, stronger*: with the player in the top 3, the cars behind get a torque boost that
  grows with their gap to the player (up to x1.8). With the player outside the top 3, the cars
  ahead of the player ease off by gap (pace down to x0.90). Off for rivals' slowing.
- *Rivals magnified*: their nerve, mood and racecraft changes are 1.5 times as strong.
- *Braver blocking (without steering)*: defend chance up for confident drivers (+0.2 at confidence
  0.8 and up), lasting longer.

**E5 Emoji.** Download the whole Twemoji set (jdecked/twemoji v17.0.3, CC-BY 4.0, already credited
in THIRD_PARTY_NOTICES.md), keep its 72x72 PNGs in assets/twemoji-all (outside the build), and
build in a larger chosen set (about 150) used across every category and temperament.

**R3 then E6 Steering.** A research spike first (R3: find the AI's lateral target or line offset,
starting near the CPassingDriver at +0x48). If it passes:
- Blocking: a brave driver moves off the racing line, more sharply when the car behind can get
  through; the chance rises with confidence.
- Letting the player by: a very scared driver with the player close behind may move to the
  outside and lift to let them through.
If R3 fails, stop and report: blocking stays aggression-only, and letting by stays a slow-down.

## Progress

- **A1 to A3 done (2026-12-08).**
  - Each named driver gets a temperament from a hash of their name (`PersonalityFor`). The log
    says so: `car #8 is driven by "T. Newell" ..., a sulker (confidence 0.51)`.
  - Each temperament has its own lines for 6 to 8 kinds of reply, used 70% of the time.
  - Personality changes moods:
    - Moods last longer or shorter by temperament.
    - Hotheads are fired up by one ram and never back off after hitting the player.
    - Gentlemen and rookies take three.
  - A medium or hard hit that both cars drove into (`SharedBlame` 0.5 or more) is a racing
    incident: no grudge and no hit counted.
  - Grudges fade one point per `grudge_fade_seconds` (gentleman 30 s, sulker 180 s).
  - Hotheads and sulkers flare up ("You again...", fired up for 10 s) when the player comes
    within 12 m after being 40 m away, at most once every 30 s.
  - 28 unit tests pass. In a scripted race all 11 drivers got temperaments, covering all five.
  - Not yet seen on screen in a race.
- **A4 and A5 done (2026-12-08).**
  - **Memory file:** `ai-drivers.txt` beside the profile's user folder. With the launcher that is
    `data\profiles\<profile>\ai-drivers.txt`. It is plain text and `Paddock` reads and writes it.
  - **What is saved per driver name:**
    - grudge and respect (×0.6 and ×0.8 into the next race)
    - rivalry: each race it fades ×0.7, then the rams and dirty passes from that race are added;
      a rival from 2 up
    - races, results against the player, and whether the player beat them last time
  - **When it is saved:** when the race ends (leaving it, or restarting), if the player drove
    for 60 s or more.
  - **On the next race:** a driver whose name matches carries their grudge and respect in.
    - Rivals flare up when near, whatever their temperament.
    - The fiercest rival greets the player at the start ("You again.", or "Revenge time." if the
      player beat them).
    - A rival the player beat comes back with aggression 1 and less room. It gets more speed
      once R1 finds a lever.
  - **Reputation:** every clean pass +2, ram -3, hard ram -6, dirty pass -8, whether or not a
    reply was shown. It is saved during the race (at most every 10 s) and at the end.
  - **The meter:** a panel above the feed with REPUTATION, the label in its colour, the latest
    change, and a shaded scale from DIRTY to CLEAN with a marker. It shows for 6 s at the start
    and 4 s after each change.
  - **Checked in the game:**
    - A race saved 11 drivers.
    - After a restart all 11 were remembered.
    - A saved reputation of -22 showed as ROUGH at the start.

    32 unit tests pass.
  - **Concern:** Quick Race draws its field from a large pool of drivers, so a rival seldom
    comes back, except after a restart. Bringing rivals back would need writing a rival's name
    into a driver on the grid. That is not tried yet.
- **B1–B3 done (2026-12-08), in `src/ai_pressure.*`.**
  - **Proximity:** each frame it works out who is close behind whom (2–14 m back, within 3 m
    to the side) and who is alongside (within 5 m along, 1–4.5 m to the side). It keeps a car
    under pressure through gaps of up to 0.6 s.
  - **Player skill (0 to 1):** your progress rate over the last minute against the middle of
    the field. 10% slower is 0 and 10% faster is 1.
  - **Fatigue (0 to 1):**

    | What happens | Rate |
    |---|---|
    | Racing | +0.0015 a second |
    | Under pressure | +0.007 a second more |
    | Each contact | +0.08 |
    | Free and clear | -0.004 a second |

    From 0.7 a driver gets a chance of a 3 s sloppy spell every 15 s: pace 0.92, aggression 1,
    no room left. Real offroad mistakes wait for R2.
  - **Nerves:** after 3 s of pressure a driver answers once, then not again for 15 s:
    - focused: aggression 1
    - rattled: pace 0.92, 1.5 m room
    - nothing
    - backing down: pace 0.85, aggression 0, 3 m room
    - **What the weights depend on:**
      - The driver's confidence, lowered by fatigue.
      - Your skill when the pressure is yours.
      - Your reputation: dirty is feared, clean is let through.
      - Only drivers with confidence under 0.5 back down.
    - **Locking in:** after 4 s chasing a car, a driver may lock in (aggression 1). The chance
      is confidence × (1 − fatigue) × 0.5.
    - Speed for focus and locking in waits for R1.
  - **What you see:** replies ("Not today." 😎, "Too close!" 😰, "After you." 🙏, "Locking in."
    😎) show only for pressure from you. They need the behaviour flag, because only then does
    the driving change. The usual per-driver cooldown and show gate apply.
  - **Checked in a scripted race:**
    - 16 nerve answers in two minutes, one of them to the player.
    - A driver stuck in the pack reached fatigue 0.83 and got sloppy, which is what led to the
      slower rate under pressure.
    - 36 unit tests pass.
- **C1–C4 done (2026-12-08).** C1 is in the Director; C2–C4 are in `src/ai_racecraft.*`.
  - **Give-back:**
    - A dirty pass means the player owes that car a place for 10 s.
    - Letting it back by clears its grudge, adds twice the usual respect and +5 reputation
      ("Thanks, respect." 🤝).
    - Keeping it is one more wrong, which feeds the rivalry ("Keeping it, huh?" 😠).
    - Both replies are priority.
  - **Blue flags:**
    - When the player is 0.75 laps or more ahead and close behind, gentlemen, rookies and
      veterans yield for 10 s (pace 0.85, aggression 0, 3 m room, "Go ahead." 👍).
    - Hotheads and sulkers hold the line (aggression 1, no room, "Make me." 😏).
    - At most once every 40 s per car.
  - **Defending:**
    - After 1.5 s chased from behind on the same lap, a driver may defend for 6 s
      (aggression 1, 0.3 m room) and won't decide again for 12 s.
    - The chance is 0.15 + 0.5 × confidence. Add 0.15 if it flares, 0.3 if fired up, and up
      to 0.3 more against a dirty player; take 0.2 off against a clean one.
    - The player is always told ("Door's shut." 🛡, priority).
    - Blocking moves wait for R3.
  - **Pack:** within 30 m of the player:

    | Player's reputation | Pack's driving |
    |---|---|
    | -40 or lower | aggression 1, 0.3 m room |
    | -20 or lower | aggression 0.8 |
    | 20 or higher | 1.5 m room |
    | 40 or higher | 2.5 m room |

  - **What wins when several apply:** base, then pack, then sloppy, then defending, then nerves,
    then blue flag, then mood.
  - **Checked in a scripted race with reputation -50:**
    - The pack drove at aggression 1.
    - 10 defends, one against the player.
    - A rattled driver's room overrode defending.
    - 38 unit tests pass.
- **D1–D3 done (2026-12-08), in `src/ai_field.*`.**
  - **AI vs AI grudges:**
    - When one AI car hits another, the car that was hit holds a grudge: +2 for a hard hit,
      +1 for a medium one. Racing incidents with shared blame add nothing.
    - A point fades every 90 s.
    - A driver chasing someone it holds 2 or more against races at aggression 1 (logged as
      "after #n").
    - Getting past them is a payback and settles it.
  - **What reaches the screen** (`--fm4_ai_reactions_field`, on by default): hard hits
    ("M. Collins, are you blind?!" 🤬) and paybacks ("Payback, M. Collins!" 😏), only within
    150 m of the player and at most one every 30 s.
  - **Radio** (`--fm4_ai_reactions_radio`, on by default):
    - Every 45–90 s, starting 25 s in, a driver within 80 m of the player talks. If none is that
      close, any driver does.
    - Topics: catching someone, someone behind, tired (fatigue 0.5 or more), tyres and fuel
      (from the second lap), or all good.
    - Lowest priority: skipped when anything else showed recently.
  - **Gestures:** a bubble only, no feed line, within 60 m of the player, at most one every 6 s.
    - 👍 after a fair fight between two AI drivers: 15 s or more close together without
      touching.
    - 😒 from a driver another AI just defended against.
    - A fair fight with the player instead gives a line ("Good fight." 🤝), respect, and +3
      reputation.
  - **Checked in scripted races:**
    - Radio lines were shown.
    - The blocked driver's 😒 was shown.
    - Fair fights between AI drivers were found.
    - No hard hit between AI cars happened in these races; unit tests cover it.
    - 41 unit tests pass.
- **R1 passed (2026-12-08):** torque through `sub_82A91A70` adds about 4% pace at x2. Details
  are in SPIKE-ai-emotes.md, R1. The torque factor now drives speed:

  | Who | Torque | Pace (measured at x2 and x1.3) |
  |---|---|---|
  | Locked in | x2 for 8 s | about +4% |
  | Focused | x1.5 | |
  | Fired up | x1.6 | |
  | An improved rival | x1.3 all race | about +2% |

  - Factors multiply, capped at x2.
  - The old boost settings are gone: setting DistBehindForTorqueBoost to 0 had switched the
    game's catch-up boost off.
  - Checked in a race: a locked-in driver went to torque 2.000 and back to 1.000 after 8 s.
  - 42 unit tests pass.
- **Phase E, E1 to E5 (2026-12-08):**
  - **E1:** the race ends when the player completes the race's laps. The lap count comes from
    the quick-race setup hook (`SetRaceLaps`), not from the results screen. Then the drivers go
    back to the game's settings, the race is recorded, and the feed, bubbles and radio stop
    until the next race. With no lap count known, the race still ends when the cars stop.
  - **E2:**
    - Lines aimed at the player stay in colour.
    - They show in the feed and also as a bubble over the car when it is on screen. The feed
      keeps them because the bubble has no words.
    - Every bubble shows the driver's name.
    - Lines between AI drivers, and their gestures, are grey and about two thirds the size,
      both in the feed and over the car.
    - This race's rivals (at most 2, from earlier races or made during the race by a grudge of 2
      or a fair fight) carry a red dagger badge over the car all race, and a red name in the
      feed.
  - **E3:**
    - `assets/ai-lines.txt` holds 1,103 lines in 48 situations. Each has `any` lines plus lines
      for every temperament, the extra-professional, the extra-amateur and (where it fits) rivals.
    - `LinePicker` weights narrower voices higher and never repeats a line in a race until the
      situation runs out.
    - The radio has 15 topics. Team, car, fans, banter and strategy can come up any time;
      leading, last, stressed and rival come from the race.
  - **E4:**
    - Stress: focus when it calms, and shaking it off.
    - Charge from clear road behind the player.
    - Stronger rubber band.
    - Rivals magnified x1.5.
    - Braver defending.
    - All of it is logged and shown in the debug view (`str`, `CHARGE`, `band`, `R!`).
  - **E5:** 143 Twemoji v17.0.3 images are built in. Grey copies are made when they are drawn.
  - 53 unit tests pass. Not yet checked in a race.
  - **Still to do:**
    - E6 (steering): done (see below).
    - The wish list's separate head-motion sliders for forward and back movement.
- **R3 (2026-12-08): FAIL for the line index.**
  - The AI's per-car line (follower `+760`) steers at once.
  - But its only other lines are the start-grid merge lines, so forcing one mid-race drives the
    car off the road.
  - Blocking stays aggression-only and letting by stays a slow-down.
  - Next lead: the clearance-driven offset around the racing line (SPIKE-ai-emotes.md, R3).
- **R3b (2026-12-08): PASS for a steering-target offset.**
  - A hook on the follower's steering (`0x822F8660`) moves the line's target point sideways.
  - ±4 m moved the chosen cars 4.5 m from their line at racing speed; the controls did not move.
  - E6 can use it: move across to block, move to the outside to let the player by.
  - Still to check: the track edge, larger offsets, and the AI's own avoidance alongside the player.
- **E6 done (2026-12-09).**
  - Defending drivers move across to the chaser's side (up to 3 m for the bravest, x1.5 for rivals),
    faster when it closes or gets near, holding once it is alongside.
  - Backing down ("letby" lines with the player) and blue-flag yields move 2.5 m away from the chaser.
  - The offset shrinks in corners; a wall hit or slowing under 43 km/h off the line cancels a move.
  - `fm4_ai_steering` (Mods page: AI BLOCKING AND LETTING BY), `fm4_ai_steering_max`, and
    `fm4_ai_steering_test` for scripted checks. Log lines start `AI steering:`; `]` shows `<1.2m`/`>1.2m`.
  - Scripted races: 40 to 70 moves each, no extra contacts (SPIKE-ai-emotes.md, E6). Not yet raced by hand.

## Tuning round (2026-12-09)

Done in a110e98:

- **Blocking and letting by** more often: defend chance 0.3 + 0.5 x confidence, decided 1 s into a chase, every 7 s; back down below confidence 0.65. Rookies (sloppiness 0.9) and timid drivers aim late, overshoot and wobble.
- **Stress** builds faster (pressed 0.06/s, contact 0.3) and decays slowly (0.02/s). Over 0.6 the driver says it is stressed (`stress` lines, every 30 s at most). From stress 0.25, each braking point can go wrong (chance 0.45 x stress², x intensity): late (60%, runs up to 3 m wide for 1.6 s, `mistake.late`) or early (pace x0.72 for 1.3 s, `mistake.early`). Log: `AI mistakes:`.
- **Rivals** come from rivalry points: clean pass 1, dirty pass 1.6, contact 0.6, 0.07/s within 15 m; 4 points makes a rival, points fade 0.012/s. A driver 1.5 points ahead of the quieter rival takes its spot (`rival.takeover`). Never more than 2. A rival gets torque x1.2 to x1.9 as the gap to the player grows from 1 to 8 s, and aggression 1 near the player. Remembered rivals start at 4.5 points. Log: `AI rivals:`.
- **Corner learning:** drivers within 90 m behind the player, through a stretch (1/400 of a lap, turning) the player took 3% faster within 6 s, gain 0.8% pace (x their learning rate 0.7 to 1.3 by temperament), up to 5%, and say so (`learn`). Log: `AI learning:`.
- **Career only:** a race whose laps came from the Quick Race setup loads and saves nothing and starts at reputation 0.
- **Pause:** cars that stop stepping but still exist are paused, not finished: the debug view keeps its last frame, marked PAUSED; the race resumes after.
- **Intensity sliders** in the debug view (x0 to x3 per behaviour), logged when let go.
- **Lines:** PG-13 additions with censored swearing; every gesture has words.
- **Bubbles:** a speech box with the driver's name, emoji and words, trimmed in the car's colour; a rival's has a jagged double frame and a RIVAL tab with a dagger. Feed rows use the car's colour, rivals a white double frame and a dagger.

Not done: the car's real paint colour. Nothing known links a car to its paint; until that is found, each driver gets a stable colour from their name (`FallbackColor`).

Frame rate: the 47 fps seen with the overlay was a 60 Hz display (`fm4_frame_rate lowered to 60`), not the overlay. The mod's update costs ~0.02 ms a tick; the perf lines now include the overlay's draw time.

## Harder AI: skill and torque held in the car (2026-12-10)

Why the AI braked early and never caught up (from the disassembly, then measured):

- The braking planner (`sub_82AA27E8` -> `sub_82A9F8F0`) scales the car's grip by the follower's
  cornering skill (`+132`) and its brakes by the braking skill (`+140`). Quick Race drivers rolled
  0.69 to 0.99, so most braked as if their car had 70 to 90% of its grip.
- `sub_82A94F78` re-rolls that skill at random between the config's Min and Max whenever a driver
  changes driving state: in the hold test the game changed it about 30 times a minute across 6 cars.
  The mod wrote its pace into the config, which only reached the car at the next re-roll and could
  linger after the mood ended.
- The game calls the torque setter almost every tick (about 250 times a second across the field), so
  the mod's one-off torque boosts were wiped within a frame. Its own catch-up is off in Quick Race
  (FarBehindTorqueBoost 1).

Measured (scripted 70 s Quick Races, half the field changed, then the other half; `--fm4_ai_spike_hold_skill`,
`--fm4_ai_spike_hold_torque`):

| Held every tick | Pace against the control half |
|---|---:|
| Skill 1.0 | about +2% |
| Skill 1.2 | about +2.5% |
| Torque x2.0 | about +5% |
| Torque x2.5 | about +1.5% (run-to-run noise is about ±3%) |

No AI car spun (yaw above 1.5 rad/s at speed) at either torque.

What changed:

- `HoldDrivers` writes skill and torque into the car every tick. Skill: the middle of the game's range
  (its max when far behind the player, as the game does), never below the **AI skill floor** (0.8),
  times **AI skill** (x1) and the moods and boosts (`HeldSkill`). Torque is only re-set when boosted.
  The config keeps the game's values.
- Torque cap x2.5 (`fm4_ai_torque_cap`).
- Rubber band: every car behind the player, from 0.3 s back, full at 4 s: torque up to x2.5, pace
  up to x1.08. The cars ahead ease off only with the player outside the top 3 and 3 s or more back
  (`fm4_ai_band_slow_field`, on).
- Slow-downs trimmed: an early-brake mistake is x0.85 for 0.8 s (was x0.72 for 1.3 s); fear and
  backing down cost pace only when the player is the one pressing; a rival's slow-downs are no longer
  magnified, only its boosts.
- Debug view: `skl` (held braking skill), `car trq` (the car's torque factor) and `held` (times the
  game changed them back).
- MODS page: AI SKILL FLOOR, AI SKILL, EASE OFF WHEN YOU'RE FAR BACK.
- 71 unit test cases pass. A race with the mod on: the update costs 0.05 ms a tick.

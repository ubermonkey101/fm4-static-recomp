// BSD 3-Clause License: see LICENSE in the repository root.
namespace Fm4StaticRecomp.Launcher.Core.Settings;

// A mod built into this game: its launcher.toml key (mod_<Key>), its page text and the game
// option that turns it off. Every mod is on unless the player switches it off; the launcher
// passes --<Option>=false only then, so a game built without the mod never sees the option.
// Settings: what the mod lets the player change from the launcher; none for most. The MODS
// page shows a mod with settings as one that opens.
public sealed record ModInfo(string Key, string Title, string Summary, string Option,
                             IReadOnlyList<ModSetting>? Settings = null)
{
    public IReadOnlyList<ModSetting> Options => Settings ?? [];
}

// One of a mod's settings: a game option, saved in launcher.toml as mod_<mod>_<Key>. A toggle
// is on (1) or off (0); a number runs from Low to High in Steps and shows as Format and Unit.
// The launcher passes --<Option>=<value> only when the player's value is not Default and the
// mod is on, so a game built without the mod, or one left at the defaults, starts as before.
public sealed record ModSetting(string Key, string Title, string Summary, string Option, double Default,
                                double Low = 0, double High = 1, double Step = 1, string Unit = "",
                                string Format = "0.##", bool IsToggle = false)
{
    public static ModSetting Toggle(string key, string title, string summary, string option, bool on = true) =>
        new(key, title, summary, option, on ? 1 : 0, IsToggle: true);

    // A value from the file or a slider, snapped to a Step and kept within Low..High.
    public double Snap(double value)
    {
        // The default may lie between steps.
        if (double.IsNaN(value) || IsDefault(value)) return Default;
        var snapped = Low + Math.Round((value - Low) / Step) * Step;
        return Math.Round(Math.Clamp(snapped, Low, High), 6);
    }

    // A value from the file, kept between steps: the debug overlay's sliders (F3) save finer ones.
    public double Clamp(double value) => double.IsNaN(value) ? Default : Math.Round(Math.Clamp(value, Low, High), 6);

    public bool IsDefault(double value) => Math.Abs(value - Default) < Step / 1000;

    // As the game reads it: true/false, or the number with a dot.
    public string GameValue(double value) =>
        IsToggle ? (value >= 0.5 ? "true" : "false")
                 : value.ToString("0.######", System.Globalization.CultureInfo.InvariantCulture);

    // As the page shows it.
    public string Label(double value) =>
        value.ToString(Format, System.Globalization.CultureInfo.InvariantCulture) + Unit;
}

public static class Mods
{
    public static readonly IReadOnlyList<ModInfo> All =
    [
        // The AI drivers mod (mods/ai-drivers): one switch for all of it. Its key stays
        // "ai_reactions" so a choice saved before the parts were merged still holds.
        new("ai_reactions", "AI DRIVERS",
            "AI drivers react to you with lines over their cars, remember you between career races " +
            "(grudges, rivalries, your reputation), and change how they drive: moods, stress and " +
            "mistakes, defending, blocking and letting by, rivals. ] in a race shows every driver's " +
            "state; the debug overlay (F3) has the behaviour sliders. Off: the game's own AI.",
            "fm4_ai_reactions",
            [
                ModSetting.Toggle("behaviour", "DRIVING CHANGES",
                    "Moods, nerves, stress, defending, giving places back, blue flags, the pack and rivals " +
                    "change the AI's pace, aggression, room and torque. Off: reactions only.",
                    "fm4_ai_reactions_behaviour"),
                ModSetting.Toggle("custom_names", "ONE-WORD DRIVER NAMES",
                    "Every AI driver goes by a short name that tells you who they are: Fury is a hothead, " +
                    "Sprout a rookie, Duke a gentleman, Sage a veteran, Gloom a sulker. Off: the game's names.",
                    "fm4_ai_custom_names"),
                ModSetting.Toggle("career", "CAREER SEASON",
                    "The paddock keeps score. With driving changes on, your career is one long season: points and " +
                    "ratings, grudges, rivals who learn and upgrade, and bounties that pay real credits. A briefing " +
                    "before each race and a card after it list every change. Off: single races.",
                    "fm4_ai_career"),
                ModSetting.Toggle("career_grid", "GRID BY STANDING",
                    "With the career season on: the grid is the championship upside down, so the points leader " +
                    "starts last, you included. Off: the game's own grid.",
                    "fm4_ai_career_grid"),
                new("skill_floor", "AI SKILL FLOOR",
                    "With driving changes on: no AI driver brakes or corners below this share of its car's grip. " +
                    "The game alone rolls each driver 0.69 to 0.99, and re-rolls it in traffic.",
                    "fm4_ai_skill_floor", 0.8, Low: 0.6, High: 1, Step: 0.05, Format: "0.00"),
                new("skill_scale", "AI SKILL",
                    "With driving changes on: every AI driver's braking and cornering skill times this. " +
                    "Higher brakes later and carries more speed through corners.",
                    "fm4_ai_skill_scale", 1, Low: 0.8, High: 1.3, Step: 0.05, Unit: " x", Format: "0.00"),
                ModSetting.Toggle("slow_field", "EASE OFF WHEN YOU'RE FAR BACK",
                    "With driving changes on: when you are outside the top 3 and 3 s or more behind a car, " +
                    "that car eases off a little so you can catch up.",
                    "fm4_ai_band_slow_field"),
                ModSetting.Toggle("steering", "BLOCKING AND LETTING BY",
                    "With driving changes on: a defending driver moves across to block the car behind, and one " +
                    "backing down or being lapped moves to the other side to let it by.",
                    "fm4_ai_steering"),
                new("steering_max", "HOW FAR A BLOCKER MOVES",
                    "How far across the bravest blocking driver moves; rivals of the player move half as far again.",
                    "fm4_ai_steering_max", 4.5, Low: 0, High: 8, Step: 0.5, Unit: " m", Format: "0.0"),
                ModSetting.Toggle("overhead", "SPEECH BUBBLES OVER THE CARS",
                    "Each reply also shows in a bubble over the car that said it.", "fm4_ai_reactions_overhead"),
                ModSetting.Toggle("field", "MOMENTS BETWEEN AI DRIVERS",
                    "Big moments between AI drivers near you (a hard hit, a payback pass), at most one every 30 s.",
                    "fm4_ai_reactions_field"),
                ModSetting.Toggle("radio", "RADIO CHATTER",
                    "Now and then a rival or a friend talks on the radio, every 45 to 90 s and only when nothing else is showing.",
                    "fm4_ai_reactions_radio"),
                new("quiet_seconds", "QUIET TIME AFTER A REPLY",
                    "For this long after a reply is shown, the next one is less likely to be.",
                    "fm4_ai_reactions_quiet_seconds", 8, Low: 0, High: 30, Step: 1, Unit: " s", Format: "0"),
                new("repeat_chance", "CHANCE OF A REPLY IN THE QUIET TIME",
                    "The chance a reply still shows in the quiet time; with two shown, this squared, and so on. " +
                    "Hard hits, dirty passes and a third strike always show.",
                    "fm4_ai_reactions_repeat_chance", 0.35, Low: 0, High: 1, Step: 0.05, Format: "0.00"),
            ]),
        new("car_radar", "CAR RADAR",
            "A radar seen from above fades in when other cars come near and shows where they are, nose up, " +
            "with a bar on the side a car is alongside. The debug overlay (F3) shows what it sees and can " +
            "show it any time to place it. Off: no radar.",
            "fm4_car_radar",
            [
                ModSetting.Toggle("external_views", "ALSO IN THE CHASE VIEWS",
                    "Off: the radar shows only in the views from in or on the car (cockpit, hood, bumper). " +
                    "On: in the chase views behind the car too.",
                    "fm4_car_radar_external_views", on: false),
                new("range", "RANGE",
                    "How far around your car the radar reaches; it fades in as a car comes inside 70 % of this.",
                    "fm4_car_radar_range", 20, Low: 10, High: 40, Step: 5, Unit: " m", Format: "0"),
                new("size", "SIZE",
                    "The radar's size on screen.",
                    "fm4_car_radar_size", 0.8, Low: 0.5, High: 2, Step: 0.1, Unit: " x", Format: "0.0"),
                new("opacity", "OPACITY",
                    "How solid the radar is when fully shown.",
                    "fm4_car_radar_opacity", 0.5, Low: 0.3, High: 1, Step: 0.05, Format: "0.00"),
                new("y", "HEIGHT ON SCREEN",
                    "Where the radar's centre sits, from the top of the screen (0) to the bottom (1).",
                    "fm4_car_radar_y", 0.7, Low: 0.1, High: 0.9, Step: 0.05, Format: "0.00"),
            ]),
        new("lens_effects", "LENS EFFECTS",
            "A camera lens in races and replays: an action camera's fisheye, shake and look, " +
            "a soft glow around bright pixels (the sun, glints on cars and glass), and, for those who turn them up, horizontal streaks and a dirty lens. " +
            "Drawn under the HUD; the debug overlay (F3) has the same settings as sliders, saved here. Off: the picture as the game draws it.",
            "fm4_lens_effects",
            [
                new("distortion", "DISTORTION",
                    "An action camera's fisheye: straight lines bend more towards the edges. The corners stay filled. 0 turns it off.",
                    "fm4_lens_distortion", 25, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("fringe", "COLOUR FRINGE",
                    "Red and blue edges towards the corners.",
                    "fm4_lens_fringe", 40, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                ModSetting.Toggle("sharp", "SHARP DISTORTION",
                    "With DLSS or FSR 2, 3 or 4: upscale a little larger than the screen while distorting, so the " +
                    "middle of the picture keeps its detail. Off: a little faster.",
                    "fm4_lens_sharp"),
                new("streaks", "STREAKS",
                    "How bright the horizontal streaks from bright pixels are. 0 turns them off.",
                    "fm4_lens_streaks", 0, Low: 0, High: 200, Step: 10, Unit: " %", Format: "0"),
                new("streak_length", "STREAK LENGTH",
                    "How far the streaks reach, as a share of the screen's width.",
                    "fm4_lens_streak_length", 10, Low: 10, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("streak_threshold", "STREAK THRESHOLD",
                    "How bright a pixel must be to streak. The brightest streak furthest, dimmer ones stay short. " +
                    "Lower: more things streak.",
                    "fm4_lens_streak_threshold", 85, Low: 50, High: 100, Step: 1, Unit: " %", Format: "0"),
                new("glow", "GLOW",
                    "A soft glow around bright pixels, with the streaks. 0 turns it off.",
                    "fm4_lens_glow", 111, Low: 0, High: 200, Step: 10, Unit: " %", Format: "0"),
                new("glow_size", "GLOW SIZE",
                    "How far the glow spreads from a bright pixel.",
                    "fm4_lens_glow_size", 13, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("glow_falloff", "GLOW FALLOFF",
                    "How fast the glow fades. Low: wide and even. High: tight around the bright pixel.",
                    "fm4_lens_glow_falloff", 11, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("dirt", "DIRTY LENS",
                    "How strongly bright pixels light up the dust and smears on the lens. 0 turns it off.",
                    "fm4_lens_dirt", 0, Low: 0, High: 200, Step: 10, Unit: " %", Format: "0"),
                new("dirt_amount", "DIRT AMOUNT",
                    "How much dirt is on the lens.",
                    "fm4_lens_dirt_amount", 100, Low: 0, High: 200, Step: 10, Unit: " %", Format: "0"),
                new("dirt_size", "DIRT SIZE",
                    "How large the dust is.",
                    "fm4_lens_dirt_size", 100, Low: 50, High: 200, Step: 10, Unit: " %", Format: "0"),
                new("shake", "CAMERA SHAKE",
                    "The picture shakes like a camera mounted on the car: more with speed, with a kick over kerbs. 0 turns it off.",
                    "fm4_lens_shake", 50, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("vignette", "DARK CORNERS",
                    "Darkens the picture towards its corners.",
                    "fm4_lens_vignette", 29, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("sharpen", "SHARPENING",
                    "The crisp look of an action camera.",
                    "fm4_lens_sharpen", 0, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("contrast", "CONTRAST",
                    "Stronger contrast and colour, as from an action camera.",
                    "fm4_lens_contrast", 0, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
                new("ghosts", "GHOSTS",
                    "Faint reflections of the bright pixels mirrored through the middle of the screen.",
                    "fm4_lens_ghosts", 0, Low: 0, High: 100, Step: 5, Unit: " %", Format: "0"),
            ]),
        new("head_motion", "HEAD MOTION",
            "The cockpit camera's motion as tuned in its section of the debug overlay (F3, a tab per view, saved).",
            "fm4_head_motion"),
        new("look_around", "LOOK AROUND",
            "The right stick turns the camera about its own pivot, as far as you push it, and never jumps to " +
            "another view. In the cockpit the interior stays: stick down looks back through the car.",
            "fm4_look_around",
            [
                new("lean", "LEAN WHEN LOOKING BACK",
                    "In the cockpit the head leans toward the side you look over: none looking to the side, " +
                    "all of this looking straight back, so you see past the seat.",
                    "fm4_look_around_lean", 0.3, Low: 0, High: 0.6, Step: 0.05, Unit: " m", Format: "0.00"),
            ]),
        new("hud_toggle", "HUD TOGGLE",
            "Lap time and position starts hidden while driving; the right stick's click (or F8) shows and hides it.",
            "fm4_hud_timers_toggle"),
        new("fh2_music", "FORZA HORIZON 2 RADIO",
            "Races play the three FH2 radio stations, copied from your own FH2 disc by the mod's Install-Mod.ps1 " +
            "into the RACE MUSIC FOLDER. The menus always keep FM4's own music. Off: races play FM4's own music " +
            "too; the songs stay installed.",
            "fm4_custom_race_music",
            [
                ModSetting.Toggle("mix", "MIX WITH FM4'S RACE MUSIC",
                    "Off: races play only FH2 songs. On: each new race song comes from FH2 or from FM4's own " +
                    "soundtrack, half and half.", "fm4_custom_music_add"),
            ]),
        new("aspect_ratio", "ASPECT RATIO",
            "The game fills a screen or window of another shape, from 16:10 (Steam Deck) to 32:9, " +
            "instead of a 16:9 picture with bars. Races see more to the sides on wider screens and more " +
            "above and below on taller ones; the HUD and menus keep their proportions at the new edges. " +
            "Off: 16:9 with bars.",
            "fm4_ultrawide"),
        new("tonemap_controls", "TONEMAP CONTROLS",
            "EXPOSURE and CONTRAST at the end of the game's GRAPHICS page (F6).",
            "fm4_tonemap_controls"),
    ];

    public static string SettingKey(ModInfo mod) => "mod_" + mod.Key;

    public static string SettingKey(ModInfo mod, ModSetting setting) => $"mod_{mod.Key}_{setting.Key}";
}

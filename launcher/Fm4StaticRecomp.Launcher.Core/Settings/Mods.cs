// BSD 3-Clause License: see LICENSE in the repository root.
namespace Fm4StaticRecomp.Launcher.Core.Settings;

// A mod built into this game: its launcher.toml key (mod_<Key>), its page text and the game
// option that turns it off. Every mod is on unless the player switches it off; the launcher
// passes --<Option>=false only then, so a game built without the mod never sees the option.
public sealed record ModInfo(string Key, string Title, string Summary, string Option);

public static class Mods
{
    public static readonly IReadOnlyList<ModInfo> All =
    [
        new("ai_reactions", "AI REACTIONS",
            "AI drivers answer your rams and passes with an emoji line, remember you between races and " +
            "hold grudges, rivalries and a reputation. ] in a race shows every driver's state.",
            "fm4_ai_reactions"),
        new("ai_behaviour", "AI DRIVING CHANGES",
            "With AI reactions on: moods, nerves, fatigue, defending, giving places back, blue flags and the " +
            "pack change how the AI drives (pace, aggression, room and torque). Off: reactions only.",
            "fm4_ai_reactions_behaviour"),
        new("ai_steering", "AI BLOCKING AND LETTING BY",
            "With AI driving changes on: a defending driver moves across to block the car behind, and one " +
            "backing down or being lapped moves to the other side to let it by.",
            "fm4_ai_steering"),
        new("head_motion", "HEAD MOTION",
            "The cockpit camera's motion as tuned in the head motion window (backslash, a tab per view, saved).",
            "fm4_head_motion"),
        new("hud_toggle", "HUD TOGGLE",
            "Lap time and position starts hidden while driving; the right stick's click (or F8) shows and hides it.",
            "fm4_hud_timers_toggle"),
        new("tonemap_controls", "TONEMAP CONTROLS",
            "EXPOSURE and CONTRAST at the end of the game's GRAPHICS page (F6), the tonemap window (F9) and " +
            "F10 to compare with the game's own tonemap.",
            "fm4_tonemap_controls"),
    ];

    public static string SettingKey(ModInfo mod) => "mod_" + mod.Key;
}

// BSD 3-Clause License: see LICENSE in the repository root.
using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Shape = Avalonia.Controls.Shapes;
using Avalonia.Layout;
using Avalonia.Media;
using Fm4StaticRecomp.Launcher.Controls;
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher;

// MODS: the mods built into this game, each on by default. A change is saved at once and
// applies from the next PLAY. A mod with settings has SETTINGS at the right of its row, which
// opens them under it; a mod without looks as it always has.
public partial class MainWindow
{
    // The mods whose settings are open, kept while the launcher runs.
    private readonly HashSet<string> _openMods = new();

    private void LoadModsPanel()
    {
        if (_host is not { } host) return;
        ReloadModValues(host);
        ModsBody.Children.Clear();
        ModsBody.Children.Add(new VectorHeading { Text = "MODS", FontSize = 24, Foreground = Brush("LabelBrush") });
        ModsBody.Children.Add(Help("Built into this game and on by default. A change is saved at once and applies the next time you play."));
        var status = new TextBlock { Classes = { "help" }, TextWrapping = TextWrapping.Wrap };

        void Save(string change)
        {
            if (host.GameRunning) status.Text = "The game is running: the change applies the next time you play.";
            try
            {
                host.Settings.Save();
                AppendLog($"Mods: {change}");
            }
            catch (Exception error)
            {
                status.Text = $"Could not save: {error.Message}";
            }
        }

        foreach (var mod in Mods.All)
        {
            if (mod.Options.Count == 0)
            {
                ModsBody.Children.Add(Option(mod.Title, mod.Summary, host.Settings.ModOn(mod), on =>
                {
                    host.Settings.ModsOn[mod.Key] = on;
                    Save($"{mod.Title} {(on ? "on" : "off")}");
                }));
                continue;
            }
            ModsBody.Children.Add(ModWithSettings(host, mod, Save));
        }
        ModsBody.Children.Add(status);
    }

    // What the game saved since (F3). Unreadable for a moment: the values stay as they were.
    private static void ReloadModValues(LauncherHost host)
    {
        try { host.Settings.ReloadModValues(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
    }

    // The mod's checkbox as for any mod, SETTINGS at its right, and its settings under it while
    // open. They are greyed while the mod is off, as the game does not see them then.
    private Control ModWithSettings(LauncherHost host, ModInfo mod, Action<string> save)
    {
        var open = _openMods.Contains(mod.Key);
        var settings = new StackPanel
        {
            Spacing = 14, Margin = new Thickness(30, 6, 0, 10), IsVisible = open, IsEnabled = host.Settings.ModOn(mod),
        };
        var toggle = Option(mod.Title, mod.Summary, host.Settings.ModOn(mod), on =>
        {
            host.Settings.ModsOn[mod.Key] = on;
            settings.IsEnabled = on;
            save($"{mod.Title} {(on ? "on" : "off")}");
        });

        var chevron = new Shape.Path
        {
            Data = Geometry.Parse("M 1,1 L 6,6 L 1,11"), Stroke = Brush("LabelBrush"), StrokeThickness = 2,
            Width = 8, Height = 12, VerticalAlignment = VerticalAlignment.Center,
            RenderTransform = new RotateTransform(open ? 90 : 0),
        };
        var expand = new Button
        {
            Classes = { "link" }, FontSize = 16, Padding = new Thickness(14, 6), VerticalAlignment = VerticalAlignment.Top,
            Content = new StackPanel
            {
                Orientation = Orientation.Horizontal, Spacing = 10,
                Children = { chevron, new TextBlock { Text = "SETTINGS", VerticalAlignment = VerticalAlignment.Center } },
            },
        };
        AutomationProperties.SetName(expand, $"{mod.Title} settings");
        ToolTip.SetTip(expand, open ? "Hide this mod's settings." : "Show this mod's settings.");
        expand.Click += (_, _) =>
        {
            open = !open;
            if (open) _openMods.Add(mod.Key);
            else _openMods.Remove(mod.Key);
            settings.IsVisible = open;
            chevron.RenderTransform = new RotateTransform(open ? 90 : 0);
            ToolTip.SetTip(expand, open ? "Hide this mod's settings." : "Show this mod's settings.");
        };

        var defaults = new Button
        {
            Content = "DEFAULTS", Classes = { "link" }, FontSize = 16, Padding = new Thickness(14, 10),
            HorizontalAlignment = HorizontalAlignment.Left,
        };
        void ShowDefaults() =>
            defaults.IsEnabled = mod.Options.Any(s => !s.IsDefault(host.Settings.ModValue(mod, s)));
        defaults.Click += (_, _) =>
        {
            foreach (var setting in mod.Options) host.Settings.SetModValue(mod, setting, setting.Default);
            save($"{mod.Title} settings back to their defaults");
            LoadModsPanel();
        };

        foreach (var setting in mod.Options)
            settings.Children.Add(ModSettingRow(host, mod, setting, save, ShowDefaults));
        settings.Children.Add(defaults);
        ShowDefaults();

        var head = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        head.Children.Add(toggle);
        Grid.SetColumn(expand, 1);
        head.Children.Add(expand);
        return new StackPanel { Spacing = 0, Children = { head, settings } };
    }

    private Control ModSettingRow(LauncherHost host, ModInfo mod, ModSetting setting, Action<string> save, Action changed)
    {
        var current = host.Settings.ModValue(mod, setting);
        if (setting.IsToggle)
            return Option(setting.Title, setting.Summary, current >= 0.5, on =>
            {
                host.Settings.SetModValue(mod, setting, on ? 1 : 0);
                changed();
                save($"{mod.Title} {setting.Title} {(on ? "on" : "off")}");
            });

        var slider = new Slider
        {
            Minimum = setting.Low, Maximum = setting.High, Value = current, SmallChange = setting.Step,
            LargeChange = setting.Step * 4, IsSnapToTickEnabled = true, TickFrequency = setting.Step, Width = 320,
        };
        var value = new TextBlock
        {
            Text = setting.Label(current), Width = 64, VerticalAlignment = VerticalAlignment.Center,
            Foreground = Brush("ValueBrush"),
        };
        slider.ValueChanged += (_, e) =>
        {
            var chosen = setting.Snap(e.NewValue);
            if (Math.Abs(chosen - host.Settings.ModValue(mod, setting)) < setting.Step / 1000) return;
            value.Text = setting.Label(chosen);
            host.Settings.SetModValue(mod, setting, chosen);
            changed();
            save($"{mod.Title} {setting.Title} {setting.Label(chosen)}");
        };
        AutomationProperties.SetName(slider, setting.Title);
        var defaultNote = $"{setting.Label(setting.Low)} to {setting.Label(setting.High)}, default {setting.Label(setting.Default)}.";
        return new StackPanel
        {
            Spacing = 4,
            Children =
            {
                new TextBlock { Text = setting.Title },
                new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10, Children = { slider, value } },
                Help($"{setting.Summary} {defaultNote}"),
            },
        };
    }
}

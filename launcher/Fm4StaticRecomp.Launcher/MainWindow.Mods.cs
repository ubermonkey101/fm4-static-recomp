// BSD 3-Clause License: see LICENSE in the repository root.
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Fm4StaticRecomp.Launcher.Controls;
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher;

// MODS: the mods built into this game, each on by default. A change is saved at once and
// applies from the next PLAY.
public partial class MainWindow
{
    private void LoadModsPanel()
    {
        if (_host is not { } host) return;
        ModsBody.Children.Clear();
        ModsBody.Children.Add(new VectorHeading { Text = "MODS", FontSize = 24, Foreground = Brush("LabelBrush") });
        ModsBody.Children.Add(Help("Built into this game and on by default. A change is saved at once and applies the next time you play."));
        var status = new TextBlock { Classes = { "help" }, TextWrapping = TextWrapping.Wrap };
        foreach (var mod in Mods.All)
        {
            ModsBody.Children.Add(Option(mod.Title, mod.Summary, host.Settings.ModOn(mod), on =>
            {
                if (host.GameRunning)
                {
                    status.Text = "The game is running: the change applies the next time you play.";
                }
                host.Settings.ModsOn[mod.Key] = on;
                try
                {
                    host.Settings.Save();
                    AppendLog($"Mods: {mod.Title} {(on ? "on" : "off")}");
                }
                catch (Exception error)
                {
                    status.Text = $"Could not save: {error.Message}";
                }
            }));
        }
        ModsBody.Children.Add(status);
    }
}

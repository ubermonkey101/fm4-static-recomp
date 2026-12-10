// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Input;
using Avalonia.Interactivity;

namespace Fm4StaticRecomp.Launcher;

// Gamepad and Enter: once the launcher is READY, A, Start or Enter starts the game straight away.
// The D-pad (or left stick) moves the focus, A presses what has the focus once the pad has moved
// it, and B is Escape (closes a dialog or a drop-down) or, with nothing open, quits the launcher.
// Dialogs answer to the pad too.
public partial class MainWindow
{
    // A press that arrives just as a window comes to the front belongs to whatever was in front
    // before (the game's Quit, say), not to the launcher.
    private static readonly TimeSpan ActivationGrace = TimeSpan.FromMilliseconds(500);

    private Gamepad? _gamepad;
    // Set once the pad has moved the focus: A then presses the focused control instead of PLAY.
    private bool _padNavigated;
    private DateTime _activatedAt;

    private void StartGamepad()
    {
        AddHandler(KeyDownEvent, PlayShortcut_KeyDown, RoutingStrategies.Bubble);
        AddHandler(PointerPressedEvent, (_, _) => _padNavigated = false, RoutingStrategies.Tunnel);
        Activated += (_, _) => _activatedAt = DateTime.UtcNow;
        _gamepad = new Gamepad(line => Avalonia.Threading.Dispatcher.UIThread.Post(() => AppendLog(line)));
        _gamepad.Pressed += OnPadPressed;
        Closed += (_, _) => _gamepad?.Dispose();
    }

    private bool CanPlayNow => _host is not null && !_busy && _mode == Mode.Ready && PrimaryButton.IsEnabled && _capture is null;

    // Enter that nothing else took (a focused button or drop-down takes its own) plays. Never from
    // a text box, where Enter is typing.
    private void PlayShortcut_KeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Handled || e.Key != Key.Enter || e.KeyModifiers != KeyModifiers.None) return;
        if (FocusManager?.GetFocusedElement() is TextBox) return;
        if (!CanPlayNow) return;
        e.Handled = true;
        Play();
    }

    private void Play()
    {
        _padNavigated = false;
        Primary_Click(PrimaryButton, new RoutedEventArgs(Button.ClickEvent, PrimaryButton));
    }

    private void OnPadPressed(PadButton button)
    {
        // Only while a launcher window is in front, and never while a key is being bound.
        if (ActiveWindow() is not { } window || _capture is not null) return;
        if (window == this && DateTime.UtcNow - _activatedAt < ActivationGrace) return;
        var focused = window.FocusManager?.GetFocusedElement();
        switch (button)
        {
            case PadButton.A when window == this && (!_padNavigated || focused is null) && CanPlayNow:
            case PadButton.Start when window == this && CanPlayNow:
                Play();
                break;
            case PadButton.A:
                SendKey(window, focused, Key.Enter);
                break;
            // B backs out: an open drop-down or menu closes first; with nothing to close, B on the
            // main window quits the launcher (closing waits for any setup work to stop, as usual).
            case PadButton.B:
                if (!SendKey(window, focused, Key.Escape) && window == this) Close();
                break;
            case PadButton.Up or PadButton.Down when focused is ComboBox or ComboBoxItem or MenuItem:
                SendKey(window, focused, button == PadButton.Up ? Key.Up : Key.Down);
                break;
            case PadButton.Up or PadButton.Down or PadButton.Left or PadButton.Right:
                MoveFocus(window, focused, button is PadButton.Down or PadButton.Right);
                break;
        }
    }

    // In a gamescope session (Steam Deck's Gaming Mode) the launcher is the only thing on screen
    // but its window may never be told it is active: there, while the game is not running, the
    // newest visible window (a dialog over the main window, else the main window) takes the pad.
    private static readonly bool InGamescope =
        OperatingSystem.IsLinux() && (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("GAMESCOPE_WAYLAND_DISPLAY"))
                                      || Environment.GetEnvironmentVariable("SteamGamepadUI") == "1"
                                      || Environment.GetEnvironmentVariable("SteamDeck") == "1");

    private Window? ActiveWindow()
    {
        if (Application.Current?.ApplicationLifetime is not IClassicDesktopStyleApplicationLifetime desktop) return null;
        if (desktop.Windows.FirstOrDefault(w => w.IsActive) is { } active) return active;
        if (!InGamescope || _host is not { GameRunning: false }) return null;
        return desktop.Windows.LastOrDefault(w => w.IsVisible && w.WindowState != WindowState.Minimized);
    }

    private void MoveFocus(Window window, IInputElement? focused, bool forward)
    {
        // The first move lands on PLAY (or the dialog's first answer) when it can.
        if (focused is null && window == this && PrimaryButton is { IsVisible: true, IsEnabled: true })
        {
            _padNavigated = PrimaryButton.Focus(NavigationMethod.Tab);
            return;
        }
        var from = focused ?? window;
        var direction = forward ? NavigationDirection.Next : NavigationDirection.Previous;
        if (KeyboardNavigationHandler.GetNext(from, direction) is { } next && next.Focus(NavigationMethod.Tab))
            _padNavigated = window == this || _padNavigated;
    }

    // The pad speaks as the keyboard: whatever handles that key on the focused control handles it.
    // True when something took the key.
    private static bool SendKey(Window window, IInputElement? focused, Key key)
    {
        var target = focused as Interactive ?? window;
        var down = new KeyEventArgs { RoutedEvent = KeyDownEvent, Key = key, Source = target };
        target.RaiseEvent(down);
        target.RaiseEvent(new KeyEventArgs { RoutedEvent = KeyUpEvent, Key = key, Source = target });
        return down.Handled;
    }
}

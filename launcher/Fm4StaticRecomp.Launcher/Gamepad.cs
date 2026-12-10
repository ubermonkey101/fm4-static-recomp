// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
using System.Runtime.InteropServices;
using Avalonia.Threading;

namespace Fm4StaticRecomp.Launcher;

/// <summary>The launcher's buttons a pad can press.</summary>
public enum PadButton { A, B, Start, Up, Down, Left, Right }

/// <summary>Polls pads on the UI thread and reports presses, so the launcher can be driven from the
/// sofa: XInput (any of the four slots) on Windows, the kernel's gamepads (evdev, such as Steam
/// Input's virtual pad on a Steam Deck) on Linux. Only a press that starts after the previous poll
/// counts: A still held from the game's own Quit does not press PLAY again. The D-pad and the left
/// stick repeat while held. Elsewhere it never reports anything.</summary>
public sealed class Gamepad : IDisposable
{
    private static readonly TimeSpan Interval = TimeSpan.FromMilliseconds(33);
    // An empty slot is slow to ask (XInput searches for the device), so it is asked rarely.
    private static readonly TimeSpan EmptySlotRetry = TimeSpan.FromSeconds(2);
    private static readonly TimeSpan RepeatDelay = TimeSpan.FromMilliseconds(400);
    private static readonly TimeSpan RepeatEvery = TimeSpan.FromMilliseconds(140);
    private const short StickThreshold = 16000;

    private const ushort DpadUp = 0x0001, DpadDown = 0x0002, DpadLeft = 0x0004, DpadRight = 0x0008;
    private const ushort StartMask = 0x0010, AMask = 0x1000, BMask = 0x2000;

    private readonly DispatcherTimer? _timer;
    private readonly HashSet<PadButton> _down = [];
    private readonly DateTime[] _emptyUntil = new DateTime[4];
    private PadButton? _repeating;
    private DateTime _repeatAt;
    private bool _available = OperatingSystem.IsWindows() || OperatingSystem.IsLinux();
    private readonly LinuxPads? _linux;

    public event Action<PadButton>? Pressed;

    /// <param name="log">Where the Linux reader says which pads it found (the launcher's log).</param>
    public Gamepad(Action<string>? log = null)
    {
        if (!_available) return;
        if (OperatingSystem.IsLinux()) _linux = new LinuxPads(log);
        // The first poll only learns what is held now; nothing counts as pressed yet.
        _down.UnionWith(Poll());
        _timer = new DispatcherTimer(Interval, DispatcherPriority.Input, (_, _) => Tick());
        _timer.Start();
    }

    private void Tick()
    {
        if (!_available) return;
        var now = DateTime.UtcNow;
        var down = Poll();
        foreach (var button in down)
        {
            if (_down.Contains(button)) continue;
            if (IsDirection(button))
            {
                _repeating = button;
                _repeatAt = now + RepeatDelay;
            }
            Pressed?.Invoke(button);
        }
        if (_repeating is { } held)
        {
            if (!down.Contains(held)) _repeating = null;
            else if (now >= _repeatAt)
            {
                _repeatAt = now + RepeatEvery;
                Pressed?.Invoke(held);
            }
        }
        _down.Clear();
        _down.UnionWith(down);
    }

    private static bool IsDirection(PadButton button) => button is PadButton.Up or PadButton.Down or PadButton.Left or PadButton.Right;

    // What is held on any connected pad.
    private HashSet<PadButton> Poll()
    {
        if (_linux is not null) return _linux.Poll();
        var down = new HashSet<PadButton>();
        var now = DateTime.UtcNow;
        for (uint slot = 0; slot < 4; slot++)
        {
            if (now < _emptyUntil[slot]) continue;
            XInputState state;
            uint result;
            try
            {
                result = GetState(slot, out state);
            }
            catch (Exception error) when (error is DllNotFoundException or EntryPointNotFoundException)
            {
                _available = false;
                _timer?.Stop();
                return down;
            }
            if (result != 0)
            {
                _emptyUntil[slot] = now + EmptySlotRetry;
                continue;
            }
            var pad = state.Gamepad;
            var buttons = pad.Buttons;
            if ((buttons & AMask) != 0) down.Add(PadButton.A);
            if ((buttons & BMask) != 0) down.Add(PadButton.B);
            if ((buttons & StartMask) != 0) down.Add(PadButton.Start);
            if ((buttons & DpadUp) != 0 || pad.ThumbLY > StickThreshold) down.Add(PadButton.Up);
            if ((buttons & DpadDown) != 0 || pad.ThumbLY < -StickThreshold) down.Add(PadButton.Down);
            if ((buttons & DpadLeft) != 0 || pad.ThumbLX < -StickThreshold) down.Add(PadButton.Left);
            if ((buttons & DpadRight) != 0 || pad.ThumbLX > StickThreshold) down.Add(PadButton.Right);
        }
        return down;
    }

    // XInput 1.4 ships with Windows 8 and later; 9.1.0 is in every Windows since Vista.
    private static bool _useLegacy;

    private static uint GetState(uint slot, out XInputState state)
    {
        if (!_useLegacy)
        {
            try { return XInputGetState14(slot, out state); }
            catch (DllNotFoundException) { _useLegacy = true; }
        }
        return XInputGetState910(slot, out state);
    }

    [DllImport("xinput1_4.dll", EntryPoint = "XInputGetState")]
    private static extern uint XInputGetState14(uint userIndex, out XInputState state);

    [DllImport("xinput9_1_0.dll", EntryPoint = "XInputGetState")]
    private static extern uint XInputGetState910(uint userIndex, out XInputState state);

    [StructLayout(LayoutKind.Sequential)]
    private struct XInputState
    {
        public uint PacketNumber;
        public XInputGamepad Gamepad;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct XInputGamepad
    {
        public ushort Buttons;
        public byte LeftTrigger;
        public byte RightTrigger;
        public short ThumbLX;
        public short ThumbLY;
        public short ThumbRX;
        public short ThumbRY;
    }

    public void Dispose()
    {
        _available = false;
        _timer?.Stop();
        _linux?.Dispose();
    }
}

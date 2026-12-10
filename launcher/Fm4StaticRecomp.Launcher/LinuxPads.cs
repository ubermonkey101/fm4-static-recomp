// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
using System.Globalization;
using System.Runtime.InteropServices;

namespace Fm4StaticRecomp.Launcher;

/// <summary>The gamepads the Linux kernel knows (evdev, /dev/input/event*), read for
/// <see cref="Gamepad"/>: any device with a south face button and a stick or D-pad axis counts, such as Steam Input's
/// virtual "X-Box 360 pad" that Steam gives a game it starts on a Steam Deck. Each poll asks the
/// kernel what is held now (the key and axis state), so no events are read or queued. Devices are
/// looked for every two seconds; one that goes away is dropped. A device Steam asks games to leave
/// alone (SDL_GAMECONTROLLER_IGNORE_DEVICES, the Deck's own controller while Steam Input stands in
/// for it) is skipped, as SDL does for the game.</summary>
internal sealed class LinuxPads : IDisposable
{
    private static readonly TimeSpan ScanEvery = TimeSpan.FromSeconds(2);
    private const double StickThreshold = 0.5;

    // linux/input-event-codes.h
    private const int EvKey = 0x01, EvAbs = 0x03;
    private const int BtnSouth = 0x130, BtnEast = 0x131, BtnStart = 0x13B;
    private const int BtnDpadUp = 0x220, BtnDpadDown = 0x221, BtnDpadLeft = 0x222, BtnDpadRight = 0x223;
    private const int AbsX = 0x00, AbsY = 0x01, AbsHat0X = 0x10, AbsHat0Y = 0x11;
    private const int KeyBytes = 0x300 / 8;   // KEY_MAX + 1 bits
    private const int AbsBytes = 0x40 / 8;    // ABS_MAX + 1 bits

    private const int ReadOnly = 0, NonBlocking = 0x800, CloseOnExec = 0x80000;
    private const int NoDevice = 19;          // ENODEV: the device was unplugged

    private sealed class Pad
    {
        public required string Path;
        public required int Fd;
        public required string Name;
        public required bool HasStick;
        public required bool HasHat;
    }

    private readonly Dictionary<string, Pad> _pads = [];
    private readonly HashSet<(ushort Vendor, ushort Product)> _ignored = ParseDeviceList("SDL_GAMECONTROLLER_IGNORE_DEVICES");
    private readonly HashSet<(ushort Vendor, ushort Product)> _only = ParseDeviceList("SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT");
    private readonly Action<string>? _log;
    private DateTime _nextScan = DateTime.MinValue;
    private bool _loggedNone;

    public LinuxPads(Action<string>? log) => _log = log;

    public HashSet<PadButton> Poll()
    {
        var now = DateTime.UtcNow;
        if (now >= _nextScan)
        {
            _nextScan = now + ScanEvery;
            Scan();
        }
        var down = new HashSet<PadButton>();
        foreach (var pad in _pads.Values.ToList())
        {
            if (!Read(pad, down))
            {
                Log($"gamepad went away: {pad.Name} ({pad.Path})");
                Close(pad);
            }
        }
        return down;
    }

    private void Scan()
    {
        string[] nodes;
        try { nodes = Directory.GetFiles("/dev/input", "event*"); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return; }
        foreach (var path in nodes)
        {
            if (_pads.ContainsKey(path)) continue;
            var fd = open(path, ReadOnly | NonBlocking | CloseOnExec);
            if (fd < 0) continue;
            var keep = false;
            try
            {
                var keys = new byte[KeyBytes];
                if (ioctl(fd, Ioc(2, 0x20 + EvKey, KeyBytes), keys) < 0 || !Bit(keys, BtnSouth)) continue;
                var id = new byte[8];
                ushort vendor = 0, product = 0;
                if (ioctl(fd, Ioc(2, 0x02, 8), id) >= 0)
                {
                    vendor = BitConverter.ToUInt16(id, 2);
                    product = BitConverter.ToUInt16(id, 4);
                }
                var name = Name(fd);
                if (_ignored.Contains((vendor, product)) || (_only.Count > 0 && !_only.Contains((vendor, product))))
                {
                    if (_skipped.Add(path))
                        Log($"gamepad left to Steam Input: {name} ({path}, {vendor:x4}:{product:x4})");
                    continue;
                }
                var abs = new byte[AbsBytes];
                var hasAbs = ioctl(fd, Ioc(2, 0x20 + EvAbs, AbsBytes), abs) >= 0;
                var hasStick = hasAbs && Bit(abs, AbsX) && Bit(abs, AbsY);
                var hasHat = hasAbs && Bit(abs, AbsHat0X) && Bit(abs, AbsHat0Y);
                // A virtual keyboard can claim every key code, the pad's buttons too: a pad also
                // has a stick or a D-pad axis.
                if (!hasStick && !hasHat) continue;
                _pads[path] = new Pad
                {
                    Path = path,
                    Fd = fd,
                    Name = name,
                    HasStick = hasStick,
                    HasHat = hasHat,
                };
                keep = true;
                _loggedNone = false;
                Log($"gamepad: {name} ({path}, {vendor:x4}:{product:x4})");
            }
            finally
            {
                if (!keep) close(fd);
            }
        }
        if (_pads.Count == 0 && !_loggedNone)
        {
            _loggedNone = true;
            Log("no gamepad found in /dev/input yet");
        }
    }

    private readonly HashSet<string> _skipped = [];

    // What the pad holds now; false once the device is gone.
    private static bool Read(Pad pad, HashSet<PadButton> down)
    {
        var keys = new byte[KeyBytes];
        if (ioctl(pad.Fd, Ioc(2, 0x18, KeyBytes), keys) < 0)
            return Marshal.GetLastWin32Error() != NoDevice;
        if (Bit(keys, BtnSouth)) down.Add(PadButton.A);
        if (Bit(keys, BtnEast)) down.Add(PadButton.B);
        if (Bit(keys, BtnStart)) down.Add(PadButton.Start);
        if (Bit(keys, BtnDpadUp)) down.Add(PadButton.Up);
        if (Bit(keys, BtnDpadDown)) down.Add(PadButton.Down);
        if (Bit(keys, BtnDpadLeft)) down.Add(PadButton.Left);
        if (Bit(keys, BtnDpadRight)) down.Add(PadButton.Right);
        if (pad.HasHat)
        {
            var x = Axis(pad.Fd, AbsHat0X);
            var y = Axis(pad.Fd, AbsHat0Y);
            if (x < -StickThreshold) down.Add(PadButton.Left);
            if (x > StickThreshold) down.Add(PadButton.Right);
            if (y < -StickThreshold) down.Add(PadButton.Up);     // evdev's y grows downward
            if (y > StickThreshold) down.Add(PadButton.Down);
        }
        if (pad.HasStick)
        {
            var x = Axis(pad.Fd, AbsX);
            var y = Axis(pad.Fd, AbsY);
            if (x < -StickThreshold) down.Add(PadButton.Left);
            if (x > StickThreshold) down.Add(PadButton.Right);
            if (y < -StickThreshold) down.Add(PadButton.Up);
            if (y > StickThreshold) down.Add(PadButton.Down);
        }
        return true;
    }

    // An axis from -1 to 1 about the middle of its range (0 when it cannot be read).
    private static double Axis(int fd, int axis)
    {
        var info = new int[6];  // struct input_absinfo: value, minimum, maximum, fuzz, flat, resolution
        if (ioctl(fd, Ioc(2, 0x40 + axis, 24), info) < 0) return 0;
        double min = info[1], max = info[2];
        if (max <= min) return 0;
        var middle = (min + max) / 2;
        return (info[0] - middle) / ((max - min) / 2);
    }

    private static string Name(int fd)
    {
        var name = new byte[256];
        var length = ioctl(fd, Ioc(2, 0x06, name.Length), name);
        if (length <= 0) return "unnamed";
        return System.Text.Encoding.UTF8.GetString(name, 0, Array.IndexOf(name, (byte)0) is var end and >= 0 ? end : length);
    }

    private static bool Bit(byte[] bits, int index) => index / 8 < bits.Length && (bits[index / 8] & (1 << (index % 8))) != 0;

    // _IOC(direction, 'E', number, size) from asm-generic/ioctl.h; direction 2 is _IOC_READ.
    private static ulong Ioc(uint direction, int number, int size) =>
        ((ulong)direction << 30) | ((ulong)(uint)size << 16) | ((ulong)'E' << 8) | (ulong)(uint)number;

    // "0x28de/0x1205,0x28de/0x1142": the vendor/product pairs Steam names for SDL.
    private static HashSet<(ushort, ushort)> ParseDeviceList(string variable)
    {
        var set = new HashSet<(ushort, ushort)>();
        var value = Environment.GetEnvironmentVariable(variable);
        if (string.IsNullOrWhiteSpace(value)) return set;
        foreach (var item in value.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var parts = item.Split('/');
            if (parts.Length == 2 && TryHex(parts[0], out var vendor) && TryHex(parts[1], out var product))
                set.Add((vendor, product));
        }
        return set;
    }

    private static bool TryHex(string text, out ushort value)
    {
        text = text.Trim();
        if (text.StartsWith("0x", StringComparison.OrdinalIgnoreCase)) text = text[2..];
        return ushort.TryParse(text, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out value);
    }

    private void Log(string text) => _log?.Invoke($"Gamepad: {text}");

    private void Close(Pad pad)
    {
        close(pad.Fd);
        _pads.Remove(pad.Path);
    }

    public void Dispose()
    {
        foreach (var pad in _pads.Values.ToList()) Close(pad);
    }

    [DllImport("libc", SetLastError = true)]
    private static extern int open([MarshalAs(UnmanagedType.LPUTF8Str)] string path, int flags);

    [DllImport("libc", SetLastError = true)]
    private static extern int close(int fd);

    [DllImport("libc", SetLastError = true)]
    private static extern int ioctl(int fd, ulong request, byte[] argument);

    [DllImport("libc", SetLastError = true)]
    private static extern int ioctl(int fd, ulong request, int[] argument);
}

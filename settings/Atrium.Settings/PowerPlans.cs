using System.Runtime.InteropServices;

namespace Atrium.Settings;

// One power plan this machine has, as Windows lists it.
internal sealed record PowerPlan(string Guid, string Name, bool Active);

// The power plans Windows has on this machine, read through powrprof so a vendor's own plan (AMD's,
// Intel's, a tuning suite's) is offered like any other. Nothing is hard-coded: the list is whatever
// the user actually has, and the one they pick is the one applied.
internal static class PowerPlans
{
    private const uint AccessScheme = 16; // ACCESS_SCHEME

    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern uint PowerEnumerate(IntPtr rootPowerKey, IntPtr schemeGuid, IntPtr subGroup,
        uint accessFlags, uint index, byte[] buffer, ref uint bufferSize);

    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern uint PowerReadFriendlyName(IntPtr rootPowerKey, ref Guid schemeGuid, IntPtr subGroup,
        IntPtr name, byte[] buffer, ref uint bufferSize);

    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern uint PowerGetActiveScheme(IntPtr userRootPowerKey, out IntPtr activePolicyGuid);

    public static List<PowerPlan> All()
    {
        var plans = new List<PowerPlan>();
        string active = ActiveGuid();

        for (uint index = 0; index < 256; index++)
        {
            byte[] buffer = new byte[16];
            uint size = (uint)buffer.Length;
            if (PowerEnumerate(IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, AccessScheme, index, buffer, ref size) != 0)
                break;
            if (size < 16)
                continue;

            Guid guid = new(buffer);
            string text = guid.ToString("B");
            plans.Add(new PowerPlan(text, FriendlyName(guid) ?? text,
                string.Equals(text, active, StringComparison.OrdinalIgnoreCase)));
        }
        return plans;
    }

    private static string? FriendlyName(Guid guid)
    {
        byte[] buffer = new byte[1024];
        uint size = (uint)buffer.Length;
        if (PowerReadFriendlyName(IntPtr.Zero, ref guid, IntPtr.Zero, IntPtr.Zero, buffer, ref size) != 0 || size < 2)
            return null;
        string name = System.Text.Encoding.Unicode.GetString(buffer, 0, (int)Math.Min(size, (uint)buffer.Length)).TrimEnd('\0');
        return string.IsNullOrWhiteSpace(name) ? null : name;
    }

    public static string ActiveGuid()
    {
        if (PowerGetActiveScheme(IntPtr.Zero, out IntPtr raw) != 0 || raw == IntPtr.Zero)
            return "";
        try
        {
            return Marshal.PtrToStructure<Guid>(raw).ToString("B");
        }
        finally
        {
            Marshal.FreeHGlobal(raw);
        }
    }
}

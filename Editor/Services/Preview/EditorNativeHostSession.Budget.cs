using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Services.Preview;

/// <summary>The budget group of the last decision: Run totals and limits (ulong.MaxValue = unlimited).</summary>
public sealed record NativeBudgetGroup(string Name, ulong[] Used, ulong[] Limits, uint Hidden, uint Stopped);

/// <summary>
/// #233: what the budget made of the measured instance in the last frame, with the world's and the groups' totals.
/// State 0 Run, 1 Hidden, 2 Stopped; Reason 0 none, 1..3 world effects / CPU particles / GPU slots, 4..6 the group's.
/// </summary>
public sealed record NativeBudgetSnapshot(uint State, uint Reason, int Priority, ulong[] Costs, ulong[] WorldUsed,
    ulong[] WorldLimits, uint Tier, IReadOnlyList<NativeBudgetGroup> Groups);

// #233 budget and significance (docs/design/quality-lod.md §8.3): the Statistics card can measure the effect inside a
// native effect world that carries a runtime profile's budget, so it shows what the budget makes of one instance of it.
public sealed partial class EditorNativeHostSession
{
    private ulong _world;
    private ulong _budgetProfile;
    private readonly WorldFrame[] _worldFrames = new WorldFrame[1];

    /// <summary>From now on the session advances through an effect world with this profile's budget (.lfxprofile text).</summary>
    public void UseBudgetProfile(string profileText)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_budgetProfile != 0) throw new InvalidOperationException("The session already uses a budget profile.");
        var text = Encoding.UTF8.GetBytes(profileText);
        var error = new byte[512];
        var parsed = Fn<ParseProfile>("libera_runtime_profile_parse")(text, (uint)text.Length, out var profile, error, (uint)error.Length);
        if (parsed != 0)
            throw new InvalidDataException("The runtime profile is not valid: " + Encoding.UTF8.GetString(error).TrimEnd('\0'));
        _budgetProfile = profile;
        if (_world == 0) UseEffectWorld(); // #271: or the cost measurement's world, made before
        Check(Fn<SetProfileBudget>("libera_effect_world_set_profile_budget")(_world, profile));
    }

    /// <summary>The instance's budget state and the totals of the last decision (null without a budget profile).</summary>
    public NativeBudgetSnapshot? ReadBudget()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_budgetProfile == 0) return null;
        Check(Fn<HostBudget>("libera_spawnable_host_budget")(_handle, out var report));
        Check(Fn<WorldUsage>("libera_effect_world_budget_usage")(_world, out var usage));
        Check(Fn<WorldGroups>("libera_effect_world_budget_groups")(_world, out var count, out var tier));
        var groups = new List<NativeBudgetGroup>();
        for (var index = 0u; index < count; ++index)
        {
            Check(Fn<GroupUsage>("libera_effect_world_budget_group_usage")(_world, index, out var group));
            var name = group.Name is null ? "" : Encoding.UTF8.GetString(group.Name).TrimEnd('\0');
            groups.Add(new(name, [group.Used0, group.Used1, group.Used2], [group.Limit0, group.Limit1, group.Limit2],
                group.Hidden, group.Stopped));
        }
        return new(report.State, report.Reason, report.Priority, [report.Cost0, report.Cost1, report.Cost2],
            [usage.Used0, usage.Used1, usage.Used2], [usage.Limit0, usage.Limit1, usage.Limit2], tier, groups);
    }

    // One frame through the world (the host is its only member); the frame's own result like the host's advance.
    private int AdvanceThroughWorld(double time, double delta, bool allSteps)
    {
        var frames = _worldFrames;
        frames[0] = new WorldFrame { Host = _handle, Time = time, Delta = delta, Flags = allSteps ? 1u : 0u };
        var result = Fn<AdvanceWorld>("libera_effect_world_advance")(_world, frames, 1, delta);
        return result != 0 ? result : frames[0].Result;
    }

    private void ReleaseBudget()
    {
        if (_world != 0)
        {
            var world = _world;
            _world = 0;
            Check(Fn<ReleaseHandle>("libera_effect_world_release")(world));
        }
        ReleaseWorkerThreads(); // #271: after the world that used them
        if (_budgetProfile != 0)
        {
            var profile = _budgetProfile;
            _budgetProfile = 0;
            Check(Fn<ReleaseHandle>("libera_runtime_profile_release")(profile));
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BudgetReportData
    {
        public uint State, Reason;
        public int Priority;
        public uint Reserved;
        public double Distance, Since;
        public ulong Serial, Cost0, Cost1, Cost2;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BudgetUsageData
    {
        public ulong Used0, Used1, Used2, Limit0, Limit1, Limit2;
        public uint Hidden, Stopped;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BudgetGroupData
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 72)] public byte[] Name;
        public ulong Used0, Used1, Used2, Limit0, Limit1, Limit2;
        public uint Hidden, Stopped;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct WorldFrame
    {
        public ulong Host;
        public double Time, Delta;
        public int Result;
        public uint Flags; // LIBERA_FRAME_*
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ParseProfile(byte[] text, uint length, out ulong profile, byte[] error, uint errorCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int CreateWorld(uint maxHosts, ulong workerThreads, out ulong world); // #251: 0 = one thread
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetProfileBudget(ulong world, ulong profile);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int AdvanceWorld(ulong world, [In, Out] WorldFrame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int HostBudget(ulong host, out BudgetReportData report);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int WorldUsage(ulong world, out BudgetUsageData usage);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int WorldGroups(ulong world, out uint groups, out uint tier);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int GroupUsage(ulong world, uint index, out BudgetGroupData usage);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReleaseHandle(ulong handle);
}

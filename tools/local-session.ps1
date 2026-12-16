if (-not ("ProximaLocalSession" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

public sealed class ProximaLocalSession : IDisposable
{
    const uint KillOnJobClose = 0x2000;
    const uint CreateSuspended = 0x4;
    const uint CreateUnicodeEnvironment = 0x400;
    const uint StartfUseStdHandles = 0x100;
    const int ErrorAlreadyExists = 183;
    IntPtr job, gameJob, serviceJob;

    [StructLayout(LayoutKind.Sequential)]
    struct BasicLimits {
        public long ProcessTime, JobTime;
        public uint Flags;
        public UIntPtr MinWorkingSet, MaxWorkingSet;
        public uint ActiveProcesses;
        public UIntPtr Affinity;
        public uint PriorityClass, SchedulingClass;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct IoCounters {
        public ulong ReadOperations, WriteOperations, OtherOperations, ReadBytes, WriteBytes, OtherBytes;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct ExtendedLimits {
        public BasicLimits Basic;
        public IoCounters Io;
        public UIntPtr ProcessMemory, JobMemory, PeakProcessMemory, PeakJobMemory;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct BasicAccounting {
        public long UserTime, KernelTime, PeriodUserTime, PeriodKernelTime;
        public uint PageFaults, TotalProcesses, ActiveProcesses, TerminatedProcesses;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct StartupInfo {
        public int Size;
        public string Reserved, Desktop, Title;
        public int X, Y, XSize, YSize, XCount, YCount, FillAttribute, Flags;
        public short ShowWindow, Reserved2;
        public IntPtr ReservedPtr, StdInput, StdOutput, StdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct ProcessInformation {
        public IntPtr Process, Thread;
        public uint ProcessId, ThreadId;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct SecurityAttributes {
        public int Length;
        public IntPtr Descriptor;
        [MarshalAs(UnmanagedType.Bool)] public bool InheritHandle;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateJobObject(IntPtr attributes, string name);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool SetInformationJobObject(IntPtr job, int informationClass, ref ExtendedLimits limits, uint length);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool QueryInformationJobObject(IntPtr job, int informationClass, out BasicAccounting accounting,
        uint length, IntPtr returnedLength);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool TerminateJobObject(IntPtr job, uint exitCode);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcess(string application, StringBuilder command, IntPtr processAttributes,
        IntPtr threadAttributes, bool inheritHandles, uint flags, IntPtr environment, string directory,
        ref StartupInfo startup, out ProcessInformation process);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateFile(string path, uint access, uint share, ref SecurityAttributes attributes,
        uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern uint ResumeThread(IntPtr thread);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool TerminateProcess(IntPtr process, uint exitCode);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool CloseHandle(IntPtr handle);

    static Exception Error(string message) { return new Win32Exception(Marshal.GetLastWin32Error(), message); }
    static void Close(ref IntPtr handle) {
        if (handle != IntPtr.Zero && handle != new IntPtr(-1)) CloseHandle(handle);
        handle = IntPtr.Zero;
    }
    static string Quote(string value) {
        var result = new StringBuilder("\"");
        int slashes = 0;
        foreach (char c in value) {
            if (c == '\\') { slashes++; continue; }
            if (c == '"') result.Append('\\', slashes * 2 + 1);
            else result.Append('\\', slashes);
            result.Append(c);
            slashes = 0;
        }
        result.Append('\\', slashes * 2);
        return result.Append('"').ToString();
    }

    public ProximaLocalSession() {
        job = CreateJobObject(IntPtr.Zero, @"Global\ProximaLocalGameSession");
        if (job == IntPtr.Zero) throw Error("Cannot create local-session job.");
        if (Marshal.GetLastWin32Error() == ErrorAlreadyExists) {
            Close(ref job);
            throw new InvalidOperationException("A previous local-session job still exists; refusing takeover.");
        }
        var limits = new ExtendedLimits();
        limits.Basic.Flags = KillOnJobClose;
        if (!SetInformationJobObject(job, 9, ref limits, (uint)Marshal.SizeOf(typeof(ExtendedLimits)))) {
            var error = Error("Cannot configure local-session job.");
            Close(ref job);
            throw error;
        }
        gameJob = CreateJobObject(IntPtr.Zero, null);
        if (gameJob == IntPtr.Zero) {
            var error = Error("Cannot create local game process-tree job.");
            Close(ref job);
            throw error;
        }
        if (!SetInformationJobObject(gameJob, 9, ref limits, (uint)Marshal.SizeOf(typeof(ExtendedLimits)))) {
            var error = Error("Cannot configure local game process-tree job.");
            Close(ref gameJob);
            Close(ref job);
            throw error;
        }
        serviceJob = CreateJobObject(IntPtr.Zero, null);
        if (serviceJob == IntPtr.Zero) {
            var error = Error("Cannot create local service process-tree job.");
            Close(ref gameJob);
            Close(ref job);
            throw error;
        }
        if (!SetInformationJobObject(serviceJob, 9, ref limits, (uint)Marshal.SizeOf(typeof(ExtendedLimits)))) {
            var error = Error("Cannot configure local service process-tree job.");
            Close(ref serviceJob);
            Close(ref gameJob);
            Close(ref job);
            throw error;
        }
    }

    public Process Start(string executable, string[] arguments, string directory, string stdout, string stderr, int scope) {
        if (job == IntPtr.Zero) throw new ObjectDisposedException("ProximaLocalSession");
        if (scope < 0 || scope > 2) throw new ArgumentOutOfRangeException("scope");
        bool redirect = !string.IsNullOrEmpty(stdout) && !string.IsNullOrEmpty(stderr);
        if (string.IsNullOrEmpty(stdout) != string.IsNullOrEmpty(stderr)) throw new ArgumentException("Both log paths are required.");
        var startup = new StartupInfo();
        startup.Size = Marshal.SizeOf(typeof(StartupInfo));
        var security = new SecurityAttributes { Length = Marshal.SizeOf(typeof(SecurityAttributes)), InheritHandle = true };
        IntPtr input = IntPtr.Zero, output = IntPtr.Zero, errorOutput = IntPtr.Zero;
        var info = new ProcessInformation();
        bool started = false, resumed = false;
        try {
            if (redirect) {
                input = CreateFile("NUL", 0x80000000, 3, ref security, 3, 0, IntPtr.Zero);
                if (input == new IntPtr(-1)) throw Error("Cannot open service input.");
                output = CreateFile(stdout, 0x40000000, 3, ref security, 2, 0, IntPtr.Zero);
                if (output == new IntPtr(-1)) throw Error("Cannot open service output log.");
                errorOutput = CreateFile(stderr, 0x40000000, 3, ref security, 2, 0, IntPtr.Zero);
                if (errorOutput == new IntPtr(-1)) throw Error("Cannot open service error log.");
                startup.Flags = (int)StartfUseStdHandles;
                startup.StdInput = input;
                startup.StdOutput = output;
                startup.StdError = errorOutput;
            }
            var command = new StringBuilder(Quote(executable));
            foreach (string argument in arguments) command.Append(' ').Append(Quote(argument));
            if (!CreateProcess(executable, command, IntPtr.Zero, IntPtr.Zero, redirect,
                CreateSuspended | CreateUnicodeEnvironment, IntPtr.Zero, directory, ref startup, out info))
                throw Error("Cannot create local-session process.");
            started = true;
            if (!AssignProcessToJobObject(job, info.Process))
                throw Error("Cannot assign suspended process to the local-session job.");
            if (scope == 2 && !AssignProcessToJobObject(gameJob, info.Process))
                throw Error("Cannot assign suspended process to the game process-tree job.");
            if (scope == 1 && !AssignProcessToJobObject(serviceJob, info.Process))
                throw Error("Cannot assign suspended process to the service process-tree job.");
            var process = Process.GetProcessById((int)info.ProcessId);
            // Open and pin the managed SafeProcessHandle before resuming so WaitForExit/ExitCode work reliably.
            IntPtr pinnedHandle = process.Handle;
            if (pinnedHandle == IntPtr.Zero)
                throw Error("Cannot open managed handle for local-session process.");
            if (ResumeThread(info.Thread) == UInt32.MaxValue)
                throw Error("Cannot resume local-session process.");
            resumed = true;
            return process;
        } finally {
            if (started && !resumed) TerminateProcess(info.Process, 1);
            Close(ref info.Thread);
            Close(ref info.Process);
            Close(ref input);
            Close(ref output);
            Close(ref errorOutput);
        }
    }

    public bool GameHasProcesses() {
        if (gameJob == IntPtr.Zero) throw new ObjectDisposedException("ProximaLocalSession");
        BasicAccounting accounting;
        if (!QueryInformationJobObject(gameJob, 1, out accounting,
            (uint)Marshal.SizeOf(typeof(BasicAccounting)), IntPtr.Zero))
            throw Error("Cannot inspect the game process tree.");
        return accounting.ActiveProcesses != 0;
    }

    public void TerminateChildren() {
        if (gameJob == IntPtr.Zero || serviceJob == IntPtr.Zero) throw new ObjectDisposedException("ProximaLocalSession");
        if (!TerminateJobObject(gameJob, 1)) throw Error("Cannot terminate game process tree.");
        if (!TerminateJobObject(serviceJob, 1)) throw Error("Cannot terminate service process tree.");
    }

    public bool ChildrenHaveProcesses() {
        if (gameJob == IntPtr.Zero || serviceJob == IntPtr.Zero) throw new ObjectDisposedException("ProximaLocalSession");
        BasicAccounting game, service;
        if (!QueryInformationJobObject(gameJob, 1, out game, (uint)Marshal.SizeOf(typeof(BasicAccounting)), IntPtr.Zero) ||
            !QueryInformationJobObject(serviceJob, 1, out service, (uint)Marshal.SizeOf(typeof(BasicAccounting)), IntPtr.Zero))
            throw Error("Cannot inspect local process trees.");
        return game.ActiveProcesses != 0 || service.ActiveProcesses != 0;
    }

    public void Dispose() { Close(ref serviceJob); Close(ref gameJob); Close(ref job); }
}
'@
}

function New-ProximaLocalSession([string] $StateDirectory) {
    $lock = $null
    try {
        $lockPath = Join-Path $StateDirectory "local-session.lock"
        $lock = [IO.File]::Open($lockPath, [IO.FileMode]::OpenOrCreate,
            [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        $job = [ProximaLocalSession]::new()
        return [pscustomobject]@{ Lock = $lock; Job = $job }
    } catch {
        if ($lock) { $lock.Dispose() }
        throw
    }
}

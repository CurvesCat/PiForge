using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using LibreHardwareMonitor.Hardware;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace PiForge;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        // Single instance. A freshly elevated launch can retire stale ones,
        // which a non-elevated shell cannot do. Orphaned engines from a
        // crashed host are retired too, otherwise an endless run outlives us.
        foreach (var name in new[] { "PiForge", "pi_engine" })
        {
            foreach (var p in Process.GetProcessesByName(name))
            {
                if (p.Id == Environment.ProcessId) continue;
                try { p.Kill(entireProcessTree: true); } catch { /* best effort */ }
            }
        }
        ApplicationConfiguration.Initialize();
        Application.Run(new MainForm(ParseAutoRun(args)));
    }

    /// <summary>--run &lt;digits&gt; starts a computation once the surface is ready;
    /// useful for unattended verification and for recording a run.</summary>
    private static long? ParseAutoRun(string[] args)
    {
        for (var i = 0; i < args.Length - 1; i++)
            if (args[i] == "--run" && long.TryParse(args[i + 1], out var digits)) return digits;
        return null;
    }

    /// <summary>Bridge diagnostics. The host runs elevated and headless from
    /// the operator's point of view, so exceptions are written where they can
    /// actually be read instead of vanishing into a discarded task.</summary>
    internal static void Log(string message)
    {
        try
        {
            var dir = Path.Combine(Path.GetTempPath(), "piforge");
            Directory.CreateDirectory(dir);
            File.AppendAllText(Path.Combine(dir, "bridge.log"),
                DateTime.Now.ToString("HH:mm:ss.fff") + " " + message + Environment.NewLine);
        }
        catch { /* diagnostics must never break the instrument */ }
    }
}

/// <summary>Frameless host window carrying the WebView2 instrument surface.</summary>
public sealed class MainForm : Form
{
    private readonly WebView2 _web = new();
    private readonly EngineRunner _engine = new();
    private readonly SensorPoller _sensors = new();
    private readonly long? _autoRun;
    private readonly Bridge _bridge;

    /// <summary>Creates the instrument window. <paramref name="autoRun"/> is
    /// the digit count from <c>--run</c>, or null to open idle.</summary>
    public MainForm(long? autoRun)
    {
        _autoRun = autoRun;
        _bridge = new Bridge(this, _engine, _sensors);
        Text = "PiForge";
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.CenterScreen;
        Size = new Size(1440, 900);
        MinimumSize = new Size(960, 640);
        BackColor = Color.FromArgb(14, 16, 19);
        _web.Dock = DockStyle.Fill;
        Controls.Add(_web);
        Load += async (_, _) => await InitAsync();
    }

    protected override CreateParams CreateParams
    {
        get
        {
            // DWM only rounds windows it treats as overlapped, so the sizing
            // style is required for the rounded silhouette. The ~7px invisible
            // resize margin it adds is folded back into the client area in
            // WndProc (WM_NCCALCSIZE), otherwise window-region captures pick
            // up the desktop behind it as a stray coloured band. No maximize
            // box: a maximized borderless window with a folded frame clips at
            // the screen edges, and the instrument is a fixed desk device.
            var cp = base.CreateParams;
            cp.Style |= 0x00040000 /* WS_SIZEBOX */ | 0x00020000 /* WS_MINIMIZEBOX */;
            return cp;
        }
    }

    protected override void WndProc(ref Message m)
    {
        const int WM_NCCALCSIZE = 0x0083;
        if (m.Msg == WM_NCCALCSIZE && m.WParam != IntPtr.Zero)
        {
            // Keep the whole window as client area: the visible surface reaches
            // the rounded silhouette edge, no transparent frame margin. DWM
            // still rounds because the sizing style is present.
            m.Result = IntPtr.Zero;
            return;
        }
        base.WndProc(ref m);
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        ApplyDwmSilhouette();
    }

    protected override void OnShown(EventArgs e)
    {
        base.OnShown(e);
        // Some builds only honour the preferences once the window is on
        // screen, so re-assert them here; a square silhouette or a stray
        // frame hairline reads as unfinished.
        ApplyDwmSilhouette();
    }

    private void ApplyDwmSilhouette()
    {
        // 20 = DWMWA_USE_IMMERSIVE_DARK_MODE, 33 = DWMWA_WINDOW_CORNER_PREFERENCE
        // (2 = ROUND), 34 = DWMWA_BORDER_COLOR (0xFFFFFFFE = NONE). The border
        // DWM paints for a resizable window is a light hairline around a dark
        // UI; the silhouette keeps its rounding without it.
        try
        {
            int dark = 1;
            NativeMethods.DwmSetWindowAttribute(Handle, 20, ref dark, 4);
            int round = 2;
            NativeMethods.DwmSetWindowAttribute(Handle, 33, ref round, 4);
            int noBorder = unchecked((int)0xFFFFFFFE);
            NativeMethods.DwmSetWindowAttribute(Handle, 34, ref noBorder, 4);
        }
        catch { /* older OS builds lack these attributes */ }
    }

    private static string FindUiDir()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        while (dir != null)
        {
            var candidate = Path.Combine(dir.FullName, "ui", "index.html");
            if (File.Exists(candidate)) return Path.Combine(dir.FullName, "ui");
            dir = dir.Parent;
        }
        return Path.Combine(AppContext.BaseDirectory, "ui");
    }

    private async Task InitAsync()
    {
        var userData = Path.Combine(Path.GetTempPath(), "piforge-webview2");
        var env = await CoreWebView2Environment.CreateAsync(userDataFolder: userData);
        await _web.EnsureCoreWebView2Async(env);

        var settings = _web.CoreWebView2.Settings;
        settings.AreDefaultContextMenusEnabled = false;
        settings.IsStatusBarEnabled = false;
        // The host runs elevated. DevTools would hand anyone at the keyboard a
        // console with bridge access, and an unrestricted address space would
        // let the surface browse the network with those privileges. Both stay
        // closed; the instrument only ever renders its own local bundle.
        settings.AreDevToolsEnabled = false;
        _web.CoreWebView2.NavigationStarting += (_, e) =>
        {
            if (!e.Uri.StartsWith("file://", StringComparison.OrdinalIgnoreCase))
                e.Cancel = true;
        };

        // Page -> host travels as postMessage; host -> page as pushed events.
        // No COM host objects, so no marshalling failure modes.
        _web.CoreWebView2.WebMessageReceived += OnWebMessage;
        _engine.LineReceived += Forward;
        _web.CoreWebView2.NavigationCompleted += async (_, _) =>
        {
            FlushPending();
            Push(System.Text.Json.JsonSerializer.Serialize(await _bridge.probe()));
            var ok = await _engine.SelfTest();
            Push("{\"t\":\"selftest_result\",\"pass\":" + (ok ? "true" : "false") + "}");
        };

        var sensorTimer = new System.Windows.Forms.Timer { Interval = 1000 };
        sensorTimer.Tick += (_, _) =>
            Push(System.Text.Json.JsonSerializer.Serialize(_sensors.Cached));
        sensorTimer.Start();

        _engine.BootCal(Environment.ProcessorCount);
        var uiDir = FindUiDir();
        if (!File.Exists(Path.Combine(uiDir, "index.html")))
        {
            // A single-file exe copied away from its bundle would otherwise
            // open onto a blank webview. Say what is missing, in words.
            MessageBox.Show(this,
                "PiForge cannot find its interface files. Keep this executable " +
                "inside the PiForge folder (next to the ui and build " +
                "directories), or run it from a release bundle that contains them.",
                "PiForge", MessageBoxButtons.OK, MessageBoxIcon.Error);
            Close();
            return;
        }
        var url = new Uri(Path.Combine(uiDir, "index.html")).AbsoluteUri;
        if (_autoRun is long digits) url += "?autorun=" + digits.ToString();
        _web.CoreWebView2.Navigate(url);
    }

    private void OnWebMessage(object? sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        try
        {
            using var doc = System.Text.Json.JsonDocument.Parse(e.TryGetWebMessageAsString());
            var root = doc.RootElement;
            switch (root.GetProperty("cmd").GetString())
            {
                case "run":
                    _engine.Run(root.GetProperty("digits").GetInt64(),
                        root.GetProperty("algo").GetString() ?? "chudnovsky",
                        root.GetProperty("threads").GetInt32(),
                        root.TryGetProperty("endless", out var endless) && endless.GetBoolean());
                    break;
                case "race":
                    _engine.Race(Math.Clamp(root.GetProperty("digits").GetInt64(), 1, 1_000_000_000L));
                    break;
                case "abort":
                    _engine.Kill();
                    Push("{\"t\":\"cancelled\"}");
                    break;
                case "export":
                    Push("{\"t\":\"log\",\"level\":\"info\",\"ms\":0,\"msg\":\"" +
                         JsonEscape(t_export()) + "\"}");
                    break;
                case "minimize":
                    BeginInvoke(new Action(() => WindowState = FormWindowState.Minimized));
                    break;
                case "close":
                    BeginInvoke(new Action(Close));
                    break;
                case "drag":
                    BeginInvoke(new Action(BeginDrag));
                    break;
            }
        }
        catch (Exception ex) { Program.Log("webmessage failed: " + ex.Message); }
    }

    private string t_export() => _engine.Export(Path.Combine(Path.GetTempPath(), "piforge"));

    private void Push(string json) => Forward(json);

    private static string JsonEscape(string s) => s.Replace("\\", "\\\\").Replace("\"", "\\\"");

    private void Forward(string json)
    {
        // Engine stdout arrives on a threadpool thread. Touching CoreWebView2
        // off the UI thread throws and would take the whole host down, so even
        // the null check lives inside the marshalled callback.
        try
        {
            if (_web.InvokeRequired) _web.BeginInvoke(new Action(() => Deliver(json)));
            else Deliver(json);
        }
        catch { /* telemetry must never crash the instrument */ }
    }

    private readonly Queue<string> _pending = new();
    private readonly object _pendingGate = new();
    private bool _pageReady;

    private void Deliver(string json)
    {
        if (!_pageReady)
        {
            // Boot calibration starts before the page exists; hold its lines
            // and replay them in order once the surface is live, or the
            // ceremony silently loses its opening act.
            lock (_pendingGate) { if (_pending.Count < 4096) _pending.Enqueue(json); }
            return;
        }
        try
        {
            if (_web.CoreWebView2 is not null)
                _ = _web.CoreWebView2.ExecuteScriptAsync("window.onEngineEvent(" + json + ");");
        }
        catch { /* disposed mid-flight */ }
    }

    private void FlushPending()
    {
        _pageReady = true;
        string[] backlog;
        lock (_pendingGate) { backlog = _pending.ToArray(); _pending.Clear(); }
        foreach (var j in backlog) Deliver(j);
    }

    internal void BeginDrag()
    {
        NativeMethods.ReleaseCapture();
        NativeMethods.SendMessage(Handle, 0x00A1 /* WM_NCLBUTTONDOWN */, (IntPtr)0x0002 /* HTCAPTION */, IntPtr.Zero);
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        _engine.Kill();
        _sensors.Dispose();
        base.OnFormClosing(e);
    }

    private static class NativeMethods
    {
        [DllImport("dwmapi.dll")]
        public static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int data, int size);

        [DllImport("user32.dll")]
        public static extern bool ReleaseCapture();

        [DllImport("user32.dll")]
        public static extern IntPtr SendMessage(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);
    }
}

/// <summary>Owns the native engine process and forwards its NDJSON stdout.</summary>
public sealed class EngineRunner
{
    private Process? _process;
    private readonly StringBuilder _digits = new();
    private StreamWriter? _digitSink;
    private string? _digitSinkPath;
    // Lines from a superseded process are dropped in the handlers: Kill()
    // cannot retract callbacks already queued on the threadpool.
    private int _runGeneration;

    /// <summary>Raised once per NDJSON stdout line, on a threadpool thread.
    /// Subscribers must marshal before touching UI objects.</summary>
    public event Action<string>? LineReceived;

    /// <summary>Absolute path of the engine binary, resolved at construction
    /// by walking up from the exe until build/pi_engine.exe is found.</summary>
    public string EnginePath { get; } = Resolve();

    /// <summary>Digit expansion of the last non-endless run. Endless runs keep
    /// theirs on disk (see <see cref="Export"/>) and leave this empty.</summary>
    public string LastDigits => _digits.ToString();

    private static string Resolve()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        while (dir != null)
        {
            var candidate = Path.Combine(dir.FullName, "build", "pi_engine.exe");
            if (File.Exists(candidate)) return candidate;
            dir = dir.Parent;
        }
        return Path.Combine(AppContext.BaseDirectory, "pi_engine.exe");
    }

    /// <summary>Terminates the current engine (whole tree) and closes the
    /// digit sink. Safe to call when nothing runs. Bumps the run generation so
    /// callbacks already queued from the dead process are discarded.</summary>
    public void Kill()
    {
        Interlocked.Increment(ref _runGeneration);
        try { if (_process is { HasExited: false }) _process.Kill(entireProcessTree: true); } catch { }
        CloseSink();
    }

    private void CloseSink()
    {
        try { _digitSink?.Dispose(); } catch { }
        _digitSink = null;
    }

    /// <summary>Runs the engine's dual-algorithm correctness gate as a
    /// separate short-lived process. True only on an explicit pass record.</summary>
    public Task<bool> SelfTest() =>
        RunCapture(new[] { "--selftest" }, line => line.Contains("\"pass\":true", StringComparison.Ordinal));

    /// <summary>Starts a computation, replacing any run in flight.
    /// Endless mode streams the expansion to %TEMP%\piforge\pi-endless.txt
    /// instead of holding it in memory; BBP takes <paramref name="digits"/>
    /// as the hex extraction position rather than a digit count.</summary>
    public void Run(long digits, string algo, int threads, bool endless)
    {
        Kill();
        _digits.Clear();
        CloseSink();
        if (endless)
        {
            // Endless mode resolves far more digits than memory can hold as a
            // single string, so the expansion is streamed straight to disk.
            var dir = Path.Combine(Path.GetTempPath(), "piforge");
            Directory.CreateDirectory(dir);
            _digitSink = new StreamWriter(Path.Combine(dir, "pi-endless.txt"), false, new UTF8Encoding(false))
            {
                AutoFlush = true,
            };
            _digitSinkPath = Path.Combine(dir, "pi-endless.txt");
        }
        var args = new List<string> { "--algo", algo, "--threads", threads.ToString() };
        // BBP extracts at a position, not a digit count; sending --digits
        // would leave the engine on its default and the readout stale.
        if (algo == "bbp") args.AddRange(new[] { "--position", digits.ToString() });
        else args.AddRange(new[] { "--digits", digits.ToString(), "--verify", "--emit-digits" });
        if (endless && algo != "bbp") args.Add("--endless");
        Start(args.ToArray());
    }

    /// <summary>Starts the three-algorithm race at the given digit target.
    /// Machin runs at an engine-side cap; lanes disclose their real widths in
    /// the race_lane records so the chart cannot imply a fair contest.</summary>
    public void Race(long digits)
    {
        Kill();
        Start(new[] { "--race", digits.ToString(), "--threads", Environment.ProcessorCount.ToString() });
    }

    /// <summary>Runs the engine's real self-check and throughput calibration,
    /// whose output drives the boot ceremony.</summary>
    public void BootCal(int threads)
    {
        Kill();
        Start(new[] { "--bootcal", "--threads", threads.ToString() });
    }

    private void Start(string[] args)
    {
        var gen = Interlocked.Increment(ref _runGeneration);
        var info = new ProcessStartInfo(EnginePath)
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            CreateNoWindow = true,
            StandardOutputEncoding = Encoding.UTF8,
        };
        foreach (var a in args) info.ArgumentList.Add(a);

        _process = Process.Start(info);
        Program.Log("engine start path=" + EnginePath + " proc=" + (_process?.Id.ToString() ?? "null"));
        if (_process is null)
        {
            LineReceived?.Invoke("{\"t\":\"error\",\"msg\":\"failed to start engine\"}");
            return;
        }
        var proc = _process;
        // A crashed engine must not leave the instrument sitting on
        // "computing" forever: 0 is a clean done, 130 a cancellation,
        // anything else is a mid-run death the page has to hear about.
        proc.EnableRaisingEvents = true;
        proc.Exited += (_, _) =>
        {
            if (gen != Volatile.Read(ref _runGeneration)) return;
            int code;
            try { code = proc.ExitCode; } catch { return; }
            if (code != 0 && code != 130)
                LineReceived?.Invoke("{\"t\":\"error\",\"msg\":\"engine exited unexpectedly, code " + code + "\"}");
        };
        _process.OutputDataReceived += (_, e) =>
        {
            if (gen != Volatile.Read(ref _runGeneration)) return;
            if (string.IsNullOrWhiteSpace(e.Data)) return;
            try
            {
                AccumulateDigits(e.Data);
                LineReceived?.Invoke(e.Data);
            }
            catch
            {
                // A dead pipe or an exhausted heap must not take the host
                // down with the threadpool thread that happened to read it.
            }
        };
        _process.BeginOutputReadLine();
    }

    private void AccumulateDigits(string line)
    {
        // Bulk digit chunks only. Endless runs also emit "sdigits" spigot
        // fragments interleaved with the ladder output; appending those to
        // the expansion would silently corrupt the exported file.
        if (!line.StartsWith("{\"t\":\"digits\"", StringComparison.Ordinal)) return;
        const string marker = "\"data\":\"";
        var i = line.IndexOf(marker, StringComparison.Ordinal);
        if (i < 0) return;
        var start = i + marker.Length;
        var end = line.IndexOf('"', start);
        if (end <= start) return;
        var chunk = line.Substring(start, end - start);
        // In endless mode the expansion is streamed to disk; keeping a second
        // full copy in a StringBuilder would spend a gigabyte of RAM on a
        // string nobody reads.
        if (_digitSink is null) _digits.Append(chunk);
        _digitSink?.Write(chunk);
    }

    private static async Task<bool> RunCapture(string[] args, Func<string, bool> ok)
    {
        try
        {
            var info = new ProcessStartInfo(Resolve())
            {
                UseShellExecute = false,
                RedirectStandardOutput = true,
                CreateNoWindow = true,
            };
            foreach (var a in args) info.ArgumentList.Add(a);
            using var p = Process.Start(info);
            if (p is null) return false;
            var good = false;
            // ReadLineAsync to null instead of EndOfStream: the property blocks
            // synchronously and CA2024 rightly flags it inside async code.
            while (await p.StandardOutput.ReadLineAsync() is { } line)
            {
                if (ok(line)) good = true;
            }
            await p.WaitForExitAsync();
            return good && p.ExitCode == 0;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>Writes the finished expansion to root\exports and returns the
    /// file path. An endless run returns its live disk sink instead — there is
    /// no in-memory copy to write.</summary>
    public string Export(string root)
    {
        // An endless run never fills _digits — its expansion lives on disk.
        // Exporting "3." plus an empty buffer would be a lie about a file.
        if (_digits.Length == 0 && _digitSinkPath is not null && File.Exists(_digitSinkPath))
            return _digitSinkPath;
        var dir = Path.Combine(root, "exports");
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, "pi-" + _digits.Length.ToString() + "-digits.txt");
        File.WriteAllText(path, "3." + _digits);
        return path;
    }
}

/// <summary>One sensor snapshot, marshalled to the page under these names.
/// Property names are deliberately lowercase: they are serialized verbatim
/// into the telemetry JSON and are the page's wire contract, not C# style.</summary>
public sealed class SensorSample
{
    public string t { get; init; } = "sensors";
    public bool available { get; init; }
    public List<double> cores { get; init; } = new();
    public double? cpuTempC { get; init; }
    public double? cpuTotal { get; init; }
    public string? gpu { get; init; }
    public double? gpuLoad { get; init; }
    public double? gpuTempC { get; init; }
    public double? memUsedGb { get; init; }
}

/// <summary>Polls LibreHardwareMonitor on a background timer and serves the
/// UI from a cache. First hardware enumeration can take seconds, so a bridge
/// call must never block on it.</summary>
public sealed class SensorPoller : IDisposable
{
    private readonly Computer _computer = new();
    private readonly System.Threading.Timer _timer;
    private volatile SensorSample _cache = new() { available = false };
    private System.Diagnostics.PerformanceCounter?[]? _coreCounters;

    private System.Diagnostics.PerformanceCounter?[] CoreCounters()
    {
        if (_coreCounters is null)
        {
            _coreCounters = new System.Diagnostics.PerformanceCounter?[Environment.ProcessorCount];
            for (var i = 0; i < _coreCounters.Length; i++)
            {
                try
                {
                    _coreCounters[i] = new System.Diagnostics.PerformanceCounter(
                        "Processor", "% Processor Time", i.ToString(), true);
                }
                catch { _coreCounters[i] = null; }
            }
        }
        return _coreCounters;
    }

    public bool Available { get; private set; }
    public string? GpuName { get; private set; }
    public SensorSample Cached => _cache;

    public SensorPoller()
    {
        try
        {
            _computer.IsCpuEnabled = true;
            _computer.IsGpuEnabled = true;
            _computer.IsMemoryEnabled = true;
            _computer.Open();
            Available = _computer.Hardware.Any();
        }
        catch
        {
            Available = false;
        }
        _timer = new System.Threading.Timer(_ => Refresh(), null, 0, 1000);
    }

    private void Refresh()
    {
        var cores = new List<double>();
        double? cpuTemp = null, gpuLoad = null, gpuTemp = null, memUsed = null;
        if (Available)
        {
            try
            {
                foreach (var hw in _computer.Hardware)
                {
                    hw.Update();
                    switch (hw.HardwareType)
                    {
                        case HardwareType.Cpu:
                            foreach (var s in hw.Sensors)
                            {
                                if (s.SensorType == SensorType.Load && s.Name.StartsWith("Core #", StringComparison.Ordinal) && s.Value.HasValue)
                                    cores.Add(s.Value.Value);
                                if (s.SensorType == SensorType.Temperature && s.Value.HasValue &&
                                    (s.Name == "Core Average" || s.Name == "CPU Package"))
                                    cpuTemp = s.Value.Value;
                            }
                            break;
                        case HardwareType.GpuNvidia:
                        case HardwareType.GpuAmd:
                        case HardwareType.GpuIntel:
                            GpuName ??= hw.Name;
                            foreach (var s in hw.Sensors)
                            {
                                if (s.Name != "GPU Core" || !s.Value.HasValue) continue;
                                if (s.SensorType == SensorType.Load) gpuLoad = s.Value.Value;
                                if (s.SensorType == SensorType.Temperature) gpuTemp = s.Value.Value;
                            }
                            break;
                        case HardwareType.Memory:
                            foreach (var s in hw.Sensors)
                                if (s.SensorType == SensorType.Data && s.Name == "Memory Used" && s.Value.HasValue)
                                    memUsed = s.Value.Value;
                            break;
                    }
                }
            }
            catch { /* a sensor failing must never take the instrument down */ }
        }
        if (cores.Count == 0)
        {
            // Some platforms expose no per-core load through LibreHardwareMonitor
            // without its kernel driver. Performance counters need no elevation
            // and keep the heatmap honest instead of empty.
            foreach (var c in CoreCounters())
            {
                if (c is null) { cores.Add(0); continue; }
                try { cores.Add(c.NextValue()); } catch { cores.Add(0); }
            }
        }
        if (cores.Count == 0)
            cores = Enumerable.Repeat(0d, Environment.ProcessorCount).ToList();

        _cache = new SensorSample
        {
            available = Available,
            cores = cores,
            cpuTotal = cores.Count > 0 ? cores.Average() : null,
            cpuTempC = cpuTemp,
            gpu = GpuName,
            gpuLoad = gpuLoad,
            gpuTempC = gpuTemp,
            memUsedGb = memUsed,
        };
    }

    public void Dispose()
    {
        try { _timer.Dispose(); _computer.Close(); } catch { }
    }
}

/// <summary>Facade over host capabilities (probe, run, race, abort, export).
/// The page reaches these through the postMessage switch in
/// <see cref="MainForm.OnWebMessage"/>, not through COM: host-object injection
/// failed with 0x80070490 on this WebView2 build, so the ComVisible attributes
/// are vestigial and kept only as documentation of that abandoned path.</summary>
[ClassInterface(ClassInterfaceType.AutoDual)]
[ComVisible(true)]
public sealed class Bridge
{
    private readonly MainForm _form;
    private readonly EngineRunner _engine;
    private readonly SensorPoller _sensors;

    public Bridge(MainForm form, EngineRunner engine, SensorPoller sensors)
    {
        _form = form;
        _engine = engine;
        _sensors = sensors;
    }

    public Task<object> probe()
    {
        string cpu = "unknown";
        double ramGb = 0;
        try
        {
            using var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(
                @"HARDWARE\DESCRIPTION\System\CentralProcessor\0");
            cpu = (key?.GetValue("ProcessorNameString") as string ?? "unknown").Trim();
        }
        catch { }
        try { ramGb = GC.GetGCMemoryInfo().TotalAvailableMemoryBytes / 1073741824.0; } catch { }
        return Task.FromResult<object>(new
        {
            t = "hostinfo",
            cpu,
            cores = Math.Max(1, Environment.ProcessorCount / 2),
            threads = Environment.ProcessorCount,
            ramGb = Math.Round(ramGb, 1),
            gpu = _sensors.GpuName ?? "n/a",
            gmp = "6.3.0",
            engine = Path.GetFileName(_engine.EnginePath),
        });
    }

    public Task<bool> selftest() => _engine.SelfTest();
    public Task<object> sensors() => Task.FromResult<object>(_sensors.Cached);
    public void run(long digits, string algo, int threads, bool endless)
    {
        Program.Log("bridge.run digits=" + digits + " algo=" + algo + " threads=" + threads + " endless=" + endless);
        try
        {
            _engine.Run(digits, algo, threads, endless);
            Program.Log("bridge.run dispatched");
        }
        catch (Exception ex)
        {
            Program.Log("bridge.run threw: " + ex);
            throw;
        }
    }
    public void race(long digits) => _engine.Race(digits);
    public void abort() => _engine.Kill();

    public Task<string> exportDigits()
    {
        var root = Path.Combine(Path.GetTempPath(), "piforge");
        return Task.FromResult(_engine.Export(root));
    }

    public void minimize() => _form.BeginInvoke(new Action(() => _form.WindowState = FormWindowState.Minimized));
    public void close() => _form.BeginInvoke(new Action(_form.Close));
    public void startDrag() => _form.BeginInvoke(new Action(_form.BeginDrag));
}

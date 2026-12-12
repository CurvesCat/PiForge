using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using LibreHardwareMonitor.Hardware;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace PiForge;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        ApplicationConfiguration.Initialize();
        Application.Run(new MainForm());
    }
}

/// <summary>Frameless host window carrying the WebView2 instrument surface.</summary>
public sealed class MainForm : Form
{
    private readonly WebView2 _web = new();
    private readonly EngineRunner _engine = new();
    private readonly SensorPoller _sensors = new();

    public MainForm()
    {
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

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        // Rounded corners on Windows 11; DWM_WINDOW_CORNER_PREFERENCE = ROUND (2).
        try { NativeMethods.DwmSetWindowCornerPreference(Handle, 2); } catch { /* older OS */ }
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
        settings.AreDevToolsEnabled = true;

        _web.CoreWebView2.AddHostObjectToScript("piforge", new Bridge(this, _engine, _sensors));
        _engine.LineReceived += Forward;
        _web.CoreWebView2.NavigationCompleted += async (_, _) =>
        {
            await _web.CoreWebView2.ExecuteScriptAsync(
                "if (window.chrome && window.chrome.webview) { window.piforge = window.chrome.webview.hostObjects.async.piforge; }");
        };
        _web.CoreWebView2.Navigate(new Uri(Path.Combine(FindUiDir(), "index.html")).AbsoluteUri);
    }

    private void Forward(string json)
    {
        if (_web.CoreWebView2 is null) return;
        _ = _web.CoreWebView2.ExecuteScriptAsync("window.onEngineEvent(" + json + ");");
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
        public static extern int DwmSetWindowCornerPreference(IntPtr hwnd, int preference);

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

    public event Action<string>? LineReceived;
    public string EnginePath { get; } = Resolve();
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

    public void Kill()
    {
        try { if (_process is { HasExited: false }) _process.Kill(entireProcessTree: true); } catch { }
    }

    public Task<bool> SelfTest() =>
        RunCapture(new[] { "--selftest" }, line => line.Contains("\"pass\":true", StringComparison.Ordinal));

    public void Run(long digits, string algo, int threads)
    {
        Kill();
        _digits.Clear();
        Start(new[]
        {
            "--algo", algo, "--digits", digits.ToString(),
            "--threads", threads.ToString(), "--verify", "--emit-digits",
        });
    }

    public void Race(long digits)
    {
        Kill();
        Start(new[] { "--race", digits.ToString(), "--threads", Environment.ProcessorCount.ToString() });
    }

    private void Start(string[] args)
    {
        var info = new ProcessStartInfo(EnginePath)
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            CreateNoWindow = true,
            StandardOutputEncoding = Encoding.UTF8,
        };
        foreach (var a in args) info.ArgumentList.Add(a);

        _process = Process.Start(info);
        if (_process is null)
        {
            LineReceived?.Invoke("{\"t\":\"error\",\"msg\":\"failed to start engine\"}");
            return;
        }
        _process.OutputDataReceived += (_, e) =>
        {
            if (string.IsNullOrWhiteSpace(e.Data)) return;
            var line = e.Data;
            AccumulateDigits(line);
            LineReceived?.Invoke(line);
        };
        _process.BeginOutputReadLine();
    }

    private void AccumulateDigits(string line)
    {
        const string marker = "\"data\":\"";
        var i = line.IndexOf(marker, StringComparison.Ordinal);
        if (i < 0) return;
        var start = i + marker.Length;
        var end = line.IndexOf('"', start);
        if (end > start) _digits.Append(line, start, end - start);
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
            while (!p.StandardOutput.EndOfStream)
            {
                var line = await p.StandardOutput.ReadLineAsync();
                if (line is not null && ok(line)) good = true;
            }
            await p.WaitForExitAsync();
            return good && p.ExitCode == 0;
        }
        catch
        {
            return false;
        }
    }

    public string Export(string root)
    {
        var dir = Path.Combine(root, "exports");
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, "pi-" + _digits.Length.ToString() + "-digits.txt");
        File.WriteAllText(path, "3." + _digits);
        return path;
    }
}

/// <summary>Polls LibreHardwareMonitor for per-core load, temperatures and GPU state.</summary>
public sealed class SensorPoller : IDisposable
{
    private readonly Computer _computer = new();
    public bool Available { get; private set; }
    public string? GpuName { get; private set; }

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
    }

    public object Sample()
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
            cores = Enumerable.Repeat(0d, Environment.ProcessorCount).ToList();

        return new
        {
            available = Available,
            cores,
            cpuTempC = cpuTemp,
            gpu = GpuName,
            gpuLoad,
            gpuTempC = gpuTemp,
            memUsedGb = memUsed,
        };
    }

    public void Dispose()
    {
        try { _computer.Close(); } catch { }
    }
}

/// <summary>The object the instrument page talks to.</summary>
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
    public Task<object> sensors() => Task.FromResult(_sensors.Sample());
    public void run(long digits, string algo, int threads) => _engine.Run(digits, algo, threads);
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

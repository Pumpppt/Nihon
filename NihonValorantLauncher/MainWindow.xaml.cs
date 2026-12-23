using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Windows;
using Microsoft.Win32;

namespace NihonValorantLauncher;

public partial class MainWindow : Window
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(2) };
    private readonly string _configPath;

    private sealed class LauncherConfig
    {
        public string ExePath { get; set; } = @"C:\Users\6ril95\Downloads\VALORANT_04\ShooterGame\Binaries\Win64\VALORANT-Win64-Shipping.exe";
        public string DllPath { get; set; } = "";
        public string AuthToken { get; set; } = "i9zHG2UFEHJxKrzWfgwQ7w";
        public string RemotingPort { get; set; } = "8888";
        public string Patchline { get; set; } = "live";
        public string GameName { get; set; } = "Nihon";
        public string TagLine { get; set; } = "0001";
        public string Subject { get; set; } = "f364fe90-de87-5962-bfcd-e1babb170e0a";
        public string BackendUrl { get; set; } = "http://127.0.0.1:5595";
        public bool InjectDll { get; set; } = true;
        public bool AutoStartBackend { get; set; } = true;
    }

    public MainWindow()
    {
        InitializeComponent();
        _configPath = Path.Combine(AppContext.BaseDirectory, "valorant_launcher.json");
        LoadConfig();
    }

    private void LoadConfig()
    {
        var cfg = new LauncherConfig();
        try
        {
            if (File.Exists(_configPath))
            {
                var loaded = JsonSerializer.Deserialize<LauncherConfig>(File.ReadAllText(_configPath));
                if (loaded is not null)
                    cfg = loaded;
            }
        }
        catch { }

        if (string.IsNullOrWhiteSpace(cfg.DllPath) || !File.Exists(cfg.DllPath))
            cfg.DllPath = FindClientDll() ?? "";

        ExePathBox.Text = cfg.ExePath;
        DllPathBox.Text = cfg.DllPath;
        AuthTokenBox.Text = cfg.AuthToken;
        RemotingPortBox.Text = cfg.RemotingPort;
        PatchlineBox.Text = cfg.Patchline;
        GameNameBox.Text = string.IsNullOrWhiteSpace(cfg.GameName) ? "Nihon" : cfg.GameName;
        TagLineBox.Text = string.IsNullOrWhiteSpace(cfg.TagLine) ? "0001" : cfg.TagLine;
        SubjectBox.Text = cfg.Subject;
        BackendUrlBox.Text = cfg.BackendUrl;
        InjectDllCheck.IsChecked = cfg.InjectDll;
        AutoStartBackendCheck.IsChecked = cfg.AutoStartBackend;
    }

    private void SaveConfig()
    {
        var cfg = new LauncherConfig
        {
            ExePath = ExePathBox.Text.Trim(),
            DllPath = DllPathBox.Text.Trim(),
            AuthToken = AuthTokenBox.Text.Trim(),
            RemotingPort = RemotingPortBox.Text.Trim(),
            Patchline = PatchlineBox.Text.Trim(),
            GameName = GameNameBox.Text.Trim(),
            TagLine = TagLineBox.Text.Trim().TrimStart('#'),
            Subject = SubjectBox.Text.Trim(),
            BackendUrl = BackendUrlBox.Text.Trim().TrimEnd('/'),
            InjectDll = InjectDllCheck.IsChecked == true,
            AutoStartBackend = AutoStartBackendCheck.IsChecked == true,
        };
        try
        {
            var json = JsonSerializer.Serialize(cfg, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(_configPath, json);
        }
        catch { }
    }

    private void BrowseExe_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Title = "Select VALORANT-Win64-Shipping.exe",
            Filter = "VALORANT Executable (VALORANT-Win64-Shipping.exe)|VALORANT-Win64-Shipping.exe|Executables (*.exe)|*.exe",
            CheckFileExists = true
        };
        if (File.Exists(ExePathBox.Text))
            dlg.InitialDirectory = Path.GetDirectoryName(ExePathBox.Text);

        if (dlg.ShowDialog() == true)
        {
            ExePathBox.Text = dlg.FileName;
            SaveConfig();
        }
    }

    private void BrowseDll_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Title = "Select NihonClient.dll",
            Filter = "Nihon DLL (NihonClient.dll;Nihon.dll)|NihonClient.dll;Nihon.dll|DLL Files (*.dll)|*.dll",
            CheckFileExists = true
        };
        if (File.Exists(DllPathBox.Text))
            dlg.InitialDirectory = Path.GetDirectoryName(DllPathBox.Text);

        if (dlg.ShowDialog() == true)
        {
            DllPathBox.Text = dlg.FileName;
            SaveConfig();
        }
    }

    private void OpenDashboard_Click(object sender, RoutedEventArgs e)
    {
        var url = BackendUrlBox.Text.Trim().TrimEnd('/');
        if (string.IsNullOrEmpty(url))
            url = "http://127.0.0.1:5595";
        try
        {
            Process.Start(new ProcessStartInfo(url + "/") { UseShellExecute = true });
        }
        catch (Exception ex)
        {
            SetStatus($"Failed to open dashboard: {ex.Message}");
        }
    }

    private async void Launch_Click(object sender, RoutedEventArgs e)
    {
        SaveConfig();

        var exePath = ExePathBox.Text.Trim();
        var dllPath = DllPathBox.Text.Trim();
        var authToken = AuthTokenBox.Text.Trim();
        var remotingPort = RemotingPortBox.Text.Trim();
        var patchline = PatchlineBox.Text.Trim();
        var gameName = GameNameBox.Text.Trim();
        var tagLine = TagLineBox.Text.Trim().TrimStart('#');
        var subject = SubjectBox.Text.Trim();
        var backendUrl = BackendUrlBox.Text.Trim().TrimEnd('/');

        if (string.IsNullOrEmpty(exePath) || !File.Exists(exePath))
        {
            MessageBox.Show("Please select a valid VALORANT-Win64-Shipping.exe path.", "Nihon VALORANT Launcher",
                            MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        if (string.IsNullOrEmpty(authToken))
            authToken = "i9zHG2UFEHJxKrzWfgwQ7w";
        if (string.IsNullOrEmpty(remotingPort))
            remotingPort = "8888";
        if (string.IsNullOrEmpty(patchline))
            patchline = "live";
        if (string.IsNullOrEmpty(gameName))
            gameName = "Nihon";
        if (string.IsNullOrEmpty(tagLine))
            tagLine = "0001";
        if (string.IsNullOrEmpty(subject))
            subject = "f364fe90-de87-5962-bfcd-e1babb170e0a";
        if (string.IsNullOrEmpty(backendUrl))
            backendUrl = "http://127.0.0.1:5595";

        bool isLocalBackend = backendUrl.Contains("127.0.0.1", StringComparison.OrdinalIgnoreCase) ||
                              backendUrl.Contains("localhost", StringComparison.OrdinalIgnoreCase);

        LaunchBtn.IsEnabled = false;
        try
        {
            bool dllUsesEmbeddedBackend = isLocalBackend && InjectDllCheck.IsChecked == true && DllUsesEmbeddedBackend(dllPath);
            if (isLocalBackend && AutoStartBackendCheck.IsChecked == true && !dllUsesEmbeddedBackend)
            {
                await EnsureBackendRunningAsync(backendUrl, gameName, tagLine);
            }
            await SyncValorantProfileAsync(backendUrl, gameName, tagLine, subject);

            var settingsJson = JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["client-config"] = new Dictionary<string, object> { ["url"] = "https://clientconfig.rpg.riotgames.com" },
                ["default_region"] = "EU1",
                ["globals"] = new Dictionary<string, object> { ["parent-session-id"] = Guid.NewGuid().ToString() },
                ["localization"] = new Dictionary<string, object> { ["locale"] = "fr_FR", ["region"] = "EU1" },
                ["patchline_id"] = patchline,
                ["product_id"] = "valorant",
                ["publisher"] = "riot",
                ["region_data"] = new Dictionary<string, object>
                {
                    ["EU1"] = new Dictionary<string, object>
                    {
                        ["available_locales"] = new[] { "en_US", "de_DE", "ar_AE", "es_ES", "es_MX", "fr_FR", "id_ID", "it_IT", "ja_JP", "ko_KR", "pl_PL", "pt_BR", "ru_RU", "th_TH", "tr_TR", "vi_VN", "zh_TW" },
                        ["default_locale"] = "fr_FR",
                        ["rso"] = new Dictionary<string, object> { ["client"] = "valorant-client" }
                    }
                },
                ["riotclient"] = new Dictionary<string, object>
                {
                    ["app-port"] = remotingPort,
                    ["auth-token"] = authToken
                },
                ["riotgamesapi"] = new Dictionary<string, object>
                {
                    ["persistence-path"] = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Riot Games", "VALORANT")
                }
            });
            var settingsToken = Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes(settingsJson));

            var configEndpoint = isLocalBackend ? "https://shared.eu.a.pvp.net" : backendUrl;
            var extraNihon = isLocalBackend
                ? $"-nihon:redtype=valorant -nihon:backend.url={backendUrl}"
                : $"-nihon:redtype=valorant -nihon:backend.url={backendUrl} -nihon:backend.useexternal=true";

            var args = $"ShooterGame -log -stdout -abslog=ShooterGame.log -ini=Config/DefaultEngine.ini " +
                       $"-remoting-app-port={remotingPort} -remoting-auth-token={authToken} -developer " +
                       $"-patchline={patchline} -subject={subject} -ares-deployment=eu " +
                       $"-config-endpoint={configEndpoint} -savetouserdir -culture=fr_FR " +
                       $"-riotgamesapi-settings-token={settingsToken} {extraNihon}";

            var psi = new ProcessStartInfo
            {
                FileName = exePath,
                Arguments = args,
                WorkingDirectory = Path.GetDirectoryName(exePath) ?? "",
                UseShellExecute = false
            };

            var localCaPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "Nihon", "nihon-local-ca.crt");
            if (File.Exists(localCaPath))
            {
                psi.Environment["SSL_CERT_FILE"] = localCaPath;
                psi.Environment["SSL_CERT_DIR"] = Path.GetDirectoryName(localCaPath) ?? "";
            }

            SetStatus("Starting VALORANT-Win64-Shipping.exe...");
            var proc = Process.Start(psi);
            if (proc is null)
            {
                SetStatus("Failed to start VALORANT-Win64-Shipping.exe.");
                return;
            }

            if (InjectDllCheck.IsChecked == true)
            {
                if (string.IsNullOrEmpty(dllPath) || !File.Exists(dllPath))
                {
                    SetStatus($"Launched VALORANT (PID {proc.Id}), but NihonClient.dll was not found.");
                    MessageBox.Show("VALORANT started, but NihonClient.dll was not found. Please select NihonClient.dll and relaunch.",
                                    "DLL Missing", MessageBoxButton.OK, MessageBoxImage.Warning);
                    return;
                }

                try
                {
                    await Task.Delay(250);
                    DllInjector.Inject(proc.Id, dllPath);
                    SetStatus($"Launched VALORANT (PID {proc.Id}) and injected {Path.GetFileName(dllPath)}.");
                }
                catch (Exception ex)
                {
                    SetStatus($"Launched PID {proc.Id}, injection failed: {ex.Message}");
                    MessageBox.Show($"DLL injection failed:\n{ex.Message}", "Injection Error",
                                    MessageBoxButton.OK, MessageBoxImage.Error);
                }
            }
            else
            {
                SetStatus($"Launched VALORANT (PID {proc.Id}) without DLL injection.");
            }
        }
        catch (Exception ex)
        {
            SetStatus($"Launch error: {ex.Message}");
            MessageBox.Show($"Failed to launch VALORANT:\n{ex.Message}", "Launch Error",
                            MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            LaunchBtn.IsEnabled = true;
        }
    }

    private static bool DllUsesEmbeddedBackend(string dllPath)
    {
        try
        {
            if (string.IsNullOrWhiteSpace(dllPath) || !File.Exists(dllPath))
                return false;
            var dir = Path.GetDirectoryName(dllPath);
            if (string.IsNullOrEmpty(dir))
                return false;
            var cfgFile = Path.Combine(dir, "config.json");
            if (!File.Exists(cfgFile))
                return true;
            using var doc = JsonDocument.Parse(File.ReadAllText(cfgFile));
            if (doc.RootElement.TryGetProperty("backend", out var backend) &&
                backend.TryGetProperty("useExternal", out var useExt))
            {
                return !useExt.GetBoolean();
            }
            return true;
        }
        catch
        {
            return false;
        }
    }

    private async Task EnsureBackendRunningAsync(string backendUrl, string gameName, string tagLine)
    {
        if (await IsBackendAliveAsync(backendUrl))
            return;

        var backendExe = FindBackendExe();
        if (backendExe is null)
            return;

        SetStatus($"Starting {Path.GetFileName(backendExe)}...");
        var safeName = gameName.Replace("\"", "");
        var safeTag = tagLine.Replace("\"", "");
        Process.Start(new ProcessStartInfo
        {
            FileName = backendExe,
            Arguments = $"-val-name \"{safeName}\" -val-tag \"{safeTag}\"",
            WorkingDirectory = Path.GetDirectoryName(backendExe) ?? "",
            UseShellExecute = true
        });

        for (int i = 0; i < 20; i++)
        {
            await Task.Delay(150);
            if (await IsBackendAliveAsync(backendUrl))
                return;
        }
    }

    private static async Task SyncValorantProfileAsync(string backendUrl, string gameName, string tagLine, string puuid)
    {
        try
        {
            var payload = JsonSerializer.Serialize(new
            {
                gameName,
                tagLine,
                puuid
            });
            using var content = new StringContent(payload, System.Text.Encoding.UTF8, "application/json");
            using var _ = await Http.PostAsync(backendUrl + "/api/valorant/profile", content);
        }
        catch { }
    }

    private static async Task<bool> IsBackendAliveAsync(string backendUrl)
    {
        try
        {
            using var resp = await Http.GetAsync(backendUrl + "/health");
            return resp.IsSuccessStatusCode;
        }
        catch
        {
            return false;
        }
    }

    private static string? FindClientDll()
    {
        string[] candidates =
        [
            Path.Combine(AppContext.BaseDirectory, "NihonClient.dll"),
            Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\NihonClient.dll")),
            Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\bin\x64\Release\NihonClient.dll")),
            @"C:\Users\6ril95\source\repos\Nihon\Nihon\bin\x64\Release\NihonClient.dll",
        ];
        return candidates.FirstOrDefault(File.Exists);
    }

    private static string? FindBackendExe()
    {
        string[] candidates =
        [
            Path.Combine(AppContext.BaseDirectory, "NihonBackend.exe"),
            Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\bin\x64\Release\NihonBackend.exe")),
            @"C:\Users\6ril95\source\repos\Nihon\Nihon\bin\x64\Release\NihonBackend.exe",
        ];
        return candidates.FirstOrDefault(File.Exists);
    }

    private void SetStatus(string text) => StatusText.Text = text;
}

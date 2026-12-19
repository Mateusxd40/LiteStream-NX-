using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text;

namespace LiteStream;
internal sealed record Game(Guid Id, string Name, string? Cover);
internal sealed record State(Guid GameId, string Phase, long UnixMs, int? Pid, bool Manual = false);
internal sealed record Lease(Guid GameId, long StartedMs);
internal static class Program
{
    private const string Prefix = "LSNX | ";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web) { WriteIndented = true };
    private static readonly string Root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LiteStreamNX");
    private static string Catalog => Path.Combine(Root, "catalog.json");
    private static string LeasePath => Path.Combine(Root, "active.json");
    private static string StatePath(Guid id) => Path.Combine(Root, "state", id.ToString("D") + ".json");
    private static long Now => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
    private static T? Read<T>(string path) => File.Exists(path) ? JsonSerializer.Deserialize<T>(File.ReadAllText(path), Json) : default;
    private static void Write<T>(string path, T value)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        var tmp = path + ".tmp." + Guid.NewGuid().ToString("N");
        try { File.WriteAllText(tmp, JsonSerializer.Serialize(value, Json), new UTF8Encoding(false)); File.Move(tmp, path, true); }
        finally { if (File.Exists(tmp)) File.Delete(tmp); }
    }
    private static FileStream Lock(string root)
    {
        Directory.CreateDirectory(root);
        return new FileStream(Path.Combine(root, "session.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
    }
    private static bool IsLive(int? pid)
    {
        if (pid is null or <= 0) return false;
        try { using var p = Process.GetProcessById(pid.Value); return !p.HasExited; }
        catch (ArgumentException) { return false; }
        catch (InvalidOperationException) { return false; }
        // Unknown access: fail closed, never infer that a game exited.
        catch (System.ComponentModel.Win32Exception) { return true; }
    }
    private static bool ConfirmedClosed(Lease lease, State? state) =>
        state is not null && state.GameId == lease.GameId && state.UnixMs >= lease.StartedMs &&
        (state.Phase == "stopped" || state.Phase == "cancelled") && !state.Manual && !IsLive(state.Pid);

    private static List<Game> Games() => Read<List<Game>>(Catalog) ?? throw new InvalidOperationException("Exportação do Playnite não encontrada.");

    private static JsonObject Merge(JsonObject config, IEnumerable<Game> games, string executable)
    {
        var previous = config["apps"] as JsonArray ?? throw new InvalidDataException("apps.json sem lista apps");
        var next = new JsonArray();
        foreach (var entry in previous)
        {
            if (entry is not JsonObject app) throw new InvalidDataException("Entrada inválida.");
            // Only replace entries originally exported by us.
            if (app["name"]?.GetValue<string>().StartsWith(Prefix, StringComparison.Ordinal) != true)
                next.Add(entry.DeepClone());
        }
        foreach (var g in games.DistinctBy(x => x.Id).OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase))
        {
            if (g.Id == Guid.Empty || string.IsNullOrWhiteSpace(g.Name)) continue;
            var app = new JsonObject {
                ["name"] = Prefix + g.Name,
                ["cmd"] = $"\"{executable}\" run {g.Id:D}",
                ["auto-detach"] = false,
                ["wait-all"] = false,
                ["exit-timeout"] = 10,
                ["elevated"] = false,
                ["image-path"] = g.Cover is not null && File.Exists(g.Cover) ? g.Cover : ""
            };
            next.Add(app);
        }
        var copy = (JsonObject)config.DeepClone();
        copy["apps"] = next;
        return copy;
    }
    private static int Sync(string appsPath)
    {
        if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException();
        using var gate = Lock(Root);
        if (File.Exists(LeasePath)) throw new InvalidOperationException("Existe uma sessão pendente; encerre o jogo antes de sincronizar.");
        // Offline edit avoids clobbering changes held in Sunshine's memory.
        if (Process.GetProcessesByName("sunshine").Length > 0)
            throw new InvalidOperationException("Pare o Sunshine (incluindo o serviço, se houver) antes de sincronizar.");
        var games = Games();
        if (!File.Exists(appsPath)) throw new FileNotFoundException("apps.json", appsPath);
        var config = JsonNode.Parse(File.ReadAllText(appsPath))?.AsObject() ?? throw new InvalidDataException("Configuração inválida");
        string exe = Environment.ProcessPath ?? throw new InvalidOperationException("Executável não encontrado");
        if (Path.GetFileNameWithoutExtension(exe).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("Use o executável publicado, não dotnet run.");
        var output = Merge(config, games, exe);
        var backup = appsPath + ".backup-" + DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff");
        File.Copy(appsPath, backup);
        var temp = appsPath + ".litenx-" + Guid.NewGuid().ToString("N");
        try { File.WriteAllText(temp, output.ToJsonString(Json), new UTF8Encoding(false)); File.Move(temp, appsPath, true); }
        finally { if (File.Exists(temp)) File.Delete(temp); }
        Console.WriteLine($"Biblioteca sincronizada: {games.Count} jogos. Backup: {backup}");
        return 0;
    }
    private static int Run(Guid id)
    {
        if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException();
        using var gate = Lock(Root);
        if (!Games().Any(g => g.Id == id)) throw new InvalidOperationException("Jogo não instalado ou ausente do catálogo.");
        var old = Read<Lease>(LeasePath);
        if (old is not null)
        {
            if (!ConfirmedClosed(old, Read<State>(StatePath(old.GameId))))
                throw new InvalidOperationException("Sessão anterior ainda ativa ou não confirmada. Não abriremos outro jogo.");
            File.Delete(LeasePath);
        }
        var states = Path.Combine(Root, "state");
        if (Directory.Exists(states))
        {
            foreach (var file in Directory.EnumerateFiles(states, "*.json"))
            {
                var state = Read<State>(file);
                if (state is not null && (state.Phase == "starting" || state.Phase == "running" || IsLive(state.Pid)))
                    throw new InvalidOperationException("O Playnite ainda informa um jogo ativo. Feche-o antes de iniciar outro.");
            }
        }
        var lease = new Lease(id, Now);
        Write(LeasePath, lease);
        Console.WriteLine("Solicitando abertura pelo Playnite...");
        try
        {
            Process.Start(new ProcessStartInfo($"playnite://playnite/start/{id:D}") { UseShellExecute = true })?.Dispose();
        }
        catch { File.Delete(LeasePath); throw; }
        // Intentionally keep this wrapper alive while the game starts/runs.
        // No child/launcher process is killed by this program.
        bool running = false;
        while (true)
        {
            Thread.Sleep(750);
            State? state;
            try { state = Read<State>(StatePath(id)); }
            catch (IOException) { continue; } // atomic event replacement can race with read
            if (ConfirmedClosed(lease, state))
            {
                File.Delete(LeasePath);
                Console.WriteLine("Saída confirmada. Voltando ao catálogo.");
                return 0;
            }
            if (state?.GameId == id && state.UnixMs >= lease.StartedMs && state.Phase == "running") running = true;
            if (!running && Now - lease.StartedMs > 180_000)
            {
                Console.Error.WriteLine("Inicialização não confirmada. Sessão mantida bloqueada por segurança.");
                return 2;
            }
        }
    }
    private static int Reset()
    {
        using var gate = Lock(Root);
        var lease = Read<Lease>(LeasePath);
        if (lease is null) return 0;
        if (!ConfirmedClosed(lease, Read<State>(StatePath(lease.GameId))))
            throw new InvalidOperationException("Saída ainda não confirmada. Verifique o jogo no PC; não desbloquearemos automaticamente.");
        File.Delete(LeasePath);
        return 0;
    }
    private static int SelfTest()
    {
        var id = Guid.NewGuid();
        var cfg = JsonNode.Parse("{\"env\":{},\"apps\":[{\"name\":\"Desktop\"},{\"name\":\"LSNX | Old\"}]}")!.AsObject();
        var result = Merge(cfg, new [] {new Game(id, "TFT", null), new Game(id, "TFT", null)}, @"C:\Program Files\LiteStream.Host.exe");
        if (cfg["apps"]!.AsArray()[1]!["name"]!.GetValue<string>() != "LSNX | Old" || result["apps"]!.AsArray().Count != 2 ||
            result["apps"]!.AsArray()[0]!["name"]!.GetValue<string>() != "Desktop" ||
            result["apps"]!.AsArray()[1]!["cmd"]!.GetValue<string>().Contains(id.ToString("D")) != true)
            throw new Exception("Merge failed");
        var lease = new Lease(id, 100);
        if (!ConfirmedClosed(lease, new State(id, "stopped", 101, null)) ||
            ConfirmedClosed(lease, new State(id, "stopped", 99, null)) ||
            ConfirmedClosed(lease, new State(id, "stopped", 101, null, true)) ||
            ConfirmedClosed(lease, new State(id, "running", 101, null)) ||
            ConfirmedClosed(lease, new State(id, "stopped", 101, Environment.ProcessId)))
            throw new Exception("Session validation failed");
        Console.WriteLine("Self-test: catalog merge and close guards OK.");
        return 0;
    }
    private static int Main(string[] args)
    {
        try
        {
            return args switch {
                ["sync", var file] => Sync(file),
                ["run", var id] when Guid.TryParse(id, out var game) => Run(game),
                ["reset"] => Reset(),
                ["self-test"] => SelfTest(),
                _ => Usage()
            };
        }
        catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
    }
    private static int Usage()
    {
        Console.WriteLine("LiteStream.Host sync <apps.json> | run <id> | reset | self-test");
        return 1;
    }
}

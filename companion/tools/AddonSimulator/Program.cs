using System.Text.Json.Nodes;
using CineBridge.AddonSimulator;

// Add-on-Simulator: spricht das Pipe-Protokoll des echten Add-ons (docs/PROTOCOL.md §2).
//   AddonSimulator [--pipe cinebridge] [--sample <uniforms_runtime.txt>]
// Eingaben: uniform <name> <wert> | profile | fps <wert> | drop | quit
string pipe = "cinebridge";
string sample = Path.Combine(AppContext.BaseDirectory, "SampleData", "uniforms_runtime.txt");
for (var i = 0; i < args.Length - 1; i++)
{
    if (args[i] == "--pipe") pipe = args[i + 1];
    if (args[i] == "--sample") sample = args[i + 1];
}

var sim = new SimulatedAddon(pipe, sample, m => Console.WriteLine($"[sim] {m}"));
using var cts = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
var run = sim.RunAsync(cts.Token);
Console.WriteLine($"Simulator läuft auf Pipe '{pipe}' ({sim.UniformCount} Uniforms). Befehle: uniform <name> <wert> | fps <wert> | drop | quit");

_ = Task.Run(() =>
{
    string? line;
    while ((line = Console.ReadLine()) is not null)
    {
        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        try
        {
            switch (p.FirstOrDefault())
            {
                case "uniform" when p.Length == 3: sim.ChangeUniformLocally(p[1], JsonNode.Parse(p[2])!); break;
                case "fps" when p.Length == 2: sim.ChangeInfo(double.Parse(p[1], System.Globalization.CultureInfo.InvariantCulture)); break;
                case "drop": sim.DropConnection(); break;
                case "quit": cts.Cancel(); return;
            }
        }
        catch (Exception ex) { Console.WriteLine("Fehler: " + ex.Message); }
    }
});

try { await run; } catch (OperationCanceledException) { }

using System.Net;
using CineBridge.Core.Config;
using CineBridge.Core.State;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Ws;

/// <summary>Kestrel-Host mit dem Endpunkt <c>/ws</c> (Companion ⇄ HA).</summary>
public sealed class WebSocketServer : IAsyncDisposable
{
    private readonly CompanionConfig _cfg;
    private readonly StateStore _store;
    private readonly CommandRouter _router;
    private readonly ILoggerFactory _logs;
    private readonly ILogger _log;
    private WebApplication? _app;

    public WebSocketServer(CompanionConfig cfg, StateStore store, CommandRouter router, ILoggerFactory logs)
    {
        _cfg = cfg; _store = store; _router = router; _logs = logs; _log = logs.CreateLogger("WebSocketServer");
    }

    /// <summary>Tatsächlich genutzter Port (relevant bei Port 0).</summary>
    public int Port { get; private set; }

    public async Task StartAsync(CancellationToken ct)
    {
        var builder = WebApplication.CreateSlimBuilder();
        builder.Logging.ClearProviders();
        builder.Services.AddSingleton(_logs);
        builder.Services.AddSingleton<ILoggerFactory>(_logs);
        builder.WebHost.ConfigureKestrel(o =>
        {
            o.AddServerHeader = false;
            o.Limits.MaxRequestBodySize = 64 * 1024;
            var bind = IPAddress.TryParse(_cfg.Bind, out var ip) ? ip : IPAddress.Any;
            o.Listen(bind, _cfg.Port);
        });

        var app = builder.Build();
        app.UseWebSockets(new WebSocketOptions { KeepAliveInterval = TimeSpan.FromSeconds(20) });
        app.Map("/ws", HandleAsync);
        _app = app;
        await app.StartAsync(ct).ConfigureAwait(false);

        var addresses = app.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>()?.Addresses;
        Port = addresses?.Select(a => new Uri(a.Replace("[::]", "localhost").Replace("0.0.0.0", "localhost")).Port).FirstOrDefault() ?? _cfg.Port;
        _log.LogInformation("WebSocket-Server lauscht auf {Bind}:{Port}/ws", _cfg.Bind, Port);
    }

    private async Task HandleAsync(HttpContext ctx)
    {
        if (!ctx.WebSockets.IsWebSocketRequest) { ctx.Response.StatusCode = StatusCodes.Status400BadRequest; return; }
        using var ws = await ctx.WebSockets.AcceptWebSocketAsync().ConfigureAwait(false);
        var session = new WsSession(ws, _cfg, _store, _router, _log, ctx.Connection.RemoteIpAddress?.ToString() ?? "?");
        await session.RunAsync(ctx.RequestAborted).ConfigureAwait(false);
    }

    public async ValueTask DisposeAsync()
    {
        if (_app is null) return;
        try { await _app.StopAsync(TimeSpan.FromSeconds(3)).ConfigureAwait(false); } catch { }
        await _app.DisposeAsync().ConfigureAwait(false);
        _app = null;
    }
}

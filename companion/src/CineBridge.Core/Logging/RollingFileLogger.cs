using System.Text;
using Microsoft.Extensions.Logging;

namespace CineBridge.Core.Logging;

/// <summary>Schlichter Datei-Logger: <c>companion.log</c>, bei 2 MB rotiert zu <c>companion.log.1</c>.</summary>
public sealed class RollingFileLoggerProvider : ILoggerProvider
{
    private readonly string _path;
    private readonly long _maxBytes;
    private readonly LogLevel _min;
    private readonly object _gate = new();

    public RollingFileLoggerProvider(string path, LogLevel min = LogLevel.Information, long maxBytes = 2 * 1024 * 1024)
    {
        _path = path; _min = min; _maxBytes = maxBytes;
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
    }

    public ILogger CreateLogger(string categoryName) => new FileLogger(this, categoryName);
    public void Dispose() { }

    private void Write(string line)
    {
        lock (_gate)
        {
            try
            {
                var fi = new FileInfo(_path);
                if (fi.Exists && fi.Length > _maxBytes) File.Move(_path, _path + ".1", overwrite: true);
                File.AppendAllText(_path, line + Environment.NewLine, Encoding.UTF8);
            }
            catch { /* Logging darf nie den Betrieb stören */ }
        }
    }

    private sealed class FileLogger(RollingFileLoggerProvider owner, string category) : ILogger
    {
        public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
        public bool IsEnabled(LogLevel logLevel) => logLevel >= owner._min;

        public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception,
            Func<TState, Exception?, string> formatter)
        {
            if (!IsEnabled(logLevel)) return;
            var sb = new StringBuilder();
            sb.Append(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff")).Append(' ')
              .Append(logLevel.ToString()[..3].ToUpperInvariant()).Append(' ')
              .Append(category[(category.LastIndexOf('.') + 1)..]).Append(": ").Append(formatter(state, exception));
            if (exception is not null) sb.Append(" | ").Append(exception);
            owner.Write(sb.ToString());
        }
    }
}

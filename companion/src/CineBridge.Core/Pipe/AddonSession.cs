using System.Text;

namespace CineBridge.Core.Pipe;

/// <summary>Eine Pipe-Verbindung eines Add-ons. Schreibzugriffe sind serialisiert.</summary>
public sealed class AddonSession : IDisposable
{
    private readonly Stream _stream;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private readonly CancellationTokenSource _cts = new();
    private int _disposed;

    public AddonSession(Stream stream) => _stream = stream;

    public bool HelloReceived { get; set; }
    public bool SnapshotReceived { get; set; }
    public volatile bool MadvrGroupsReceived;
    public int? AddonPid { get; set; }
    public CancellationToken Token => _cts.Token;

    public async Task SendLineAsync(string json)
    {
        var bytes = Encoding.UTF8.GetBytes(json + "\n");
        await _writeLock.WaitAsync(_cts.Token).ConfigureAwait(false);
        try
        {
            await _stream.WriteAsync(bytes, _cts.Token).ConfigureAwait(false);
            await _stream.FlushAsync(_cts.Token).ConfigureAwait(false);
        }
        finally { _writeLock.Release(); }
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        try { _cts.Cancel(); } catch { }
        try { _stream.Dispose(); } catch { }
    }
}

using System.Net;
using System.Threading.Channels;
using Microsoft.AspNetCore.Connections;
using Microsoft.AspNetCore.Server.Kestrel.Transport.Sockets;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace LiberaFx.Services.Preview;

/// <summary>The preview port's listening sockets: this PC only (127.0.0.1 and ::1) or every network. The choice can change
/// while the server runs (#339): the server keeps one listener, so connections that are open stay open.</summary>
internal sealed class PreviewListener(int port, bool thisPcOnly, IPAddress everywhere) : IConnectionListenerFactory, IConnectionListener
{
    private readonly SocketTransportFactory _sockets = new(Options.Create(new SocketTransportOptions()), NullLoggerFactory.Instance);
    private readonly Channel<ConnectionContext> _accepted = Channel.CreateUnbounded<ConnectionContext>();
    private readonly SemaphoreSlim _change = new(1, 1);
    // Every listener this run opened: an open connection uses buffers its listener owns, so none goes before the server does.
    private readonly List<IConnectionListener> _all = [];
    private IConnectionListener[] _listening = [];
    private bool _closed;

    public bool ThisPcOnly { get; private set; } = thisPcOnly;
    public EndPoint EndPoint => new IPEndPoint(ThisPcOnly ? IPAddress.Loopback : everywhere, port);

    public async ValueTask<IConnectionListener> BindAsync(EndPoint endpoint, CancellationToken cancellation = default)
    {
        await OpenAsync(ThisPcOnly, cancellation);
        return this;
    }

    /// <summary>Opens the port for this PC only or for every network. When that fails, it listens as before.</summary>
    public async Task ChangeAsync(bool thisPcOnly)
    {
        await _change.WaitAsync();
        try
        {
            if (_closed || thisPcOnly == ThisPcOnly) return;
            foreach (var listener in _listening) await listener.UnbindAsync();
            _listening = [];
            try
            {
                await OpenAsync(thisPcOnly, default);
                ThisPcOnly = thisPcOnly;
            }
            catch
            {
                await OpenAsync(ThisPcOnly, default);
                throw;
            }
        }
        finally { _change.Release(); }
    }

    private async Task OpenAsync(bool thisPcOnly, CancellationToken cancellation)
    {
        var opened = new List<IConnectionListener>();
        try
        {
            opened.Add(await _sockets.BindAsync(new IPEndPoint(thisPcOnly ? IPAddress.Loopback : everywhere, port), cancellation));
            if (thisPcOnly)
            {
                try { opened.Add(await _sockets.BindAsync(new IPEndPoint(IPAddress.IPv6Loopback, port), cancellation)); }
                catch (Exception ex) when (ex is not (AddressInUseException or OperationCanceledException)) { } // a PC without IPv6
            }
        }
        catch
        {
            foreach (var listener in opened) await listener.DisposeAsync();
            throw;
        }
        _all.AddRange(opened);
        _listening = [.. opened];
        foreach (var listener in opened) _ = AcceptFromAsync(listener);
    }

    private async Task AcceptFromAsync(IConnectionListener listener)
    {
        try
        {
            while (await listener.AcceptAsync() is { } connection)
                if (!_accepted.Writer.TryWrite(connection)) await connection.DisposeAsync();
        }
        catch (Exception ex) { _accepted.Writer.TryComplete(ex); } // the server stops accepting and logs it, as for its own listener
    }

    public async ValueTask<ConnectionContext?> AcceptAsync(CancellationToken cancellation = default)
    {
        while (await _accepted.Reader.WaitToReadAsync(cancellation))
            if (_accepted.Reader.TryRead(out var connection)) return connection;
        return null;
    }

    public async ValueTask UnbindAsync(CancellationToken cancellation = default)
    {
        await _change.WaitAsync(cancellation);
        try
        {
            _closed = true;
            foreach (var listener in _listening) await listener.UnbindAsync(cancellation);
            _listening = [];
            _accepted.Writer.TryComplete();
        }
        finally { _change.Release(); }
    }

    public async ValueTask DisposeAsync()
    {
        await UnbindAsync();
        foreach (var listener in _all) await listener.DisposeAsync();
        _all.Clear();
    }
}

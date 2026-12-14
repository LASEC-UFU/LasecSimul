using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;

namespace LasecSimul.NetworkGateway;

/// <summary>
/// A tradução para a internet feita pelo próprio gateway. O que um ESP32 manda para fora da rede do laboratório
/// (10.&lt;namespace&gt;.0.0/16) sai do computador como conexão do gateway, e a resposta volta ao ESP32 como se viesse do
/// destino. Antes isso era o WinNAT do Windows, que só admite uma rede NAT por computador e costuma já ser do Docker, do
/// WSL ou do Hyper-V: nesses computadores o ESP32 ficava sem internet.
///
/// TCP com janela e retransmissão (o lwIP do ESP32 descarta segmentos quando falta memória), UDP, ping (ICMP echo, pela
/// API do Windows, sem administrador) e o DNS que o DHCP anuncia em 10.&lt;namespace&gt;.0.1: os nomes vão ao resolvedor do
/// Windows, os outros tipos de consulta ao servidor DNS do computador. Um computador comum não responde DNS na TAP.
/// </summary>
internal sealed class UserNat : IDisposable
{
    private const byte Tcp = 6, Udp = 17, Icmp = 1;
    private const byte Fin = 0x01, Syn = 0x02, Rst = 0x04, Psh = 0x08, Ack = 0x10;
    private const int OurMss = 1460, OurWindow = 65535;
    private static readonly TimeSpan UdpIdle = TimeSpan.FromSeconds(120);

    private readonly ConcurrentDictionary<FlowKey, TcpFlow> _tcp = new();
    private readonly ConcurrentDictionary<FlowKey, UdpFlow> _udp = new();
    private readonly Action<string> _log;
    private readonly Timer _timer;
    private int _ipId;

    /// <summary>So' o autoteste: destinos em 127.0.0.0/8 tambem saem (os servidores de teste estao ali).</summary>
    public bool AllowLoopback { get; init; }

    public UserNat(Action<string> log)
    {
        _log = log;
        _timer = new Timer(_ => Tick(), null, 100, 100);
    }

    public void Dispose()
    {
        _timer.Dispose();
        foreach (var flow in _tcp.Values) flow.Close();
        foreach (var flow in _udp.Values) flow.Socket.Dispose();
        _tcp.Clear();
        _udp.Clear();
    }

    /// <summary>
    /// Uma placa saiu (o QEMU dela desconectou): as conexões dela para fora fecham já. Sem isto ficavam abertas até o
    /// outro lado desistir, e um servidor MQTT, por exemplo, continuava vendo o aluno ligado.
    /// </summary>
    public void ForgetBoard(ulong mac)
    {
        foreach (var flow in _tcp.Values)
            if (MacValue(flow.Route.EspMac) == mac) Remove(flow);
        foreach (var (key, flow) in _udp)
            if (MacValue(flow.Route.EspMac) == mac && _udp.TryRemove(key, out _)) flow.Socket.Dispose();
    }

    private static ulong MacValue(byte[] mac)
    {
        ulong value = 0;
        foreach (var part in mac) value = (value << 8) | part;
        return value;
    }

    private readonly record struct FlowKey(byte Proto, uint EspIp, ushort EspPort, uint RemoteIp, ushort RemotePort);

    /// <summary>Os dois lados de um fluxo, como o ESP32 os enderecou: as respostas usam os mesmos MACs, trocados.</summary>
    private sealed record Route(byte[] EspMac, byte[] GatewayMac, uint EspIp, uint RemoteIp, Func<byte[], Task> Reply);

    /// <summary>
    /// Um quadro de um ESP32: verdadeiro se for da tradução (e ela o tratou ou descartou); falso, o caminho de sempre
    /// (a rede do laboratório, a TAP). `reply` entrega um quadro a esse ESP32.
    /// </summary>
    public async Task<bool> TryHandleAsync(byte[] frame, Func<byte[], Task> reply)
    {
        if (frame.Length < 34 || frame[12] != 0x08 || frame[13] != 0x00 || (frame[0] & 1) != 0) return false;
        const int ip = 14;
        var ihl = (frame[ip] & 0x0f) * 4;
        if (frame[ip] >> 4 != 4 || ihl < 20) return false;
        var total = Math.Min(BinaryPrimitives.ReadUInt16BigEndian(frame.AsSpan(ip + 2)), frame.Length - ip);
        if (total < ihl || (BinaryPrimitives.ReadUInt16BigEndian(frame.AsSpan(ip + 6)) & 0x3fff) != 0) return false; // fragmentos
        var proto = frame[ip + 9];
        var src = BinaryPrimitives.ReadUInt32BigEndian(frame.AsSpan(ip + 12));
        var dst = BinaryPrimitives.ReadUInt32BigEndian(frame.AsSpan(ip + 16));
        if (src >> 24 != 10) return false; // nao e' uma placa do LasecSimul
        var network = src & 0xffff0000;
        var l4 = frame.AsMemory(ip + ihl, total - ihl);
        var dstPort = proto is Tcp or Udp && l4.Length >= 4 ? BinaryPrimitives.ReadUInt16BigEndian(l4.Span[2..]) : (ushort)0;
        var dns = dst == (network | 1) && dstPort == 53 && proto is Tcp or Udp;
        if (!dns && ((dst & 0xffff0000) == network || IsSpecial(dst))) return false;

        var path = new Route(frame[6..12], frame[0..6], src, dst, reply);
        switch (proto)
        {
            case Tcp when l4.Length >= 20:
                await TcpFromEsp(path, l4, dns);
                return true;
            case Udp when l4.Length >= 8:
                if (dns) await DnsQuery(path, l4);
                else await UdpFromEsp(path, l4);
                return true;
            case Icmp when l4.Length >= 8 && l4.Span[0] == 8:
                _ = Echo(path, l4.ToArray());
                return true;
            default:
                return true; // fora da rede, e nada que a tradução leve: como num roteador, some
        }
    }

    private bool IsSpecial(uint address) =>
        address >> 28 >= 14 ||                                    // multicast, reservado, broadcast
        address >> 24 == 0 ||
        (address >> 24 == 127 && !AllowLoopback) ||
        address >> 16 == 0xa9fe;                                  // 169.254/16

    // ------------------------------------------------------------------ TCP

    private sealed class TcpFlow
    {
        public required FlowKey Key;
        public required Route Route;
        public required ushort EspPort, RemotePort;
        public readonly Socket Socket = new(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
        public readonly object Gate = new();
        public readonly SemaphoreSlim WindowOpened = new(0);
        public readonly List<byte> Unacked = new();
        public uint RcvNxt, SndUna, SndNxt;
        public int Window, Mss = 536;
        public bool Established, EspFin, FinSent, Closed;
        public long LastProgress = Environment.TickCount64;
        public int RtoMs = 300, Retries;
        public Task Out = Task.CompletedTask; // os quadros deste fluxo saem na ordem em que foram feitos

        public void Close()
        {
            lock (Gate)
            {
                if (Closed) return;
                Closed = true;
            }
            try { Socket.Dispose(); } catch { }
            WindowOpened.Release();
        }
    }

    private static IPAddress Address(uint address) => new(BinaryPrimitives.ReverseEndianness(address));

    private static bool SeqLt(uint a, uint b) => (int)(a - b) < 0;
    private static bool SeqLe(uint a, uint b) => (int)(a - b) <= 0;

    private readonly record struct TcpHeader(ushort EspPort, ushort RemotePort, uint Seq, uint Ack, int Offset, byte Flags,
                                             ushort Window, int? Mss);

    private static TcpHeader? ParseTcp(ReadOnlySpan<byte> s)
    {
        var offset = (s[12] >> 4) * 4;
        if (offset < 20 || offset > s.Length) return null;
        return new TcpHeader(BinaryPrimitives.ReadUInt16BigEndian(s), BinaryPrimitives.ReadUInt16BigEndian(s[2..]),
                             BinaryPrimitives.ReadUInt32BigEndian(s[4..]), BinaryPrimitives.ReadUInt32BigEndian(s[8..]), offset,
                             s[13], BinaryPrimitives.ReadUInt16BigEndian(s[14..]), MssOption(s[20..offset]));
    }

    private async Task TcpFromEsp(Route path, ReadOnlyMemory<byte> l4, bool dns)
    {
        if (ParseTcp(l4.Span) is not { } h) return;
        var (espPort, remotePort, seq, ack, offset, flags, window, mssOption) = h;
        var payload = l4[offset..];
        var key = new FlowKey(Tcp, path.EspIp, espPort, path.RemoteIp, remotePort);

        if (!_tcp.TryGetValue(key, out var flow))
        {
            if ((flags & (Syn | Ack | Rst)) == Syn)
            {
                flow = new TcpFlow { Key = key, Route = path, EspPort = espPort, RemotePort = remotePort, RcvNxt = seq + 1, Window = window };
                flow.Mss = Math.Min(OurMss, mssOption ?? 536);
                flow.SndUna = flow.SndNxt = (uint)Random.Shared.Next();
                if (_tcp.TryAdd(key, flow)) _ = Connect(flow, dns);
            }
            else if ((flags & Rst) == 0)
            {
                // Um segmento de uma conexao que a traducao nao conhece (o gateway reiniciou): o ESP32 desiste dela.
                await path.Reply(TcpFrame(path, remotePort, espPort, (flags & Ack) != 0 ? ack : 0, seq + (uint)payload.Length, Rst | Ack, 0, default));
            }
            return;
        }

        if ((flags & Rst) != 0)
        {
            Remove(flow);
            return;
        }
        if ((flags & Syn) != 0)
        {
            lock (flow.Gate)
                if (flow.Established) SendLocked(flow, flow.SndUna - 1, Syn | Ack, default, mss: true);
            return;
        }
        if ((flags & Ack) != 0) AckFromEsp(flow, ack, window);

        bool accepted;
        lock (flow.Gate)
        {
            accepted = flow.Established && seq == flow.RcvNxt;
            if (accepted) flow.RcvNxt += (uint)payload.Length;
        }
        if (payload.Length > 0 || (flags & Fin) != 0)
        {
            if (accepted && payload.Length > 0)
            {
                try
                {
                    await flow.Socket.SendAsync(payload, SocketFlags.None);
                }
                catch (Exception ex) when (ex is SocketException or ObjectDisposedException)
                {
                    Reset(flow);
                    return;
                }
            }
            lock (flow.Gate)
            {
                if (accepted && (flags & Fin) != 0 && !flow.EspFin)
                {
                    flow.EspFin = true;
                    flow.RcvNxt += 1;
                    try { flow.Socket.Shutdown(SocketShutdown.Send); } catch { }
                }
                SendLocked(flow, flow.SndNxt, Ack, default); // o que chegou, ou um ACK repetido: o ESP32 refaz o resto
            }
        }
        MaybeDone(flow);
    }

    private static int? MssOption(ReadOnlySpan<byte> options)
    {
        for (var i = 0; i < options.Length;)
        {
            var kind = options[i];
            if (kind == 0) break;
            if (kind == 1) { i++; continue; }
            if (i + 1 >= options.Length || options[i + 1] < 2) break;
            if (kind == 2 && options[i + 1] == 4 && i + 3 < options.Length)
                return BinaryPrimitives.ReadUInt16BigEndian(options[(i + 2)..]);
            i += options[i + 1];
        }
        return null;
    }

    private async Task Connect(TcpFlow flow, bool dns)
    {
        try
        {
            var remote = dns ? HostDnsServer() ?? throw new SocketException((int)SocketError.HostUnreachable)
                             : Address(flow.Key.RemoteIp);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            await flow.Socket.ConnectAsync(new IPEndPoint(remote, flow.RemotePort), timeout.Token);
        }
        catch (Exception)
        {
            // recusada, sem rota ou sem resposta: o ESP32 recebe "conexao recusada"
            lock (flow.Gate) SendLocked(flow, 0, Rst | Ack, default);
            Remove(flow);
            return;
        }
        lock (flow.Gate)
        {
            if (flow.Closed) return;
            flow.Established = true;
            SendLocked(flow, flow.SndNxt, Syn | Ack, default, mss: true);
            flow.SndNxt += 1;
            flow.SndUna = flow.SndNxt; // o SYN nao e' retransmitido daqui: o ESP32 repete o dele, e o SYN-ACK vai de novo
        }
        _ = Pump(flow);
    }

    /// <summary>Do destino para o ESP32, dentro da janela que ele anuncia.</summary>
    private async Task Pump(TcpFlow flow)
    {
        var buffer = new byte[16384];
        try
        {
            while (true)
            {
                int room, mss;
                bool inFlight;
                lock (flow.Gate)
                {
                    if (flow.Closed) return;
                    room = flow.Window - (int)(flow.SndNxt - flow.SndUna);
                    inFlight = flow.SndNxt != flow.SndUna;
                    mss = flow.Mss;
                }
                // Segmentos cheios: o Wi-Fi do QEMU entrega um quadro por vez, de qualquer tamanho, e um pedaço que
                // sobra da janela custaria o mesmo que um cheio. Pedaço menor, só sem nada a caminho (RFC 1122 4.2.3.4).
                if (room <= 0 || (room < mss && inFlight))
                {
                    await flow.WindowOpened.WaitAsync(TimeSpan.FromSeconds(1));
                    continue;
                }
                var want = Math.Min(room >= mss ? room / mss * mss : room, buffer.Length / mss * mss);
                var read = await flow.Socket.ReceiveAsync(buffer.AsMemory(0, want), SocketFlags.None);
                lock (flow.Gate)
                {
                    if (flow.Closed) return;
                    if (read == 0)
                    {
                        flow.FinSent = true;
                        SendLocked(flow, flow.SndNxt, Fin | Ack, default);
                        flow.SndNxt += 1;
                        flow.LastProgress = Environment.TickCount64;
                        return;
                    }
                    if (flow.Unacked.Count == 0) flow.LastProgress = Environment.TickCount64;
                    for (var at = 0; at < read; at += flow.Mss)
                    {
                        var chunk = buffer.AsSpan(at, Math.Min(flow.Mss, read - at)).ToArray();
                        SendLocked(flow, flow.SndNxt, Ack | Psh, chunk);
                        flow.SndNxt += (uint)chunk.Length;
                        flow.Unacked.AddRange(chunk);
                    }
                }
            }
        }
        catch (Exception ex) when (ex is SocketException or ObjectDisposedException)
        {
            Reset(flow);
        }
    }

    private void AckFromEsp(TcpFlow flow, uint ack, ushort window)
    {
        lock (flow.Gate)
        {
            if (SeqLt(flow.SndUna, ack) && SeqLe(ack, flow.SndNxt))
            {
                var acked = (int)(ack - flow.SndUna);
                flow.Unacked.RemoveRange(0, Math.Min(acked, flow.Unacked.Count)); // o FIN, se veio, nao esta' na lista
                flow.SndUna = ack;
                flow.LastProgress = Environment.TickCount64;
                flow.RtoMs = 300;
                flow.Retries = 0;
            }
            flow.Window = window;
        }
        flow.WindowOpened.Release();
    }

    private void MaybeDone(TcpFlow flow)
    {
        bool done;
        lock (flow.Gate) done = flow.EspFin && flow.FinSent && flow.SndUna == flow.SndNxt;
        if (done) Remove(flow);
    }

    private void Reset(TcpFlow flow)
    {
        lock (flow.Gate)
            if (!flow.Closed) SendLocked(flow, flow.SndNxt, Rst | Ack, default);
        Remove(flow);
    }

    private void Remove(TcpFlow flow)
    {
        _tcp.TryRemove(flow.Key, out _);
        flow.Close();
    }

    /// <summary>Monta e entrega um segmento ao ESP32, na ordem do fluxo. Com o Gate do fluxo.</summary>
    private void SendLocked(TcpFlow flow, uint seq, byte flags, ReadOnlySpan<byte> data, bool mss = false)
    {
        var frame = TcpFrame(flow.Route, flow.RemotePort, flow.EspPort, seq, flow.RcvNxt, flags, OurWindow, data, mss);
        var reply = flow.Route.Reply;
        flow.Out = flow.Out.ContinueWith(_ => reply(frame), TaskScheduler.Default).Unwrap();
    }

    /// <summary>O que o ESP32 nao confirmou a tempo vai de novo, do primeiro byte, dentro da janela.</summary>
    private void Retransmit(TcpFlow flow, long now)
    {
        lock (flow.Gate)
        {
            if (flow.Closed || flow.SndUna == flow.SndNxt || now - flow.LastProgress < flow.RtoMs) return;
            if (++flow.Retries > 12)
            {
                SendLocked(flow, flow.SndNxt, Rst | Ack, default); // o ESP32 nao responde mais: desiste
                _log($"tradução: {Address(flow.Key.EspIp)}:{flow.EspPort} não confirmou nada depois de 12 retransmissões; conexão com {Address(flow.Key.RemoteIp)}:{flow.RemotePort} encerrada");
            }
            else
            {
                var limit = Math.Min(flow.Unacked.Count, Math.Max(flow.Window, flow.Mss));
                var seq = flow.SndUna;
                for (var at = 0; at < limit; at += flow.Mss)
                {
                    var chunk = flow.Unacked.GetRange(at, Math.Min(flow.Mss, limit - at)).ToArray();
                    SendLocked(flow, seq, Ack | Psh, chunk);
                    seq += (uint)chunk.Length;
                }
                if (flow.FinSent && limit == flow.Unacked.Count) SendLocked(flow, seq, Fin | Ack, default);
                flow.LastProgress = now;
                flow.RtoMs = Math.Min(flow.RtoMs * 2, 4000);
                return;
            }
        }
        Remove(flow);
    }

    private void Tick()
    {
        var now = Environment.TickCount64;
        foreach (var flow in _tcp.Values) Retransmit(flow, now);
        foreach (var (key, flow) in _udp)
        {
            if (now - Interlocked.Read(ref flow.LastUse) > UdpIdle.TotalMilliseconds && _udp.TryRemove(key, out _))
                flow.Socket.Dispose();
        }
    }

    // ------------------------------------------------------------------ UDP

    private sealed class UdpFlow
    {
        public required Route Route;
        public required ushort EspPort;
        public readonly Socket Socket = new(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
        public long LastUse = Environment.TickCount64;
    }

    private static (ushort From, ushort To, int Length) ParseUdp(ReadOnlySpan<byte> s) =>
        (BinaryPrimitives.ReadUInt16BigEndian(s), BinaryPrimitives.ReadUInt16BigEndian(s[2..]),
         Math.Min(BinaryPrimitives.ReadUInt16BigEndian(s[4..]), s.Length));

    private async Task UdpFromEsp(Route path, ReadOnlyMemory<byte> l4)
    {
        var (espPort, remotePort, length) = ParseUdp(l4.Span);
        if (length < 8) return;
        var key = new FlowKey(Udp, path.EspIp, espPort, path.RemoteIp, remotePort);
        if (!_udp.TryGetValue(key, out var flow))
        {
            flow = new UdpFlow { Route = path, EspPort = espPort };
            flow.Socket.Bind(new IPEndPoint(IPAddress.Any, 0));
            if (!_udp.TryAdd(key, flow))
            {
                flow.Socket.Dispose();
                flow = _udp[key];
            }
            else
            {
                _ = UdpReceive(flow);
            }
        }
        Interlocked.Exchange(ref flow.LastUse, Environment.TickCount64);
        try
        {
            await flow.Socket.SendToAsync(l4[8..length], SocketFlags.None,
                new IPEndPoint(Address(path.RemoteIp), remotePort));
        }
        catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { }
    }

    private async Task UdpReceive(UdpFlow flow)
    {
        var buffer = new byte[65536];
        EndPoint any = new IPEndPoint(IPAddress.Any, 0);
        try
        {
            while (true)
            {
                var got = await flow.Socket.ReceiveFromAsync(buffer, SocketFlags.None, any);
                var from = (IPEndPoint)got.RemoteEndPoint;
                Interlocked.Exchange(ref flow.LastUse, Environment.TickCount64);
                var source = BinaryPrimitives.ReadUInt32BigEndian(from.Address.MapToIPv4().GetAddressBytes());
                await flow.Route.Reply(UdpFrame(flow.Route with { RemoteIp = source }, (ushort)from.Port, flow.EspPort,
                                               buffer.AsSpan(0, Math.Min(got.ReceivedBytes, 1472))));
            }
        }
        catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { }
    }

    // ------------------------------------------------------------------ DNS

    private Task DnsQuery(Route path, ReadOnlyMemory<byte> l4)
    {
        var (espPort, _, length) = ParseUdp(l4.Span);
        if (length < 8 + 12) return Task.CompletedTask;
        var query = l4[8..length].ToArray();
        _ = Task.Run(async () =>
        {
            var answer = await Resolve(query);
            if (answer is not null) await path.Reply(UdpFrame(path, 53, espPort, answer));
        });
        return Task.CompletedTask;
    }

    /// <summary>Uma pergunta de endereco (A) vai ao resolvedor do Windows; as outras, ao servidor DNS do computador.</summary>
    private static async Task<byte[]?> Resolve(byte[] query)
    {
        if (BinaryPrimitives.ReadUInt16BigEndian(query.AsSpan(4)) != 1) return Forward(query) is { } other ? await other : null;
        var at = 12;
        var labels = new List<string>();
        while (at < query.Length && query[at] != 0)
        {
            var size = query[at];
            if ((size & 0xc0) != 0 || at + 1 + size > query.Length) return null;
            labels.Add(System.Text.Encoding.ASCII.GetString(query, at + 1, size));
            at += 1 + size;
        }
        if (at + 5 > query.Length) return null;
        var questionEnd = at + 5;
        var type = BinaryPrimitives.ReadUInt16BigEndian(query.AsSpan(at + 1));
        if (type != 1) return Forward(query) is { } forwarded ? await forwarded : Answer(query, questionEnd, 0, Array.Empty<IPAddress>());
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(8));
            var addresses = await Dns.GetHostAddressesAsync(string.Join('.', labels), AddressFamily.InterNetwork, timeout.Token);
            return Answer(query, questionEnd, 0, addresses);
        }
        catch (SocketException ex) when (ex.SocketErrorCode == SocketError.HostNotFound)
        {
            return Answer(query, questionEnd, 3, Array.Empty<IPAddress>()); // NXDOMAIN
        }
        catch (Exception)
        {
            return Answer(query, questionEnd, 2, Array.Empty<IPAddress>()); // SERVFAIL
        }
    }

    private static byte[] Answer(byte[] query, int questionEnd, int rcode, IReadOnlyList<IPAddress> addresses)
    {
        var count = Math.Min(addresses.Count, 8);
        var reply = new byte[questionEnd + count * 16];
        query.AsSpan(0, questionEnd).CopyTo(reply);
        reply[2] = (byte)(0x80 | (query[2] & 0x01)); // resposta, RD como veio
        reply[3] = (byte)(0x80 | rcode);            // RA
        BinaryPrimitives.WriteUInt16BigEndian(reply.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16BigEndian(reply.AsSpan(6), (ushort)count);
        BinaryPrimitives.WriteUInt32BigEndian(reply.AsSpan(8), 0);
        for (var i = 0; i < count; i++)
        {
            var r = reply.AsSpan(questionEnd + i * 16);
            BinaryPrimitives.WriteUInt16BigEndian(r, 0xc00c);
            BinaryPrimitives.WriteUInt16BigEndian(r[2..], 1);
            BinaryPrimitives.WriteUInt16BigEndian(r[4..], 1);
            BinaryPrimitives.WriteUInt32BigEndian(r[6..], 60);
            BinaryPrimitives.WriteUInt16BigEndian(r[10..], 4);
            addresses[i].GetAddressBytes().CopyTo(r[12..]);
        }
        return reply;
    }

    private static Task<byte[]?>? Forward(byte[] query)
    {
        var server = HostDnsServer();
        if (server is null) return null;
        return Task.Run<byte[]?>(async () =>
        {
            using var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            try
            {
                await socket.SendToAsync(query, SocketFlags.None, new IPEndPoint(server, 53), timeout.Token);
                var buffer = new byte[4096];
                var got = await socket.ReceiveAsync(buffer, SocketFlags.None, timeout.Token);
                return buffer[..got];
            }
            catch (Exception) { return null; }
        });
    }

    /// <summary>Um servidor DNS do computador que nao seja ele mesmo nem a TAP.</summary>
    private static IPAddress? HostDnsServer()
    {
        foreach (var adapter in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (adapter.OperationalStatus != OperationalStatus.Up || adapter.NetworkInterfaceType == NetworkInterfaceType.Loopback ||
                adapter.Name.Contains("LasecSimul", StringComparison.OrdinalIgnoreCase))
                continue;
            foreach (var server in adapter.GetIPProperties().DnsAddresses)
            {
                if (server.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(server)) return server;
            }
        }
        return null;
    }

    // ------------------------------------------------------------------ ping

    private async Task Echo(Route path, byte[] icmp)
    {
        try
        {
            using var ping = new Ping();
            var data = icmp.AsSpan(8).ToArray();
            var reply = await ping.SendPingAsync(Address(path.RemoteIp), 3000,
                                                 data.Length > 1400 ? data[..1400] : data);
            if (reply.Status != IPStatus.Success) return;
            var answer = new byte[icmp.Length];
            icmp.CopyTo(answer, 0);
            answer[0] = 0; // echo reply, o mesmo id, sequencia e dados
            answer[2] = answer[3] = 0;
            BinaryPrimitives.WriteUInt16BigEndian(answer.AsSpan(2), Checksum(answer, 0));
            await path.Reply(Ipv4Frame(path, Icmp, answer));
        }
        catch (Exception ex) when (ex is PingException or InvalidOperationException or ObjectDisposedException) { }
    }

    // ------------------------------------------------------------------ os quadros

    private byte[] TcpFrame(Route path, ushort fromPort, ushort toPort, uint seq, uint ack, byte flags, ushort window,
                            ReadOnlySpan<byte> data, bool mss = false)
    {
        var header = mss ? 24 : 20;
        var tcp = new byte[header + data.Length];
        BinaryPrimitives.WriteUInt16BigEndian(tcp, fromPort);
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(2), toPort);
        BinaryPrimitives.WriteUInt32BigEndian(tcp.AsSpan(4), seq);
        BinaryPrimitives.WriteUInt32BigEndian(tcp.AsSpan(8), ack);
        tcp[12] = (byte)(header / 4 << 4);
        tcp[13] = flags;
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(14), window);
        if (mss)
        {
            tcp[20] = 2;
            tcp[21] = 4;
            BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(22), OurMss);
        }
        data.CopyTo(tcp.AsSpan(header));
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(16), PseudoChecksum(path.RemoteIp, path.EspIp, Tcp, tcp));
        return Ipv4Frame(path, Tcp, tcp);
    }

    private byte[] UdpFrame(Route path, ushort fromPort, ushort toPort, ReadOnlySpan<byte> data)
    {
        var udp = new byte[8 + data.Length];
        BinaryPrimitives.WriteUInt16BigEndian(udp, fromPort);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(2), toPort);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(4), (ushort)udp.Length);
        data.CopyTo(udp.AsSpan(8));
        var sum = PseudoChecksum(path.RemoteIp, path.EspIp, Udp, udp);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(6), sum == 0 ? (ushort)0xffff : sum);
        return Ipv4Frame(path, Udp, udp);
    }

    /// <summary>Do destino (RemoteIp) para o ESP32, com os MACs do quadro que o ESP32 mandou, trocados.</summary>
    private byte[] Ipv4Frame(Route path, byte proto, byte[] payload)
    {
        var frame = new byte[14 + 20 + payload.Length];
        path.EspMac.CopyTo(frame, 0);
        path.GatewayMac.CopyTo(frame, 6);
        frame[12] = 0x08;
        var ip = frame.AsSpan(14, 20);
        ip[0] = 0x45;
        BinaryPrimitives.WriteUInt16BigEndian(ip[2..], (ushort)(20 + payload.Length));
        BinaryPrimitives.WriteUInt16BigEndian(ip[4..], (ushort)Interlocked.Increment(ref _ipId));
        ip[8] = 64;
        ip[9] = proto;
        BinaryPrimitives.WriteUInt32BigEndian(ip[12..], path.RemoteIp);
        BinaryPrimitives.WriteUInt32BigEndian(ip[16..], path.EspIp);
        BinaryPrimitives.WriteUInt16BigEndian(ip[10..], Checksum(frame.AsSpan(14, 20), 0));
        payload.CopyTo(frame, 34);
        return frame;
    }

    private static ushort PseudoChecksum(uint src, uint dst, byte proto, ReadOnlySpan<byte> segment)
    {
        uint sum = (src >> 16) + (src & 0xffff) + (dst >> 16) + (dst & 0xffff) + proto + (uint)segment.Length;
        return Checksum(segment, sum);
    }

    private static ushort Checksum(ReadOnlySpan<byte> bytes, uint sum)
    {
        var i = 0;
        for (; i + 1 < bytes.Length; i += 2) sum += (uint)(bytes[i] << 8 | bytes[i + 1]);
        if (i < bytes.Length) sum += (uint)(bytes[i] << 8);
        while (sum >> 16 != 0) sum = (sum & 0xffff) + (sum >> 16);
        return (ushort)~sum;
    }
}

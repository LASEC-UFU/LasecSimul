using System.Buffers.Binary;
using System.Net;
using System.Net.Sockets;

namespace LasecSimul.NetworkGateway;

/// <summary>
/// The softAP networks of the gateway (SoftAp.cs) with three QEMUs played over loopback: an AP board, a board of the
/// same simulation that joins it, and a board of another simulation that must see nothing; the computer is the TAP.
/// </summary>
internal static class SoftApSelfTest
{
    private static readonly byte[] ApBoard = { 0x02, 0x4c, 42, 7, 0x10, 0x00 };   // the board's own MAC
    private static readonly byte[] Bssid = { 0x02, 0x4c, 42, 7, 0x10, 0x01 };     // its AP (base + 1)
    private static readonly byte[] Station = { 0x02, 0x4c, 42, 8, 0x20, 0x00 };
    private static readonly byte[] Stranger = { 0x02, 0x4c, 42, 9, 0x30, 0x00 };
    private static readonly byte[] LabMac = { 0x02, 0x4c, 42, 7, 0xfe, 0x01 };
    private static readonly byte[] TapMac = { 0x02, 0x4c, 42, 7, 0xfe, 0x02 };
    private static readonly byte[] PcMac = { 0x00, 0xff, 0x11, 0x22, 0x33, 0x44 };
    private static readonly byte[] PcIp = { 10, 42, 0, 1 };
    private static readonly byte[] LabIp = { 10, 42, 7, 1 };
    private static readonly byte[] ApIp = { 192, 168, 4, 1 };
    private static readonly byte[] StationIp = { 192, 168, 4, 2 };

    private sealed class Peer : IDisposable
    {
        public required Program.QemuClient Client; // what the gateway writes to
        public required NetworkStream Remote;      // what the "QEMU" reads
        public void Dispose() { Client.Dispose(); Remote.Dispose(); }

        public async Task<byte[]?> Receive(int timeoutMs = 3000)
        {
            using var cancel = new CancellationTokenSource(timeoutMs);
            try
            {
                var header = new byte[4];
                await Remote.ReadExactlyAsync(header, cancel.Token);
                var frame = new byte[BinaryPrimitives.ReadUInt32BigEndian(header)];
                await Remote.ReadExactlyAsync(frame, cancel.Token);
                return frame;
            }
            catch (OperationCanceledException) { return null; }
        }

        /// <summary>Reads until the line is quiet: what came before a check is not part of it.</summary>
        public async Task Drain()
        {
            while (await Receive(300) is not null) { }
        }

        /// <summary>The next frame that is not the AP list (sent to everyone whenever it changes).</summary>
        public async Task<byte[]?> ReceiveNotList(int timeoutMs = 3000)
        {
            while (true)
            {
                var frame = await Receive(timeoutMs);
                if (frame is null || !SoftAp.TryParseControl(frame, out var type, out _) || type != 16) return frame;
            }
        }
    }

    public static async Task<bool> Run()
    {
        var failures = 0;
        void Check(bool condition, string what)
        {
            Console.WriteLine($"  {(condition ? "ok   " : "FALHA")} softAP: {what}");
            if (!condition) failures++;
        }

        CheckTranslation(Check);

        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        var port = ((IPEndPoint)listener.LocalEndpoint).Port;
        async Task<Peer> Connect(int id)
        {
            var remote = new TcpClient();
            await remote.ConnectAsync(IPAddress.Loopback, port);
            var server = await listener.AcceptTcpClientAsync();
            return new Peer { Client = new Program.QemuClient(id, server), Remote = remote.GetStream() };
        }
        using var ap = await Connect(1);
        using var station = await Connect(2);
        using var stranger = await Connect(3);
        listener.Stop();
        var tap = new List<byte[]>();
        var peers = new[] { ap, station, stranger };
        using var softAp = new SoftAp(frame => { lock (tap) tap.Add(frame); return Task.CompletedTask; },
                                      () => peers.Select(peer => peer.Client), _ => { });

        // With no AP, a board that connects or leaves puts no frame on the network.
        await softAp.ClientConnectedAsync(stranger.Client);
        softAp.ClientGone(stranger.Client);
        Check(await stranger.Receive(300) is null && await station.Receive(50) is null, "sem AP, nenhum quadro de controle");

        // A board of the same simulation joins "AulaAP" before the AP exists: its QEMU answers any name, so it is in
        // the lab network for now.
        await softAp.TryHandleFromClientAsync(station.Client, Control(Station, 3, Group(1), Station, new[] { (byte)6 }, "AulaAP"u8.ToArray()));
        Check(!await softAp.TryHandleFromClientAsync(station.Client, Udp(Broadcast, Station, new byte[4], new byte[] { 255, 255, 255, 255 }, 68, 67)),
              "antes do AP, a placa que pediu o SSID fica no laboratorio");

        // The AP comes up: the lab station and that board are registered in it, the board is sent to join again,
        // and everyone gets the list.
        await softAp.TryHandleFromClientAsync(ap.Client, Control(ApBoard, 1, Group(1), Bssid, new byte[] { 6, 6 }, "AulaAP"u8.ToArray()));
        var add = await ap.ReceiveNotList();
        Check(IsControl(add, 17, LabMac), "a estacao do laboratorio entra no AP");
        Check(IsControl(await ap.ReceiveNotList(), 17, Station), "a placa que ja' pedia o SSID entra no AP");
        Check(IsControl(await station.ReceiveNotList(), 20, Station), "e o QEMU dela a manda reconectar (DHCP de novo, agora no AP)");
        var list = await stranger.Receive();
        Check(list is not null && SoftAp.TryParseControl(list, out var lt, out var lb) && lt == 16 && lb.Span[0] == 1,
              "a lista de APs vai para todos (cada QEMU fica com os do seu grupo)");

        // Associated, the lab station asks the AP for an address.
        await softAp.TryHandleFromClientAsync(ap.Client, Control(ApBoard, 4, Bssid, LabMac));
        var discover = await ap.ReceiveNotList();
        Check(discover is not null && IsDhcp(discover, 1), "DHCP DISCOVER da estacao do laboratorio ao AP");
        var xid = discover is null ? 0u : BinaryPrimitives.ReadUInt32BigEndian(discover.AsSpan(42 + 4));
        await softAp.TryHandleFromClientAsync(ap.Client, DhcpReply(2, xid));
        var request = await ap.ReceiveNotList();
        Check(request is not null && IsDhcp(request, 3), "DHCP REQUEST depois da oferta");
        await softAp.TryHandleFromClientAsync(ap.Client, DhcpReply(5, xid));
        var info = await ap.ReceiveNotList();
        Check(info is not null && SoftAp.TryParseControl(info, out var it, out var ib) && it == 19 &&
              ib.Span.Slice(6, 4).SequenceEqual(LabIp) && ib.Span.Slice(10, 4).SequenceEqual(ApIp),
              "o QEMU do AP fica sabendo do 10.42.7.1 -> 192.168.4.1");

        // The computer: ARP for 10.42.7.1, then TCP to it, translated to the AP and back.
        Check(await softAp.TryHandleFromTapAsync(Arp(1, PcMac, PcIp, LabIp)), "o ARP do computador pelo 10.42.7.1 e' do AP");
        byte[]? arpReply;
        lock (tap) { arpReply = tap.LastOrDefault(); tap.Clear(); }
        Check(arpReply is not null && arpReply.AsSpan(22, 6).SequenceEqual(TapMac) && arpReply.AsSpan(28, 4).SequenceEqual(LabIp),
              "resposta ARP com o MAC do AP na TAP");
        await softAp.TryHandleFromTapAsync(Tcp(TapMac, PcMac, PcIp, LabIp, 50000, 80));
        var toAp = await ap.ReceiveNotList();
        Check(toAp is not null && toAp.AsSpan(26, 4).SequenceEqual(StationIp) && toAp.AsSpan(30, 4).SequenceEqual(ApIp) &&
              toAp.AsSpan(0, 6).SequenceEqual(Bssid) && toAp.AsSpan(6, 6).SequenceEqual(LabMac) && ChecksumsValid(toAp),
              "TCP do computador chega ao AP como da estacao do laboratorio (somas conferem)");
        await softAp.TryHandleFromClientAsync(ap.Client, Tcp(LabMac, Bssid, ApIp, StationIp, 80, 50000));
        byte[]? back;
        lock (tap) back = tap.LastOrDefault();
        Check(back is not null && back.AsSpan(26, 4).SequenceEqual(LabIp) && back.AsSpan(30, 4).SequenceEqual(PcIp) &&
              back.AsSpan(0, 6).SequenceEqual(PcMac) && back.AsSpan(6, 6).SequenceEqual(TapMac) && ChecksumsValid(back),
              "a resposta do AP volta ao computador como do 10.42.7.1");

        // The board joins again: already the AP's, nothing changes there; its frames go only to the AP.
        await softAp.TryHandleFromClientAsync(station.Client, Control(Station, 3, Group(1), Station, new[] { (byte)6 }, "AulaAP"u8.ToArray()));
        Check(await ap.ReceiveNotList(300) is null, "reassociar ao mesmo AP nao tira a placa dele");
        var dhcpOfStation = Udp(Broadcast, Station, new byte[4], new byte[] { 255, 255, 255, 255 }, 68, 67);
        Check(await softAp.TryHandleFromClientAsync(station.Client, dhcpOfStation), "o DHCP da placa e' do AP (nao do gateway)");
        Check((await ap.ReceiveNotList())?.AsSpan(6, 6).SequenceEqual(Station) == true, "o quadro da placa chega ao AP");
        await station.Drain(); // the AP's broadcasts so far (the lab station's DHCP) also reached it, as they should
        await softAp.TryHandleFromClientAsync(ap.Client, Udp(Broadcast, Bssid, ApIp, new byte[] { 255, 255, 255, 255 }, 67, 68));
        var heard = await station.ReceiveNotList();
        Check(heard?.AsSpan(6, 6).SequenceEqual(Bssid) == true && heard[23] == 17, "o broadcast do AP chega a' placa");
        Check(await stranger.ReceiveNotList(300) is null, "a placa de outra simulacao nao ve nada da rede do AP");

        // Another simulation's board asking for the same SSID does not join: its frames are the lab network's.
        await softAp.TryHandleFromClientAsync(stranger.Client, Control(Stranger, 3, Group(2), Stranger, new[] { (byte)6 }, "AulaAP"u8.ToArray()));
        Check(await ap.ReceiveNotList(300) is null, "outro grupo com o mesmo SSID nao entra no AP");
        Check(!await softAp.TryHandleFromClientAsync(stranger.Client, Udp(Broadcast, Stranger, new byte[4], new byte[] { 255, 255, 255, 255 }, 68, 67)),
              "e o DHCP dela continua sendo o do laboratorio");

        // The AP goes: its board is sent to join again, and 10.42.7.1 is nobody's.
        softAp.ClientGone(ap.Client);
        Check(IsControl(await station.ReceiveNotList(), 20, Station), "sem o AP, a placa e' mandada reconectar");
        Check(!await softAp.TryHandleFromTapAsync(Arp(1, PcMac, PcIp, LabIp)), "sem o AP, ninguem responde pelo 10.42.7.1");
        return failures == 0;
    }

    private static void CheckTranslation(Action<bool, string> check)
    {
        var udp = Udp(Bssid, LabMac, StationIp, ApIp, 4000, 53);
        SoftAp.TranslateForTest(udp, PcIp, LabIp);
        check(ChecksumsValid(udp) && udp.AsSpan(26, 4).SequenceEqual(PcIp), "traducao UDP refaz as somas");
    }

    private static readonly byte[] Broadcast = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

    private static byte[] Group(uint group)
    {
        var bytes = new byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(bytes, group);
        return bytes;
    }

    /// <summary>A control frame as QEMU sends it: from the board's MAC, type, then the pieces of the body.</summary>
    private static byte[] Control(byte[] from, byte type, params byte[][] parts)
    {
        var body = parts.SelectMany(part => part).ToArray();
        var frame = SoftAp.ControlForTest(type, body);
        from.CopyTo(frame, 6);
        return frame;
    }

    private static bool IsControl(byte[]? frame, byte type, byte[] mac) =>
        frame is not null && SoftAp.TryParseControl(frame, out var t, out var body) && t == type && body.Span[..6].SequenceEqual(mac);

    private static bool IsDhcp(byte[] frame, byte type) =>
        frame.Length > 42 + 240 && frame[23] == 17 && frame[34] == 0 && frame[35] == 68 && frame[42] == 1 &&
        frame.AsSpan(42 + 240).IndexOf(new byte[] { 53, 1, type }) >= 0 && frame.AsSpan(6, 6).SequenceEqual(LabMac);

    private static byte[] DhcpReply(byte type, uint xid)
    {
        var options = new byte[] { 53, 1, type, 54, 4, 192, 168, 4, 1, 1, 4, 255, 255, 255, 0, 255 };
        var payload = new byte[240 + options.Length];
        payload[0] = 2; payload[1] = 1; payload[2] = 6;
        BinaryPrimitives.WriteUInt32BigEndian(payload.AsSpan(4), xid);
        StationIp.CopyTo(payload, 16);
        LabMac.CopyTo(payload, 28);
        payload[236] = 0x63; payload[237] = 0x82; payload[238] = 0x53; payload[239] = 0x63;
        options.CopyTo(payload, 240);
        var frame = Udp(Broadcast, Bssid, ApIp, new byte[] { 255, 255, 255, 255 }, 67, 68, payload);
        return frame;
    }

    private static byte[] Arp(ushort op, byte[] mac, byte[] ip, byte[] target)
    {
        var frame = new byte[42];
        Broadcast.CopyTo(frame, 0);
        mac.CopyTo(frame, 6);
        frame[12] = 0x08; frame[13] = 0x06;
        frame[15] = 1; frame[16] = 0x08; frame[18] = 6; frame[19] = 4; frame[21] = (byte)op;
        mac.CopyTo(frame, 22);
        ip.CopyTo(frame, 28);
        target.CopyTo(frame, 38);
        return frame;
    }

    private static byte[] Ip(byte[] dst, byte[] src, byte[] from, byte[] to, byte protocol, byte[] transport)
    {
        var frame = new byte[34 + transport.Length];
        dst.CopyTo(frame, 0);
        src.CopyTo(frame, 6);
        frame[12] = 0x08;
        frame[14] = 0x45; frame[22] = 64; frame[23] = protocol;
        BinaryPrimitives.WriteUInt16BigEndian(frame.AsSpan(16), (ushort)(20 + transport.Length));
        from.CopyTo(frame, 26);
        to.CopyTo(frame, 30);
        transport.CopyTo(frame, 34);
        BinaryPrimitives.WriteUInt16BigEndian(frame.AsSpan(24), SoftAp.ChecksumForTest(frame, 14, 20));
        return frame;
    }

    private static byte[] Udp(byte[] dst, byte[] src, byte[] from, byte[] to, ushort sport, ushort dport, byte[]? payload = null)
    {
        payload ??= new byte[] { 1, 2, 3, 4, 5 };
        var udp = new byte[8 + payload.Length];
        BinaryPrimitives.WriteUInt16BigEndian(udp, sport);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(2), dport);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(4), (ushort)udp.Length);
        payload.CopyTo(udp, 8);
        var frame = Ip(dst, src, from, to, 17, udp);
        BinaryPrimitives.WriteUInt16BigEndian(frame.AsSpan(40), SoftAp.TransportChecksumForTest(frame, 34, udp.Length, 17));
        return frame;
    }

    private static byte[] Tcp(byte[] dst, byte[] src, byte[] from, byte[] to, ushort sport, ushort dport)
    {
        var tcp = new byte[20];
        BinaryPrimitives.WriteUInt16BigEndian(tcp, sport);
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(2), dport);
        tcp[12] = 0x50; tcp[13] = 0x02; // SYN
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(14), 64240);
        var frame = Ip(dst, src, from, to, 6, tcp);
        BinaryPrimitives.WriteUInt16BigEndian(frame.AsSpan(50), SoftAp.TransportChecksumForTest(frame, 34, tcp.Length, 6));
        return frame;
    }

    /// <summary>IP header and TCP/UDP checksums as a receiver checks them: the sum over them comes out 0.</summary>
    private static bool ChecksumsValid(byte[] frame)
    {
        if (SoftAp.ChecksumForTest(frame, 14, 20) != 0) return false;
        var length = BinaryPrimitives.ReadUInt16BigEndian(frame.AsSpan(16)) - 20;
        return frame[23] is not (6 or 17) || SoftAp.TransportChecksumForTest(frame, 34, length, frame[23]) == 0;
    }
}

using System.Buffers.Binary;

namespace LasecSimul.NetworkGateway;

/// <summary>
/// softAP: a board whose firmware called WiFi.softAP(). Its QEMU (hw/misc/esp32_wifi_transparent.c) plays, for the
/// firmware, the stations that join the AP from outside, and talks to the gateway with control frames (EtherType
/// 0x88B5, "LSAP"). Each AP has a network of its own: the AP, the boards of the same simulation that joined its SSID,
/// and one lab station of the gateway. Nothing of it reaches the lab network or the internet; the DHCP of the boards
/// that joined comes from the AP's own server. The lab station takes an address from the AP too, and the computer
/// reaches the AP at 10.&lt;namespace&gt;.&lt;slot&gt;.1 on the TAP: a 1:1 translation to the AP's address.
/// </summary>
internal sealed class SoftAp : IDisposable
{
    public const ushort ControlEtherType = 0x88B5;
    private const byte ControlVersion = 1;
    private const byte ApUp = 1, ApDown = 2, StaSsid = 3, StaJoined = 4;      // from QEMU
    private const byte ApList = 16, ApStaAdd = 17, ApStaDel = 18, ApInfo = 19, StaReconnect = 20; // to QEMU
    private static readonly byte[] Magic = "LSAP"u8.ToArray();
    private static readonly byte[] Broadcast = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

    private sealed class LabStation
    {
        public ulong Mac;               // the station the AP sees: 02:4c:<ns>:<slot>:fe:01
        public ulong TapMac;            // the AP's address on the TAP answers with 02:4c:<ns>:<slot>:fe:02
        public byte[] LabIp = new byte[4];
        public bool Associated;
        public byte[]? StationIp, ApIp; // from the AP's DHCP
        public ulong ApMac;
        public uint Xid;
        public int Tries;
        public DateTime NextTry;
        public bool Offered;
        public ulong PcMac;             // who talked to the AP from the TAP last: the replies go there
        public byte[]? PcIp;
    }

    private sealed class ApNetwork
    {
        public required Program.QemuClient Client;
        public uint Group;
        public ulong Bssid;
        public byte Channel;
        public byte[] Ssid = Array.Empty<byte>();
        public readonly HashSet<ulong> Stations = new(); // boards that joined (their station MAC)
        public required LabStation Lab;
    }

    private sealed record StationNetwork(Program.QemuClient Client, uint Group, byte[] Ssid);

    private readonly object _gate = new();
    private readonly Dictionary<ulong, ApNetwork> _aps = new();             // by BSSID
    private readonly Dictionary<ulong, StationNetwork> _stations = new();   // the network each station joined
    private readonly Dictionary<ushort, ulong> _labSlots = new();           // 10.<ns>.<slot>.1 -> BSSID
    private readonly Func<byte[], Task>? _writeTap;
    private readonly Func<IEnumerable<Program.QemuClient>> _clients;
    private readonly Action<string> _log;
    private readonly CancellationTokenSource _stop = new();

    public SoftAp(Func<byte[], Task>? writeTap, Func<IEnumerable<Program.QemuClient>> clients, Action<string> log)
    {
        _writeTap = writeTap;
        _clients = clients;
        _log = log;
        _ = Task.Run(RetryLoop);
    }

    public void Dispose() => _stop.Cancel();

    // ---- from the boards ----

    /// <summary>True if the frame was the softAP's: a control frame, or one of an AP's network.</summary>
    public async Task<bool> TryHandleFromClientAsync(Program.QemuClient source, byte[] frame)
    {
        if (TryParseControl(frame, out var type, out var body))
        {
            await OnControlAsync(source, Mac(frame, 6), type, body);
            return true;
        }
        var sends = new List<(Program.QemuClient client, byte[] frame)>();
        var tap = new List<byte[]>();
        lock (_gate)
        {
            var sourceMac = Mac(frame, 6);
            var destination = Mac(frame, 0);
            if (_stations.TryGetValue(sourceMac, out var joined) && FindAp(joined.Group, joined.Ssid) is { } target)
            {
                // A board that joined an AP: all of its traffic is the AP's.
                if (target.Stations.Contains(sourceMac)) sends.Add((target.Client, frame));
            }
            else if (_aps.TryGetValue(sourceMac, out var ap))
            {
                // The AP's own frames: to its stations and to the lab station, never to the lab network.
                var group = IsGroup(frame[0]);
                if (group || destination == ap.Lab.Mac) OnFromAp(ap, frame, tap, sends);
                foreach (var station in ap.Stations)
                    if ((group || destination == station) && _stations.TryGetValue(station, out var member))
                        sends.Add((member.Client, frame));
            }
            else return false;
        }
        // In order, one by one: a client sees its frames as they came.
        foreach (var (client, out_) in sends) await client.Send(out_);
        if (_writeTap is not null) foreach (var out_ in tap) await _writeTap(out_);
        return true;
    }

    private async Task OnControlAsync(Program.QemuClient source, ulong board, byte type, ReadOnlyMemory<byte> body)
    {
        var sends = OnControl(source, board, type, body.Span, out var list);
        foreach (var (client, frame) in sends) await client.Send(frame);
        if (list) await SendApListAsync(null);
    }

    private List<(Program.QemuClient client, byte[] frame)> OnControl(Program.QemuClient source, ulong board, byte type,
                                                                      ReadOnlySpan<byte> b, out bool list)
    {
        var sends = new List<(Program.QemuClient client, byte[] frame)>();
        list = false;
        lock (_gate)
        {
            switch (type)
            {
                case ApUp when b.Length >= 12 && b.Length >= 12 + b[11]:
                {
                    var group = BinaryPrimitives.ReadUInt32BigEndian(b);
                    var bssid = Mac(b[4..10]);
                    if (!_aps.TryGetValue(bssid, out var ap))
                    {
                        // The board's own MAC (02:4c:<namespace>:<slot>:..., McuController) says where it is; the
                        // BSSID is derived from it by the firmware, not always in the same way.
                        var ns = (byte)(board >> 24);
                        var slot = LabSlot(ns, (byte)(board >> 16), bssid);
                        var lab = new LabStation
                        {
                            Mac = MacOf(0x02, 0x4c, ns, slot, 0xfe, 0x01),
                            TapMac = MacOf(0x02, 0x4c, ns, slot, 0xfe, 0x02),
                            LabIp = new byte[] { 10, ns, slot, 1 },
                        };
                        ap = new ApNetwork { Client = source, Bssid = bssid, Lab = lab };
                        _aps[bssid] = ap;
                    }
                    ap.Client = source;
                    ap.Group = group;
                    ap.Channel = b[10];
                    ap.Ssid = b.Slice(12, b[11]).ToArray();
                    _log($"softAP '{Text(ap.Ssid)}' (BSSID {MacText(bssid)}): no laboratório em {IpText(ap.Lab.LabIp)}");
                    sends.Add((source, Control(ApStaAdd, MacBytes(ap.Lab.Mac))));
                    // Boards of the same simulation that had joined this SSID before the AP came up (their QEMU answers
                    // any name: they were in the lab network). Sent away, they join again, now this AP's network.
                    foreach (var (station, joined) in _stations)
                        if (joined.Group == group && joined.Ssid.AsSpan().SequenceEqual(ap.Ssid) && ap.Stations.Add(station))
                        {
                            sends.Add((source, Control(ApStaAdd, MacBytes(station))));
                            sends.Add((joined.Client, Control(StaReconnect, MacBytes(station))));
                        }
                    list = true;
                    break;
                }
                case ApDown when b.Length >= 10:
                    RemoveAp(Mac(b[4..10]), sends);
                    list = true;
                    break;
                case StaSsid when b.Length >= 11 && b.Length >= 11 + b[10]:
                {
                    var group = BinaryPrimitives.ReadUInt32BigEndian(b);
                    var station = Mac(b[4..10]);
                    var ssid = b.Slice(11, b[10]).ToArray();
                    var target = ssid.Length == 0 ? null : FindAp(group, ssid);
                    // Joining the same AP again changes nothing there; any other AP it was in lets it go.
                    foreach (var ap in _aps.Values.Where(ap => ap != target && ap.Stations.Remove(station)))
                        sends.Add((ap.Client, Control(ApStaDel, MacBytes(station))));
                    _stations.Remove(station);
                    if (ssid.Length == 0) break;
                    _stations[station] = new StationNetwork(source, group, ssid);
                    if (target is not null && target.Stations.Add(station))
                        sends.Add((target.Client, Control(ApStaAdd, MacBytes(station))));
                    break;
                }
                case StaJoined when b.Length >= 12:
                {
                    if (_aps.TryGetValue(Mac(b[..6]), out var ap) && Mac(b[6..12]) == ap.Lab.Mac && !ap.Lab.Associated)
                    {
                        ap.Lab.Associated = true;
                        ap.Lab.Tries = 0;
                        ap.Lab.NextTry = DateTime.UtcNow; // the DHCP of the lab station starts now
                    }
                    break;
                }
            }
        }
        return sends;
    }

    /// <summary>A board disconnected: its APs go, and its stations leave the networks they joined.</summary>
    public void ClientGone(Program.QemuClient client)
    {
        var sends = new List<(Program.QemuClient client, byte[] frame)>();
        bool apGone;
        lock (_gate)
        {
            var gone = _aps.Where(entry => ReferenceEquals(entry.Value.Client, client)).Select(entry => entry.Key).ToArray();
            apGone = gone.Length > 0;
            foreach (var bssid in gone) RemoveAp(bssid, sends);
            foreach (var station in _stations.Where(entry => ReferenceEquals(entry.Value.Client, client)).Select(entry => entry.Key).ToArray())
            {
                _stations.Remove(station);
                foreach (var ap in _aps.Values) ap.Stations.Remove(station);
            }
        }
        if (!apGone) return; // the list only changes when an AP leaves
        _ = Task.Run(async () =>
        {
            foreach (var (target, frame) in sends.Where(send => !ReferenceEquals(send.client, client))) await target.Send(frame);
            await SendApListAsync(null);
        });
    }

    public Task ClientConnectedAsync(Program.QemuClient client)
    {
        lock (_gate)
            if (_aps.Count == 0) return Task.CompletedTask; // no AP, nothing to say
        return SendApListAsync(client);
    }

    // ---- from the computer (the TAP) ----

    /// <summary>True if the frame was for the lab address of an AP (its ARP, or IPv4 to it).</summary>
    public async Task<bool> TryHandleFromTapAsync(byte[] frame)
    {
        (Program.QemuClient client, byte[] frame)? send = null;
        byte[]? reply = null;
        lock (_gate)
        {
            if (frame.Length >= 42 && frame[12] == 0x08 && frame[13] == 0x06 && ReadUInt16(frame, 20) == 1)
            {
                var ap = ApOfLabIp(frame.AsSpan(38, 4));
                if (ap is null) return false;
                reply = ArpReply(frame, ap.Lab.TapMac, ap.Lab.LabIp);
            }
            else if (frame.Length >= 34 && frame[12] == 0x08 && frame[13] == 0x00 && (frame[14] >> 4) == 4)
            {
                var ap = ApOfLabIp(frame.AsSpan(30, 4));
                if (ap is null) return false;
                var lab = ap.Lab;
                if (lab.StationIp is null || lab.ApIp is null) return true; // still joining: dropped
                lab.PcMac = Mac(frame, 6);
                lab.PcIp = frame.AsSpan(26, 4).ToArray();
                var copy = (byte[])frame.Clone();
                WriteMac(copy, 0, lab.ApMac);
                WriteMac(copy, 6, lab.Mac);
                Translate(copy, lab.StationIp, lab.ApIp);
                send = (ap.Client, copy);
            }
            else return false;
        }
        if (reply is not null && _writeTap is not null) await _writeTap(reply);
        if (send is { } s) await s.client.Send(s.frame);
        return true;
    }

    // ---- the lab station ----

    /// <summary>A frame of the AP for the lab station (or for all): its DHCP, its ARP, the replies to the computer.</summary>
    private void OnFromAp(ApNetwork ap, byte[] frame, List<byte[]> tap, List<(Program.QemuClient client, byte[] frame)> sends)
    {
        var lab = ap.Lab;
        if (frame.Length >= 42 && frame[12] == 0x08 && frame[13] == 0x06)
        {
            // The AP asks who has the lab station's address.
            if (ReadUInt16(frame, 20) == 1 && lab.StationIp is not null && frame.AsSpan(38, 4).SequenceEqual(lab.StationIp))
                sends.Add((ap.Client, ArpReply(frame, lab.Mac, lab.StationIp)));
            return;
        }
        if (frame.Length < 34 || frame[12] != 0x08 || frame[13] != 0x00 || (frame[14] >> 4) != 4) return;
        if (TryReadDhcpReply(frame, lab.Xid, out var messageType, out var yiaddr, out var server))
        {
            if (messageType == 2 && !lab.Offered)
            {
                lab.Offered = true;
                sends.Add((ap.Client, DhcpRequest(lab, yiaddr, server)));
            }
            else if (messageType == 5)
            {
                lab.StationIp = yiaddr;
                lab.ApIp = server;
                lab.ApMac = Mac(frame, 6);
                _log($"softAP '{Text(ap.Ssid)}': {IpText(lab.LabIp)} leva a {IpText(server)} (estação do laboratório {IpText(yiaddr)})");
                sends.Add((ap.Client, Control(ApInfo, MacBytes(ap.Bssid).Concat(lab.LabIp).Concat(server).ToArray())));
            }
            return;
        }
        // A reply of the AP to the computer: back to the lab address.
        if (lab.StationIp is null || lab.ApIp is null || lab.PcIp is null) return;
        if (!frame.AsSpan(30, 4).SequenceEqual(lab.StationIp) || !frame.AsSpan(26, 4).SequenceEqual(lab.ApIp)) return;
        var copy = (byte[])frame.Clone();
        WriteMac(copy, 0, lab.PcMac);
        WriteMac(copy, 6, lab.TapMac);
        Translate(copy, source: lab.LabIp, destination: lab.PcIp);
        tap.Add(copy);
    }

    private async Task RetryLoop()
    {
        while (!_stop.IsCancellationRequested)
        {
            try { await Task.Delay(500, _stop.Token); } catch (OperationCanceledException) { return; }
            var sends = new List<(Program.QemuClient client, byte[] frame)>();
            lock (_gate)
            {
                foreach (var ap in _aps.Values)
                {
                    var lab = ap.Lab;
                    if (!lab.Associated || lab.StationIp is not null || DateTime.UtcNow < lab.NextTry) continue;
                    if (++lab.Tries > 20)
                    {
                        lab.Associated = false; // the AP never answered: joined again from the start
                        lab.Tries = 0;
                        sends.Add((ap.Client, Control(ApStaDel, MacBytes(lab.Mac))));
                        sends.Add((ap.Client, Control(ApStaAdd, MacBytes(lab.Mac))));
                        continue;
                    }
                    lab.Offered = false;
                    lab.Xid = (uint)Random.Shared.Next();
                    lab.NextTry = DateTime.UtcNow.AddSeconds(2);
                    sends.Add((ap.Client, DhcpDiscover(lab)));
                }
            }
            foreach (var (client, frame) in sends) await client.Send(frame);
        }
    }

    // ---- bookkeeping ----

    private ApNetwork? FindAp(uint group, byte[] ssid) =>
        _aps.Values.FirstOrDefault(ap => ap.Group == group && ap.Ssid.AsSpan().SequenceEqual(ssid));

    private ApNetwork? ApOfLabIp(ReadOnlySpan<byte> ip)
    {
        foreach (var ap in _aps.Values)
            if (ip.SequenceEqual(ap.Lab.LabIp)) return ap;
        return null;
    }

    /// <summary>The AP goes: its boards are sent away and join again (with no AP of that name, the lab network).</summary>
    private void RemoveAp(ulong bssid, List<(Program.QemuClient client, byte[] frame)> sends)
    {
        if (!_aps.Remove(bssid, out var ap)) return;
        foreach (var station in ap.Stations)
            if (_stations.TryGetValue(station, out var joined))
                sends.Add((joined.Client, Control(StaReconnect, MacBytes(station))));
        foreach (var key in _labSlots.Where(entry => entry.Value == bssid).Select(entry => entry.Key).ToArray())
            _labSlots.Remove(key);
        _log($"softAP '{Text(ap.Ssid)}' saiu do ar");
    }

    /// <summary>The slot asked for (the board's own), or the next free one: two students with the same exercise.</summary>
    private byte LabSlot(byte ns, byte wanted, ulong bssid)
    {
        ushort Key(int slot) => (ushort)((ns << 8) | (slot & 0xff));
        for (var n = 0; n < 256; n++)
            if (_labSlots.TryGetValue(Key(wanted + n), out var owner) && owner == bssid) return (byte)(wanted + n);
        for (var n = 0; n < 256; n++)
            if ((wanted + n & 0xff) != 0 && _labSlots.TryAdd(Key(wanted + n), bssid)) return (byte)(wanted + n);
        return wanted;
    }

    /// <summary>The APs of every simulation; each QEMU keeps only those of its own group.</summary>
    private async Task SendApListAsync(Program.QemuClient? only)
    {
        byte[] frame;
        lock (_gate)
        {
            var body = new List<byte> { (byte)Math.Min(_aps.Count, 255) };
            foreach (var ap in _aps.Values.Take(255))
            {
                var group = new byte[4];
                BinaryPrimitives.WriteUInt32BigEndian(group, ap.Group);
                body.AddRange(group);
                body.AddRange(MacBytes(ap.Bssid));
                body.Add(ap.Channel);
                body.Add((byte)ap.Ssid.Length);
                body.AddRange(ap.Ssid);
            }
            frame = Control(ApList, body.ToArray());
        }
        foreach (var client in only is null ? _clients() : new[] { only }) await client.Send(frame);
    }

    // ---- frames ----

    public static bool TryParseControl(byte[] frame, out byte type, out ReadOnlyMemory<byte> body)
    {
        type = 0;
        body = default;
        if (frame.Length < 20 || ReadUInt16(frame, 12) != ControlEtherType || !frame.AsSpan(14, 4).SequenceEqual(Magic) ||
            frame[18] != ControlVersion) return false;
        type = frame[19];
        body = frame.AsMemory(20);
        return true;
    }

    private static byte[] Control(byte type, byte[] body)
    {
        var frame = new byte[20 + body.Length];
        Broadcast.CopyTo(frame, 0);
        new byte[] { 0x02, 0x4c, 0x00, 0xff, 0xff, 0x02 }.CopyTo(frame, 6);
        WriteUInt16(frame, 12, ControlEtherType);
        Magic.CopyTo(frame, 14);
        frame[18] = ControlVersion;
        frame[19] = type;
        body.CopyTo(frame, 20);
        return frame;
    }

    private static byte[] ArpReply(byte[] request, ulong mac, byte[] ip)
    {
        var reply = new byte[42];
        request.AsSpan(6, 6).CopyTo(reply);
        WriteMac(reply, 6, mac);
        reply[12] = 0x08; reply[13] = 0x06;
        request.AsSpan(14, 6).CopyTo(reply.AsSpan(14));
        WriteUInt16(reply, 20, 2);
        WriteMac(reply, 22, mac);
        ip.CopyTo(reply, 28);
        request.AsSpan(22, 10).CopyTo(reply.AsSpan(32));
        return reply;
    }

    private static byte[] DhcpDiscover(LabStation lab)
    {
        var options = new List<byte> { 53, 1, 1, 55, 3, 1, 3, 6, 255 };
        return Dhcp(lab, options);
    }

    private static byte[] DhcpRequest(LabStation lab, byte[] requested, byte[] server)
    {
        var options = new List<byte> { 53, 1, 3, 50, 4 };
        options.AddRange(requested);
        options.AddRange(new byte[] { 54, 4 });
        options.AddRange(server);
        options.Add(255);
        return Dhcp(lab, options);
    }

    private static byte[] Dhcp(LabStation lab, List<byte> options)
    {
        var udpLength = 8 + 240 + options.Count;
        var frame = new byte[14 + 20 + udpLength];
        Broadcast.CopyTo(frame, 0);
        WriteMac(frame, 6, lab.Mac);
        frame[12] = 0x08; frame[13] = 0x00;
        frame[14] = 0x45; frame[22] = 64; frame[23] = 17;
        WriteUInt16(frame, 16, (ushort)(20 + udpLength));
        new byte[] { 255, 255, 255, 255 }.CopyTo(frame, 30);
        WriteUInt16(frame, 24, Checksum(frame, 14, 20, 0));
        WriteUInt16(frame, 34, 68);
        WriteUInt16(frame, 36, 67);
        WriteUInt16(frame, 38, (ushort)udpLength);
        var bootp = 42;
        frame[bootp] = 1; frame[bootp + 1] = 1; frame[bootp + 2] = 6;
        BinaryPrimitives.WriteUInt32BigEndian(frame.AsSpan(bootp + 4), lab.Xid);
        WriteUInt16(frame, bootp + 10, 0x8000); // the reply by broadcast: the station has no address yet
        WriteMac(frame, bootp + 28, lab.Mac);
        frame[bootp + 236] = 0x63; frame[bootp + 237] = 0x82; frame[bootp + 238] = 0x53; frame[bootp + 239] = 0x63;
        options.CopyTo(frame, bootp + 240);
        WriteUInt16(frame, 40, TransportChecksum(frame, 14, 34, udpLength, 17));
        return frame;
    }

    private static bool TryReadDhcpReply(byte[] frame, uint xid, out byte type, out byte[] yiaddr, out byte[] server)
    {
        type = 0;
        yiaddr = server = Array.Empty<byte>();
        var ihl = (frame[14] & 0x0f) * 4;
        var udp = 14 + ihl;
        if (frame[23] != 17 || frame.Length < udp + 8 + 240 || ReadUInt16(frame, udp) != 67 || ReadUInt16(frame, udp + 2) != 68)
            return false;
        var bootp = udp + 8;
        if (frame[bootp] != 2 || BinaryPrimitives.ReadUInt32BigEndian(frame.AsSpan(bootp + 4)) != xid) return false;
        yiaddr = frame.AsSpan(bootp + 16, 4).ToArray();
        server = frame.AsSpan(26, 4).ToArray(); // without option 54, the sender
        for (var at = bootp + 240; at < frame.Length && frame[at] != 255;)
        {
            if (frame[at] == 0) { at++; continue; }
            if (at + 2 > frame.Length || at + 2 + frame[at + 1] > frame.Length) break;
            if (frame[at] == 53 && frame[at + 1] >= 1) type = frame[at + 2];
            if (frame[at] == 54 && frame[at + 1] == 4) server = frame.AsSpan(at + 2, 4).ToArray();
            at += 2 + frame[at + 1];
        }
        return type is 2 or 5 or 6;
    }

    /// <summary>Rewrites the IPv4 addresses (source, destination) and the checksums that cover them.</summary>
    private static void Translate(byte[] frame, byte[] source, byte[] destination)
    {
        var ihl = (frame[14] & 0x0f) * 4;
        source.CopyTo(frame, 26);
        destination.CopyTo(frame, 30);
        WriteUInt16(frame, 24, 0);
        WriteUInt16(frame, 24, Checksum(frame, 14, ihl, 0));
        var total = ReadUInt16(frame, 16);
        var fragment = (ReadUInt16(frame, 20) & 0x1fff) != 0;
        var transport = 14 + ihl;
        var length = Math.Min(total, frame.Length - 14) - ihl;
        if (fragment || length < 8) return;
        var protocol = frame[23];
        var at = protocol switch { 6 when length >= 20 => transport + 16, 17 => transport + 6, _ => -1 };
        if (at < 0 || (protocol == 17 && ReadUInt16(frame, at) == 0)) return; // ICMP has no pseudo-header
        WriteUInt16(frame, at, 0);
        var sum = TransportChecksum(frame, 14, transport, length, protocol);
        WriteUInt16(frame, at, protocol == 17 && sum == 0 ? (ushort)0xffff : sum);
    }

    private static ushort TransportChecksum(byte[] frame, int ip, int transport, int length, byte protocol)
    {
        uint sum = 0;
        for (var i = 0; i < 8; i += 2) sum += (uint)((frame[ip + 12 + i] << 8) | frame[ip + 13 + i]);
        sum += protocol;
        sum += (uint)length;
        return Checksum(frame, transport, length, sum);
    }

    private static ushort Checksum(byte[] bytes, int offset, int length, uint sum)
    {
        for (var i = 0; i + 1 < length; i += 2) sum += (uint)((bytes[offset + i] << 8) | bytes[offset + i + 1]);
        if ((length & 1) != 0) sum += (uint)(bytes[offset + length - 1] << 8);
        while ((sum >> 16) != 0) sum = (sum & 0xffff) + (sum >> 16);
        return (ushort)~sum;
    }

    private static bool IsGroup(byte firstOctet) => (firstOctet & 1) != 0;
    private static ushort ReadUInt16(byte[] bytes, int offset) => (ushort)((bytes[offset] << 8) | bytes[offset + 1]);
    private static void WriteUInt16(byte[] bytes, int offset, ushort value) { bytes[offset] = (byte)(value >> 8); bytes[offset + 1] = (byte)value; }
    private static ulong Mac(byte[] frame, int offset) => Mac(frame.AsSpan(offset, 6));
    private static ulong Mac(ReadOnlySpan<byte> bytes)
    {
        ulong value = 0;
        for (var i = 0; i < 6; ++i) value = (value << 8) | bytes[i];
        return value;
    }
    private static ulong MacOf(byte a, byte b, byte c, byte d, byte e, byte f) => Mac(new[] { a, b, c, d, e, f });
    private static byte[] MacBytes(ulong mac) => Enumerable.Range(0, 6).Select(i => (byte)(mac >> (40 - 8 * i))).ToArray();
    private static void WriteMac(byte[] frame, int offset, ulong mac) => MacBytes(mac).CopyTo(frame, offset);
    private static string MacText(ulong mac) => string.Join(":", MacBytes(mac).Select(b => b.ToString("x2")));
    private static string IpText(byte[] ip) => string.Join(".", ip);
    private static string Text(byte[] ssid) => System.Text.Encoding.UTF8.GetString(ssid);

    // ---- self-test pieces (SoftApSelfTest) ----

    internal static byte[] ControlForTest(byte type, byte[] body) => Control(type, body);
    internal static void TranslateForTest(byte[] frame, byte[] source, byte[] destination) => Translate(frame, source, destination);
    internal static ushort ChecksumForTest(byte[] bytes, int offset, int length) => Checksum(bytes, offset, length, 0);
    internal static ushort TransportChecksumForTest(byte[] frame, int transport, int length, byte protocol) =>
        TransportChecksum(frame, 14, transport, length, protocol);
}

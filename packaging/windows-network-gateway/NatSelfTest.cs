using System.Buffers.Binary;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading.Channels;

namespace LasecSimul.NetworkGateway;

/// <summary>
/// A traducao para a internet (UserNat) contra servidores deste computador: um ESP32 de mentira (10.42.7.15) abre uma
/// conexao TCP, manda e recebe dentro da janela que anuncia, deixa de confirmar um segmento (que volta), fecha; manda UDP;
/// pergunta um nome ao DNS do gateway; e da' ping.
/// </summary>
internal static class NatSelfTest
{
    private static readonly byte[] EspMac = { 0x02, 0x4c, 42, 7, 0xaa, 0x55 };
    private static readonly byte[] GatewayMac = { 0x02, 0x4c, 42, 0xff, 0xff, 0x01 };
    private const uint EspIp = 0x0a2a070f;  // 10.42.7.15
    private const uint Loopback = 0x7f000001;
    private static readonly uint DnsIp = 0x0a2a0001; // 10.42.0.1

    public static async Task<bool> Run()
    {
        using var nat = new UserNat(_ => { }) { AllowLoopback = true };
        var inbox = Channel.CreateUnbounded<byte[]>();
        Task Reply(byte[] frame)
        {
            inbox.Writer.TryWrite(frame);
            return Task.CompletedTask;
        }
        var ok = true;
        void Check(bool passed, string what)
        {
            Console.WriteLine($"  {(passed ? "OK" : "FALHOU")}: {what}");
            ok &= passed;
        }
        async Task<byte[]?> Next(Func<byte[], bool> match, int ms = 3000)
        {
            using var timeout = new CancellationTokenSource(ms);
            try
            {
                while (true)
                {
                    var frame = await inbox.Reader.ReadAsync(timeout.Token);
                    if (match(frame)) return frame;
                }
            }
            catch (OperationCanceledException) { return null; }
        }

        Console.WriteLine("Traducao para a internet (UserNat)");
        Check(!await nat.TryHandleAsync(Ipv4(0x0a2a0001, 6, Tcp(5000, 80, 1, 0, 0x02, 1000, default)), Reply),
              "dentro da rede do laboratorio segue o caminho de sempre");

        // TCP: um servidor que devolve em maiusculas
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        var port = (ushort)((IPEndPoint)listener.LocalEndpoint).Port;
        _ = Task.Run(async () =>
        {
            while (true)
            {
                var client = await listener.AcceptTcpClientAsync();
                _ = Task.Run(async () =>
                {
                    using var _ = client;
                    var stream = client.GetStream();
                    var buffer = new byte[4096];
                    int read;
                    while ((read = await stream.ReadAsync(buffer)) > 0)
                        await stream.WriteAsync(Encoding.ASCII.GetBytes(Encoding.ASCII.GetString(buffer, 0, read).ToUpperInvariant()));
                });
            }
        });
        const ushort espPort = 40001;
        uint seq = 1000;
        bool FromServer(byte[] f) => f.Length >= 54 && f[23] == 6 && ReadU16(f, 34) == port && ReadU16(f, 36) == espPort;
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, 0, 0x02, 200, Mss(536))), Reply);
        var synAck = await Next(FromServer);
        Check(synAck is not null && synAck[47] == 0x12 && ReadU32(synAck, 42) == seq + 1, "SYN-ACK depois de conectar ao destino");
        if (synAck is null) return false;
        seq += 1;
        var their = ReadU32(synAck, 38) + 1;
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x10, 200, default)), Reply);

        // 500 bytes de ida; a volta chega dentro da janela de 200 bytes que o ESP32 anuncia
        var sent = Encoding.ASCII.GetBytes(new string('a', 500));
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x18, 200, sent)), Reply);
        seq += (uint)sent.Length;
        var received = new List<byte>();
        var maxInFlight = 0;
        var acked = their;
        while (received.Count < sent.Length)
        {
            var segment = await Next(f => FromServer(f) && f.Length > 54);
            if (segment is null) break;
            var segSeq = ReadU32(segment, 38);
            var data = segment.AsSpan(54).ToArray();
            if (segSeq != their) continue; // repetido
            maxInFlight = Math.Max(maxInFlight, (int)(segSeq + (uint)data.Length - acked));
            received.AddRange(data);
            their += (uint)data.Length;
            acked = their;
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x10, 200, default)), Reply);
        }
        Check(Encoding.ASCII.GetString(received.ToArray()) == new string('A', 500), "os dados vao e voltam, na ordem");
        Check(maxInFlight <= 200, $"nunca mais que a janela do ESP32 no ar ({maxInFlight} de 200 bytes)");

        // um segmento sem confirmacao volta sozinho
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x18, 200, "x"u8.ToArray())), Reply);
        seq += 1;
        var first = await Next(f => FromServer(f) && f.Length > 54);
        var again = await Next(f => FromServer(f) && f.Length > 54, 2000);
        Check(first is not null && again is not null && ReadU32(first, 38) == ReadU32(again, 38) && again[54] == (byte)'X',
              "o que o ESP32 nao confirma e' retransmitido");
        their += 1;
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x10, 200, default)), Reply);

        // o ESP32 fecha; o servidor fecha em seguida e o FIN chega ao ESP32
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq, their, 0x11, 200, default)), Reply);
        var fin = await Next(f => FromServer(f) && (f[47] & 0x01) != 0);
        Check(fin is not null, "o fechamento chega dos dois lados");
        if (fin is not null)
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort, port, seq + 1, ReadU32(fin, 38) + 1, 0x10, 200, default)), Reply);

        // segmentos cheios: com janela de 1000 e MSS de 300, nenhum pedaco menor que 300 enquanto ha' outro no ar
        {
            const ushort espPort2 = 40003;
            uint seq2 = 5000;
            bool FromServer2(byte[] f) => f.Length >= 54 && f[23] == 6 && ReadU16(f, 34) == port && ReadU16(f, 36) == espPort2;
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort2, port, seq2, 0, 0x02, 1000, Mss(300))), Reply);
            var synAck2 = await Next(FromServer2);
            Check(synAck2 is not null, "segunda conexao (MSS 300)");
            if (synAck2 is null) return false;
            seq2 += 1;
            var their2 = ReadU32(synAck2, 38) + 1;
            var payload = Encoding.ASCII.GetBytes(new string('b', 1500));
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort2, port, seq2, their2, 0x18, 1000, payload)), Reply);
            seq2 += (uint)payload.Length;
            var sizes = new List<int>();
            var total = 0;
            while (total < payload.Length)
            {
                // o que a janela deixa sair, sem confirmar nada; depois confirma tudo de uma vez
                var burst = 0;
                for (byte[]? segment; (segment = await Next(f => FromServer2(f) && f.Length > 54, burst == 0 ? 3000 : 300)) is not null;)
                {
                    if (ReadU32(segment, 38) != their2) continue;
                    var length = segment.Length - 54;
                    sizes.Add(length);
                    their2 += (uint)length;
                    total += length;
                    burst++;
                }
                if (burst == 0) break;
                await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort2, port, seq2, their2, 0x10, 1000, default)), Reply);
            }
            Check(total == payload.Length && sizes.Take(sizes.Count - 1).All(n => n == 300),
                  $"segmentos cheios dentro da janela ({string.Join(", ", sizes)})");
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(espPort2, port, seq2, their2, 0x14, 1000, default)), Reply);
        }

        // a placa sai (o QEMU desconecta): a conexao dela fecha no destino na hora
        {
            var watcher = new TcpListener(IPAddress.Loopback, 0);
            watcher.Start();
            var watchedPort = (ushort)((IPEndPoint)watcher.LocalEndpoint).Port;
            var closedAtServer = Task.Run(async () =>
            {
                using var client = await watcher.AcceptTcpClientAsync();
                try { return await client.GetStream().ReadAsync(new byte[16]) == 0; }
                catch (IOException) { return true; }
            });
            await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(40004, watchedPort, 9000, 0, 0x02, 1000, default)), Reply);
            var opened = await Next(f => f.Length >= 54 && f[23] == 6 && ReadU16(f, 34) == watchedPort && f[47] == 0x12);
            ulong mac = 0;
            foreach (var part in EspMac) mac = (mac << 8) | part;
            nat.ForgetBoard(mac);
            Check(opened is not null && await Task.WhenAny(closedAtServer, Task.Delay(3000)) == closedAtServer && closedAtServer.Result,
                  "a placa sai: as conexoes dela fecham no destino");
            watcher.Stop();
        }

        // conexao recusada vira RST
        var closed = new TcpListener(IPAddress.Loopback, 0);
        closed.Start();
        var closedPort = (ushort)((IPEndPoint)closed.LocalEndpoint).Port;
        closed.Stop();
        await nat.TryHandleAsync(Ipv4(Loopback, 6, Tcp(40002, closedPort, 7, 0, 0x02, 1000, default)), Reply);
        var rst = await Next(f => f.Length >= 54 && f[23] == 6 && ReadU16(f, 34) == closedPort, 12000);
        Check(rst is not null && (rst[47] & 0x04) != 0, "porta fechada no destino: o ESP32 recebe RST");

        // UDP
        using var udp = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        var udpPort = (ushort)((IPEndPoint)udp.Client.LocalEndPoint!).Port;
        _ = Task.Run(async () =>
        {
            var got = await udp.ReceiveAsync();
            await udp.SendAsync(got.Buffer, got.RemoteEndPoint);
        });
        await nat.TryHandleAsync(Ipv4(Loopback, 17, Udp(5000, udpPort, "eco"u8.ToArray())), Reply);
        var echo = await Next(f => f.Length >= 42 && f[23] == 17 && ReadU16(f, 36) == 5000);
        Check(echo is not null && Encoding.ASCII.GetString(echo, 42, echo.Length - 42) == "eco" && ReadU16(echo, 34) == udpPort,
              "UDP vai e volta, com a porta de origem do destino");

        // DNS do gateway: o nome pelo resolvedor do Windows
        var query = new byte[] { 0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 9, (byte)'l', (byte)'o', (byte)'c', (byte)'a', (byte)'l', (byte)'h', (byte)'o', (byte)'s', (byte)'t', 0, 0, 1, 0, 1 };
        await nat.TryHandleAsync(Ipv4(DnsIp, 17, Udp(5353 + 1, 53, query)), Reply);
        var answer = await Next(f => f.Length >= 42 + 12 && f[23] == 17 && ReadU16(f, 34) == 53, 9000);
        Check(answer is not null && ReadU32(answer, 26) == DnsIp && ReadU16(answer, 42) == 0x1234 && (answer[45] & 0x0f) == 0 &&
              ReadU16(answer, 48) >= 1 && answer.AsSpan(answer.Length - 4).SequenceEqual(new byte[] { 127, 0, 0, 1 }),
              "DNS no 10.42.0.1: localhost -> 127.0.0.1");

        // ping
        var icmp = new byte[] { 8, 0, 0, 0, 0x33, 0x44, 0, 1, (byte)'p', (byte)'i', (byte)'n', (byte)'g' };
        await nat.TryHandleAsync(Ipv4(Loopback, 1, icmp), Reply);
        var pong = await Next(f => f.Length >= 42 && f[23] == 1, 4000);
        Check(pong is not null && pong[34] == 0 && ReadU16(pong, 38) == 0x3344 && Encoding.ASCII.GetString(pong, 42, 4) == "ping",
              "ping: a resposta com o mesmo id e os mesmos dados");

        listener.Stop();
        Console.WriteLine(ok ? "SELF-TEST OK: traducao para a internet" : "SELF-TEST FALHOU: traducao para a internet");
        return ok;
    }

    private static ushort ReadU16(byte[] f, int at) => BinaryPrimitives.ReadUInt16BigEndian(f.AsSpan(at));
    private static uint ReadU32(byte[] f, int at) => BinaryPrimitives.ReadUInt32BigEndian(f.AsSpan(at));

    private static byte[] Mss(ushort mss) => new byte[] { 2, 4, (byte)(mss >> 8), (byte)mss };

    private static byte[] Tcp(ushort from, ushort to, uint seq, uint ack, byte flags, ushort window, ReadOnlySpan<byte> payload)
    {
        // Um SYN leva a opcao MSS no lugar dos dados (o chamador a passa como "payload").
        var options = (flags & 0x02) != 0 ? payload.Length : 0;
        var tcp = new byte[20 + payload.Length];
        BinaryPrimitives.WriteUInt16BigEndian(tcp, from);
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(2), to);
        BinaryPrimitives.WriteUInt32BigEndian(tcp.AsSpan(4), seq);
        BinaryPrimitives.WriteUInt32BigEndian(tcp.AsSpan(8), ack);
        tcp[12] = (byte)((20 + options) / 4 << 4);
        tcp[13] = flags;
        BinaryPrimitives.WriteUInt16BigEndian(tcp.AsSpan(14), window);
        payload.CopyTo(tcp.AsSpan(20));
        return tcp;
    }

    private static byte[] Udp(ushort from, ushort to, ReadOnlySpan<byte> payload)
    {
        var udp = new byte[8 + payload.Length];
        BinaryPrimitives.WriteUInt16BigEndian(udp, from);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(2), to);
        BinaryPrimitives.WriteUInt16BigEndian(udp.AsSpan(4), (ushort)udp.Length);
        payload.CopyTo(udp.AsSpan(8));
        return udp;
    }

    private static byte[] Ipv4(uint destination, byte proto, byte[] payload)
    {
        var frame = new byte[34 + payload.Length];
        GatewayMac.CopyTo(frame, 0);
        EspMac.CopyTo(frame, 6);
        frame[12] = 0x08;
        frame[14] = 0x45;
        BinaryPrimitives.WriteUInt16BigEndian(frame.AsSpan(16), (ushort)(20 + payload.Length));
        frame[22] = 64;
        frame[23] = proto;
        BinaryPrimitives.WriteUInt32BigEndian(frame.AsSpan(26), EspIp);
        BinaryPrimitives.WriteUInt32BigEndian(frame.AsSpan(30), destination);
        payload.CopyTo(frame, 34);
        return frame;
    }
}

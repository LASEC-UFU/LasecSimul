using System.Diagnostics;
using Microsoft.Win32;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace LasecSimul.Setup;

internal static class Program
{
    private const string TapName = "LasecSimul TAP";
    private const int GatewayPort = 9011;
    private const int DefaultNetworkNamespace = 42;
    private const int UnsafeStaticIpv4ExitCode = 20;
    private const string GatewayTaskName = "LasecSimul Network Gateway";
    private const string ExtensionId = "josuemoraisgh.lasecsimul";
    private const string MachineProductName = "LasecSimul — Componentes da Máquina";
    private const string UninstallRegistryPath = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\LasecSimulMachine";

    public static int Main(string[] args)
    {
        try
        {
            if (args.Contains("--provision-network", StringComparer.OrdinalIgnoreCase))
                ResetSetupLog(args);
            if (args.Contains("--verify-payload", StringComparer.OrdinalIgnoreCase))
                return VerifyPayload();
            if (args.Contains("--machine-status", StringComparer.OrdinalIgnoreCase))
                return PrintMachineStatus();
            if (args.Contains("--uninstall-machine", StringComparer.OrdinalIgnoreCase))
                return IsAdministrator() ? UninstallMachine(args) : RunElevated(args, "--uninstall-machine");
            if (args.Contains("--provision-network", StringComparer.OrdinalIgnoreCase))
            {
                var provisioned = ProvisionNetwork(args);
                if (provisioned != 0) WaitToBeRead(args);
                return provisioned;
            }

            Console.WriteLine("LasecSimul Setup");
            var payloadDir = PreparePayloadDirectory();
            var vsixPath = ExtractResource("PayloadVsix", Path.Combine(payloadDir, "lasecsimul.vsix"));
            var codeCli = ResolveCodeCli();
            if (codeCli is null)
            {
                Console.Error.WriteLine("Nao encontrei a CLI do VS Code/VS Codium.");
                Console.Error.WriteLine("Defina LASECSIMUL_CODE_CLI ou instale o comando 'code' no PATH.");
                Console.Error.WriteLine($"VSIX extraido em: {vsixPath}");
                return 1;
            }

            var installedVersion = GetInstalledExtensionVersion(codeCli);
            var extensionReady = string.Equals(installedVersion, CurrentVersion(), StringComparison.OrdinalIgnoreCase);
            if (extensionReady)
            {
                Console.WriteLine($"Extensão {ExtensionId} {installedVersion} já instalada; reinstalação ignorada.");
            }
            else
            {
                var installExitCode = RunInstall(codeCli, vsixPath);
                extensionReady = installExitCode == 0;
                if (!extensionReady)
                {
                    Console.Error.WriteLine($"Aviso: não foi possível instalar/atualizar a extensão (código {installExitCode}).");
                    Console.Error.WriteLine("Feche todas as janelas do VS Code e execute este instalador novamente.");
                    Console.Error.WriteLine("A instalação/reparação da infraestrutura global continuará agora.");
                }
            }

            var machineStatus = CheckMachineInstallation();
            if (machineStatus.Healthy)
            {
                Console.WriteLine("Infraestrutura global já instalada e saudável; etapa TAP/roteamento/gateway ignorada.");
                Console.WriteLine("A remoção da extensão deste usuário não altera os componentes globais.");
                return extensionReady ? 0 : 1;
            }

            Console.WriteLine($"Infraestrutura global ausente ou incompleta: {machineStatus.Details}");
            if (!ShouldProvisionTapInfrastructure(args))
            {
                Console.WriteLine("Instalação do driver TAP, do roteamento e do gateway recusada pelo usuário; etapa de rede ignorada.");
                Console.WriteLine("A extensão continua funcionando no modo de rede 'disabled' (sem TAP nem administrador); veja \"lasecsimul.network.mode\".");
                return extensionReady ? 0 : 1;
            }

            Console.WriteLine("A instalação/reparação da máquina requer elevação administrativa.");
            var exitCode = IsAdministrator() ? ProvisionNetwork(args) : RunElevated(args, "--provision-network");
            if (exitCode != 0) return exitCode;
            Console.WriteLine("LasecSimul, TAP, roteamento e gateway instalados com sucesso para todos os usuários.");
            return extensionReady ? 0 : 1;
        }
        catch (Exception ex)
        {
            AppendSetupLog($"FALHA: {ex}");
            Console.Error.WriteLine($"Falha no instalador: {ex.Message}");
            WaitToBeRead(args);
            return 1;
        }
    }

    // A janela elevada fechava assim que o erro aparecia, sem tempo de ler. Ela agora espera (ate' 10 minutos), e o
    // registro inteiro fica em setup.log, que a extensao tambem mostra.
    private static void WaitToBeRead(string[] args)
    {
        if (!args.Contains("--provision-network", StringComparer.OrdinalIgnoreCase) || Console.IsInputRedirected) return;
        Console.Error.WriteLine();
        Console.Error.WriteLine($"O registro completo está em {SetupLogPath()}.");
        Console.Error.WriteLine("Pressione Enter para fechar esta janela.");
        Task.Run(Console.ReadLine).Wait(TimeSpan.FromMinutes(10));
    }

    private static bool ShouldProvisionTapInfrastructure(string[] args)
    {
        if (args.Contains("--no-tap", StringComparer.OrdinalIgnoreCase) ||
            args.Contains("--skip-tap", StringComparer.OrdinalIgnoreCase))
            return false;
        if (args.Contains("--install-tap", StringComparer.OrdinalIgnoreCase) ||
            args.Contains("--quiet", StringComparer.OrdinalIgnoreCase))
            return true;

        Console.WriteLine();
        Console.WriteLine("O LasecSimul pode instalar o driver TAP-Windows6, uma TAP roteada privada e");
        Console.WriteLine("registrar um gateway de rede para o modo 'lab-router' (a ESP32 acessa o host e a internet");
        Console.WriteLine("por NAT, sem expor múltiplos MACs na interface física). Isso requer elevação administrativa.");
        Console.WriteLine("Sem esses componentes, a extensão continua funcionando normalmente no modo 'disabled'");
        Console.WriteLine("(sem NIC OpenETH, sem TAP nem administrador).");
        Console.Write("Deseja instalar o driver TAP e a infraestrutura de rede agora? (s/N): ");
        var response = Console.ReadLine()?.Trim() ?? string.Empty;
        return response.Equals("s", StringComparison.OrdinalIgnoreCase) ||
               response.Equals("sim", StringComparison.OrdinalIgnoreCase) ||
               response.Equals("y", StringComparison.OrdinalIgnoreCase) ||
               response.Equals("yes", StringComparison.OrdinalIgnoreCase);
    }

    private static int VerifyPayload()
    {
        var required = new[] {
            "PayloadVsix", "NetworkGateway", "TapWindows.OemVista.inf", "TapWindows.devcon.exe", "TapWindows.tap0901.cat",
            "TapWindows.tap0901.sys", "TapWindows.COPYING", "TapWindows.COPYRIGHT.GPL",
            "TapWindows.VERSION.txt", "TapWindows.SourceZip"
        };
        var assembly = Assembly.GetExecutingAssembly();
        foreach (var name in required)
        {
            using var stream = assembly.GetManifestResourceStream(name);
            if (stream is null || stream.Length == 0) throw new InvalidOperationException($"Payload ausente: {name}");
        }
        Console.WriteLine("PAYLOAD OK: VSIX, gateway, driver assinado, licença e fonte TAP-Windows6");
        return 0;
    }

    private static int PrintMachineStatus()
    {
        var status = CheckMachineInstallation();
        Console.WriteLine(status.Healthy ? $"MACHINE STATUS OK: {status.Details}" : $"MACHINE STATUS INCOMPLETE: {status.Details}");
        return status.Healthy ? 0 : 2;
    }

    private static MachineStatus CheckMachineInstallation()
    {
        try
        {
            var programData = MachineProgramDataDirectory();
            var configPath = Path.Combine(programData, "network.json");
            var gatewayPath = Path.Combine(MachineInstallDirectory(), "LasecSimul.NetworkGateway.exe");
            var uninstallerPath = Path.Combine(MachineInstallDirectory(), "LasecSimul.MachineSetup.exe");
            var failures = new List<string>();
            var configuredMode = "lab-router";

            if (!File.Exists(configPath)) failures.Add("network.json ausente");
            else
            {
                try
                {
                    using var config = JsonDocument.Parse(File.ReadAllText(configPath));
                    var root = config.RootElement;
                    if (!root.TryGetProperty("schemaVersion", out var schema) || schema.GetInt32() != 2)
                        failures.Add("network.json incompatível");
                    if (!root.TryGetProperty("gatewayPort", out var port) || port.GetInt32() != GatewayPort)
                        failures.Add("porta global incompatível");
                    if (!root.TryGetProperty("tapInterface", out var tap) || tap.GetString() != TapName)
                        failures.Add("TAP global incompatível");
                    if (root.TryGetProperty("mode", out var mode) && mode.ValueKind == JsonValueKind.String)
                        configuredMode = mode.GetString() ?? "lab-router";
                    if (configuredMode.Equals("lab-router", StringComparison.OrdinalIgnoreCase) &&
                        (!root.TryGetProperty("networkNamespace", out var ns) || ns.GetInt32() != DefaultNetworkNamespace))
                        failures.Add("namespace roteado incompatível");
                    if (!root.TryGetProperty("productVersion", out var productVersion) ||
                        !string.Equals(productVersion.GetString(), CurrentVersion(), StringComparison.OrdinalIgnoreCase))
                        failures.Add("versão do payload global incompatível");
                }
                catch { failures.Add("network.json inválido"); }
            }
            if (!File.Exists(gatewayPath)) failures.Add("gateway ausente");
            if (!File.Exists(uninstallerPath)) failures.Add("desinstalador global ausente");
            if (!TryGetAdapterIfIndex(TapName, out _)) failures.Add("LasecSimul TAP ausente");

            var task = Run("schtasks.exe", new[] { "/Query", "/TN", GatewayTaskName, "/XML" }, capture: true, acceptFailure: true);
            if (task.ExitCode != 0) failures.Add("tarefa do gateway ausente");
            else if (!GatewayTaskIsCurrent(task.Output))
                failures.Add("tarefa do gateway antiga: o Windows a encerra depois de 72 h e não a religa");
            if (configuredMode.Equals("lab-router", StringComparison.OrdinalIgnoreCase))
            {
                var routed = RunPowerShell(
                    $"$ip=Get-NetIPAddress -InterfaceAlias '{PsLiteral(TapName)}' -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object {{$_.IPAddress -eq '10.{DefaultNetworkNamespace}.0.1'}}; if($ip){{exit 0}}; exit 2",
                    true);
                if (routed.ExitCode != 0) failures.Add("endereço da TAP roteada ausente");
                var bridge = Run("netsh.exe", new[] { "bridge", "show", "adapter" }, capture: true, acceptFailure: true);
                if (bridge.ExitCode == 0 && AdapterIsBridged(bridge.Output, TapName))
                    failures.Add("TAP roteada ainda pertence a uma bridge");
            }
            else
            {
                var bridge = Run("netsh.exe", new[] { "bridge", "show", "adapter" }, capture: true, acceptFailure: true);
                if (bridge.ExitCode != 0 || !AdapterIsBridged(bridge.Output, TapName))
                    failures.Add("TAP não pertence à bridge");
            }
            using (var key = Registry.LocalMachine.OpenSubKey(UninstallRegistryPath))
            {
                if (key is null) failures.Add("registro de desinstalação global ausente");
                else
                {
                    var installedVersion = key.GetValue("DisplayVersion") as string;
                    if (!string.Equals(installedVersion, CurrentVersion(), StringComparison.OrdinalIgnoreCase))
                        failures.Add($"versão global {installedVersion ?? "desconhecida"} difere do instalador {CurrentVersion()}");
                }
            }

            if (failures.Count == 0 && !CanConnectToGateway())
                failures.Add("gateway não responde em 127.0.0.1:9011");
            return failures.Count == 0
                ? new MachineStatus(true, configuredMode.Equals("lab-router", StringComparison.OrdinalIgnoreCase)
                    ? "TAP roteada, gateway e desinstalador global encontrados"
                    : "TAP, bridge, gateway e desinstalador global encontrados")
                : new MachineStatus(false, string.Join("; ", failures));
        }
        catch (Exception ex)
        {
            return new MachineStatus(false, ex.Message);
        }
    }

    private static bool CanConnectToGateway()
    {
        try
        {
            using var client = new TcpClient();
            client.ConnectAsync("127.0.0.1", GatewayPort).Wait(TimeSpan.FromMilliseconds(750));
            return client.Connected;
        }
        catch { return false; }
    }

    private static int ProvisionNetwork(string[] args)
    {
        if (!IsAdministrator())
        {
            Console.Error.WriteLine("O provisionamento de rede precisa ser executado como administrador.");
            return 5;
        }

        var networkMode = RequestedNetworkMode(args);
        PhysicalAdapter? physical = null;
        if (networkMode == "lab-bridge")
        {
            var requestedPhysical = ValueAfter(args, "--bridge-interface") ?? Environment.GetEnvironmentVariable("LASECSIMUL_BRIDGE_INTERFACE");
            physical = SelectPhysicalAdapter(requestedPhysical);
            if (!PhysicalAdapterUsesDhcp(physical.Value))
            {
                Console.Error.WriteLine(
                    $"A interface '{physical.Value.Name}' usa IPv4 estático. A criação automática da Windows Network Bridge foi cancelada antes de alterar a rede.");
                Console.Error.WriteLine(
                    "O Windows não transfere essa configuração de forma confiável para a bridge; isso poderia desativar o IP e a rota padrão da máquina.");
                Console.Error.WriteLine(
                    "Configure a bridge manualmente ou habilite DHCP antes de repetir.");
                return UnsafeStaticIpv4ExitCode;
            }
        }

        // Repair/update is idempotent: release the TAP before replacing the driver or gateway. The task is disabled
        // first: it starts the gateway again every minute (GatewayTaskXml), and a repair takes longer than that.
        Run("schtasks.exe", new[] { "/Change", "/TN", GatewayTaskName, "/DISABLE" },
            capture: true, acceptFailure: true);
        Run("schtasks.exe", new[] { "/End", "/TN", GatewayTaskName },
            capture: true, acceptFailure: true);
        Thread.Sleep(500);
        try
        {
            return ProvisionNetworkSteps(args, networkMode, physical);
        }
        catch
        {
            // A tarefa antiga volta a valer: um gateway velho funcionando e' melhor que nenhum.
            Run("schtasks.exe", new[] { "/Change", "/TN", GatewayTaskName, "/ENABLE" },
                capture: true, acceptFailure: true);
            Run("schtasks.exe", new[] { "/Run", "/TN", GatewayTaskName },
                capture: true, acceptFailure: true);
            throw;
        }
    }

    private static int ProvisionNetworkSteps(string[] args, string networkMode, PhysicalAdapter? physical)
    {

        var programData = MachineProgramDataDirectory();
        var driverDir = Path.Combine(programData, "Drivers", "tap-windows6-9.27.0", "amd64");
        var licenseDir = Path.Combine(programData, "Licenses", "tap-windows6-9.27.0");
        Directory.CreateDirectory(driverDir);
        Directory.CreateDirectory(licenseDir);
        var infPath = ExtractResource("TapWindows.OemVista.inf", Path.Combine(driverDir, "OemVista.inf"));
        var devconPath = ExtractResource("TapWindows.devcon.exe", Path.Combine(driverDir, "devcon.exe"));
        ExtractResource("TapWindows.tap0901.cat", Path.Combine(driverDir, "tap0901.cat"));
        ExtractResource("TapWindows.tap0901.sys", Path.Combine(driverDir, "tap0901.sys"));
        ExtractResource("TapWindows.COPYING", Path.Combine(licenseDir, "COPYING"));
        ExtractResource("TapWindows.COPYRIGHT.GPL", Path.Combine(licenseDir, "COPYRIGHT.GPL"));
        ExtractResource("TapWindows.VERSION.txt", Path.Combine(licenseDir, "VERSION.txt"));
        ExtractResource("TapWindows.SourceZip", Path.Combine(licenseDir, "tap-windows6-9.27.0-source.zip"));

        Console.WriteLine("Instalando o driver TAP-Windows6 9.27.0 assinado...");
        var driverInstall = Run("pnputil.exe", new[] { "/add-driver", infPath, "/install" }, capture: true);
        // pnputil may return ERROR_NO_MORE_ITEMS (259) when the matching package
        // and device are already present/up to date. This is a successful,
        // idempotent outcome for a repair installation.
        if (driverInstall.ExitCode is not (0 or 259 or 3010))
            throw new InvalidOperationException($"pnputil falhou ({driverInstall.ExitCode}): {driverInstall.Output}");
        if (driverInstall.ExitCode == 259)
        {
            AppendSetupLog("pnputil retornou 259: o pacote do driver TAP ja estava instalado; continuando para a etapa do adaptador.");
            Console.WriteLine("O driver TAP já estava instalado e atualizado; continuando a reparação.");

        }
        var tapExistedBeforeProvisioning = !string.IsNullOrWhiteSpace(GetAdapterPnpDeviceId(TapName));
        var tapDeviceInstanceId = EnsureTapAdapter(infPath, devconPath, TapName);
        BridgeInfo? bridge = null;
        var natConflict = false;
        try
        {
            if (networkMode == "lab-router")
            {
                // Migrate an older LasecSimul-owned bridge without touching a
                // bridge administered by the user. The routed mode must own
                // the TAP directly so Windows can assign 10.42.0.1/16.
                var oldBridgeGuid = FindBridgeGuid();
                if (oldBridgeGuid is not null && PreviouslyOwnedBridgeGuid() is string oldOwnedGuid &&
                    oldOwnedGuid.Equals(oldBridgeGuid, StringComparison.OrdinalIgnoreCase))
                    RollBackBridge(new BridgeInfo(oldBridgeGuid, true), TapName);
                natConflict = ConfigureRoutedTap(TapName, DefaultNetworkNamespace);
            }
            else
            {
                bridge = ConfigureBridge(physical!.Value, TapName);
                if (!WaitForUsableHostNetwork(TimeSpan.FromSeconds(60)))
                    throw new InvalidOperationException(
                        "A bridge não recuperou um endereço IPv4 e uma rota padrão utilizáveis em 60 segundos.");
            }
        }
        catch
        {
            if (bridge is BridgeInfo configuredBridge)
                RollBackBridge(configuredBridge, TapName);
            if (!tapExistedBeforeProvisioning)
                Run("pnputil.exe", new[] { "/remove-device", tapDeviceInstanceId },
                    capture: true, acceptFailure: true);
            // Em uma reparação, a tarefa antiga foi apenas encerrada no começo da transação.
            // Reative-a quando o provisionamento novo falhar; em uma instalação nova o comando
            // simplesmente retorna erro e é ignorado.
            Run("schtasks.exe", new[] { "/Run", "/TN", GatewayTaskName },
                capture: true, acceptFailure: true);
            throw;
        }

        var installDir = MachineInstallDirectory();
        Directory.CreateDirectory(installDir);
        var gatewayPath = ExtractGateway(Path.Combine(installDir, "LasecSimul.NetworkGateway.exe"));
        var uninstallerPath = InstallMachineUninstaller(installDir);
        InstallGatewayTask(gatewayPath);

        var config = new
        {
            schemaVersion = 2,
            productVersion = CurrentVersion(),
            mode = networkMode,
            tapInterface = TapName,
            physicalInterface = physical?.Name,
            physicalIfIndex = physical?.IfIndex,
            tapDeviceInstanceId,
            bridgeGuid = bridge?.Guid,
            bridgeCreatedByLasecSimul = bridge?.CreatedByLasecSimul ?? false,
            networkNamespace = DefaultNetworkNamespace,
            tapAddress = $"10.{DefaultNetworkNamespace}.0.1/16",
            gatewayAddress = "127.0.0.1",
            gatewayPort = GatewayPort,
            driver = "TAP-Windows6 9.27.0",
            natConflict, // a extensao avisa: sem internet para o ESP32 neste computador
        };
        File.WriteAllText(Path.Combine(programData, "network.json"), JsonSerializer.Serialize(config, new JsonSerializerOptions { WriteIndented = true }));
        RegisterMachineUninstaller(uninstallerPath, installDir);
        return 0;
    }

    private static string EnsureTapAdapter(string infPath, string devconPath, string desiredName)
    {
        var existingId = GetAdapterPnpDeviceId(desiredName);
        if (!string.IsNullOrWhiteSpace(existingId)) return existingId;

        var previousIds = GetTapAdapterPnpDeviceIds();
        Console.WriteLine("Criando o adaptador LasecSimul TAP com o DevCon assinado pela Microsoft...");
        var install = Run(devconPath, new[] { "install", infPath, @"root\tap0901" },
                          capture: true, acceptFailure: true);
        if (install.ExitCode is not (0 or 1))
            throw new InvalidOperationException($"DevCon falhou ({install.ExitCode}): {install.Output.Trim()}");

        string? createdId = null;
        for (var attempt = 0; attempt < 60; ++attempt)
        {
            createdId = GetTapAdapterPnpDeviceIds().FirstOrDefault(id => !previousIds.Contains(id));
            if (!string.IsNullOrWhiteSpace(createdId)) break;
            Thread.Sleep(500);
        }
        if (string.IsNullOrWhiteSpace(createdId))
        {
            AppendSetupLog($"DevCon nao criou um novo adaptador TAP; dispositivos TAP antes={previousIds.Count}; saida={install.Output.Trim()}");
            throw new InvalidOperationException(
                $"O DevCon concluiu, mas o novo adaptador TAP não apareceu. Saída: {install.Output.Trim()}");

        }
        try
        {
            var id = PsLiteral(createdId);
            var name = PsLiteral(desiredName);
            RunPowerShell($"$a=Get-NetAdapter -IncludeHidden | Where-Object {{ $_.PnPDeviceID -eq '{id}' }} | Select-Object -First 1; if(-not $a){{exit 2}}; $a | Rename-NetAdapter -NewName '{name}'", false);
        }
        catch
        {
            Run(devconPath, new[] { "remove", $"@{createdId}" }, capture: true, acceptFailure: true);
            throw;
        }

        for (var attempt = 0; attempt < 30; ++attempt)
        {
            if (TryGetAdapterIfIndex(desiredName, out _)) return createdId;
            Thread.Sleep(500);
        }
        throw new InvalidOperationException($"A interface '{desiredName}' foi criada, mas não apareceu no sistema.");
    }

    private static HashSet<string> GetTapAdapterPnpDeviceIds()
    {
        var result = RunPowerShell(
            "$items=Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | " +
            "Where-Object {$_.InterfaceDescription -like 'TAP-Windows Adapter V9*'} | " +
            "ForEach-Object {$_.PnPDeviceID}; $items", true);
        return result.Output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
    }

    private static PhysicalAdapter SelectPhysicalAdapter(string? requestedName)
    {
        var command =
            "$default=@{}; " +
            "Get-NetRoute -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | " +
            "Where-Object {$_.State -ne 'Unreachable'} | Sort-Object RouteMetric | ForEach-Object {" +
            "if(-not $default.ContainsKey([int]$_.ifIndex)){$default[[int]$_.ifIndex]=[int]$_.RouteMetric}}; " +
            "$items=Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | Where-Object {$_.Status -eq 'Up'} | " +
            "ForEach-Object {$metric=if($default.ContainsKey([int]$_.ifIndex)){$default[[int]$_.ifIndex]}else{2147483647}; " +
            "\"$($_.ifIndex)`t$($_.Name)`t$($_.InterfaceDescription)`t$metric\"}; $items";
        var result = RunPowerShell(command, true);
        var adapters = result.Output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries)
            .Select(line => line.Split('\t'))
            .Where(parts => parts.Length >= 4 && int.TryParse(parts[0], out _) && int.TryParse(parts[3], out _))
            .Select(parts => new PhysicalAdapter(int.Parse(parts[0]), parts[1], parts[2], int.Parse(parts[3])))
            .Where(item => !item.Name.Equals(TapName, StringComparison.OrdinalIgnoreCase) &&
                           !Regex.IsMatch(item.Name + " " + item.Description,
                               "TAP-Windows|Network Bridge|Ponte de Rede|Loopback|Wi-Fi Direct|Bluetooth|Kernel Debug",
                               RegexOptions.IgnoreCase))
            .OrderBy(item => item.RouteMetric)
            .ThenBy(item => item.IfIndex)
            .ToList();
        if (!string.IsNullOrWhiteSpace(requestedName))
        {
            foreach (var adapter in adapters)
                if (adapter.Name.Equals(requestedName, StringComparison.OrdinalIgnoreCase)) return adapter;
            throw new InvalidOperationException($"Interface física ativa '{requestedName}' não encontrada.");
        }

        var routed = adapters.Where(item => item.RouteMetric != int.MaxValue).ToList();
        if (routed.Count == 1)
        {
            Console.WriteLine($"Interface da rota padrão detectada: {routed[0].Name} ({routed[0].Description})");
            return routed[0];
        }
        var wired = adapters.Where(item => !Regex.IsMatch(item.Name + " " + item.Description, "wi-?fi|wireless|802\\.11", RegexOptions.IgnoreCase)).ToList();
        if (wired.Count == 1) return wired[0];
        var candidates = wired.Count > 0 ? wired : adapters;
        if (candidates.Count == 0) throw new InvalidOperationException("Nenhuma interface física ativa foi encontrada para a bridge.");
        Console.WriteLine("Selecione a interface física que conecta este thin client à LAN:");
        for (var i = 0; i < candidates.Count; ++i) Console.WriteLine($"  {i + 1}. {candidates[i].Name} ({candidates[i].Description})");
        while (true)
        {
            Console.Write("Número: ");
            if (int.TryParse(Console.ReadLine(), out var selection) && selection >= 1 && selection <= candidates.Count)
                return candidates[selection - 1];
        }
    }

    private static bool PhysicalAdapterUsesDhcp(PhysicalAdapter physical)
    {
        var result = RunPowerShell(
            $"$i=Get-NetIPInterface -AddressFamily IPv4 -InterfaceIndex {physical.IfIndex} -ErrorAction SilentlyContinue | Select-Object -First 1; " +
            "if($i -and $i.Dhcp -eq 'Enabled'){exit 0}; exit 2", true);
        return result.ExitCode == 0;
    }

    private static string RequestedNetworkMode(string[] args)
    {
        var requested = ValueAfter(args, "--network-mode") ??
                        Environment.GetEnvironmentVariable("LASECSIMUL_NETWORK_MODE") ??
                        "lab-router";
        if (!requested.Equals("lab-router", StringComparison.OrdinalIgnoreCase) &&
            !requested.Equals("lab-bridge", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("--network-mode deve ser 'lab-router' ou 'lab-bridge'.");
        return requested.ToLowerInvariant();
    }

    private static bool WaitForUsableHostNetwork(TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            var result = RunPowerShell(
                "$routes=Get-NetRoute -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | " +
                "Where-Object {$_.State -ne 'Unreachable'}; " +
                "foreach($r in $routes){" +
                "$ip=Get-NetIPAddress -AddressFamily IPv4 -InterfaceIndex $r.ifIndex -ErrorAction SilentlyContinue | " +
                "Where-Object {$_.IPAddress -notlike '169.254.*' -and $_.IPAddress -ne '0.0.0.0'} | Select-Object -First 1; " +
                "if($ip){exit 0}}; exit 2", true);
            if (result.ExitCode == 0) return true;
            Thread.Sleep(1000);
        }
        return false;
    }

    private static BridgeInfo ConfigureBridge(PhysicalAdapter physical, string tapName)
    {
        if (!TryGetAdapterIfIndex(tapName, out var tapIndex))
            throw new InvalidOperationException($"Não foi possível obter o ifIndex de '{tapName}'.");
        var bridgeGuid = FindBridgeGuid();
        var created = bridgeGuid is null;
        if (bridgeGuid is not null && PreviouslyOwnedBridgeGuid() is string ownedGuid &&
            ownedGuid.Equals(bridgeGuid, StringComparison.OrdinalIgnoreCase)) created = true;
        try
        {
            if (bridgeGuid is null)
            {
                var create = Run("netsh.exe", new[] { "bridge", "create", physical.IfIndex.ToString(), tapIndex.ToString() }, capture: true);
                if (create.ExitCode != 0 || LooksLikeNetshHelp(create.Output))
                    throw new InvalidOperationException($"Falha ao criar a Windows Network Bridge: {create.Output}");
                Console.WriteLine("Aguardando o Windows concluir a criação da bridge...");
                bridgeGuid = WaitForBridgeGuid(TimeSpan.FromSeconds(45));
                if (bridgeGuid is null)
                    throw new InvalidOperationException(
                        "A bridge foi solicitada, mas o adaptador BridgeMP não apareceu em 45 segundos. " +
                        "Verifique 'netsh bridge list' e o Visualizador de Eventos do Windows.");
            }
            else
            {
                if (created)
                {
                    AddAdapterToBridge(physical.IfIndex, bridgeGuid);
                }
                else
                {
                    var existingMembers = Run(
                        "netsh.exe", new[] { "bridge", "show", "adapter" },
                        capture: true, acceptFailure: true);
                    if (existingMembers.ExitCode != 0 || !AdapterIsBridged(existingMembers.Output, physical.Name))
                    {
                        throw new InvalidOperationException(
                            $"Já existe uma bridge que não pertence ao LasecSimul e não contém '{physical.Name}'. " +
                            "O instalador não alterará uma bridge administrada pelo usuário.");
                    }
                }
                AddAdapterToBridge(tapIndex, bridgeGuid);
            }

            string statusOutput = string.Empty;
            var membersVisible = false;
            for (var attempt = 0; attempt < 60; ++attempt)
            {
                var status = Run("netsh.exe", new[] { "bridge", "show", "adapter" }, capture: true, acceptFailure: true);
                statusOutput = status.Output;
                membersVisible = status.ExitCode == 0 &&
                    AdapterIsBridged(status.Output, physical.Name) && AdapterIsBridged(status.Output, tapName);
                if (membersVisible) break;
                Thread.Sleep(500);
            }
            if (!membersVisible)
                throw new InvalidOperationException($"A bridge foi criada, mas suas interfaces não ficaram visíveis: {statusOutput}");
            Console.WriteLine($"Bridge configurada: {physical.Name} <-> {tapName}");
            return new BridgeInfo(bridgeGuid, created);
        }
        catch
        {
            bridgeGuid ??= FindBridgeGuid();
            if (bridgeGuid is not null)
                RollBackBridge(new BridgeInfo(bridgeGuid, created), tapName);
            throw;
        }
    }

    // Verdadeiro quando o WinNAT ja' e' de outra rede (Docker, WSL, Hyper-V): a TAP funciona, sem internet para o ESP32.
    private static bool ConfigureRoutedTap(string tapName, int networkNamespace)
    {
        if (!TryGetAdapterIfIndex(tapName, out var tapIndex))
            throw new InvalidOperationException($"Não foi possível obter o ifIndex de '{tapName}'.");

        var tapAddress = $"10.{networkNamespace}.0.1";
        var prefix = $"10.{networkNamespace}.0.0/16";
        var tap = PsLiteral(tapName);
        var firewallIn = PsLiteral("LasecSimul mDNS TAP In");
        var firewallOut = PsLiteral("LasecSimul mDNS TAP Out");
        var command =
            "$ErrorActionPreference='Stop'; " +
            $"$tap='{tap}'; $ip='{tapAddress}'; " +
            // A freshly created TAP adapter has DHCP enabled, and New-NetIPAddress refuses
            // to write a static IP to the PersistentStore while DHCP is on -- it fails with
            // "Inconsistent parameters PolicyStore PersistentStore and Dhcp Enabled" (Win32
            // error 87). Set-NetIPInterface -Dhcp Disabled does NOT reliably take effect on
            // a media-disconnected TAP before the address is assigned (confirmed on a user's
            // Win11: error 87 still fired). `netsh set address ... static` disables DHCP and
            // writes the static IP atomically and persistently, and clears the APIPA
            // (169.254.x) autoconfig too. PowerShell passes `name=$tap` as one argument with
            // the space preserved, so no literal quoting is needed.
            "netsh interface ipv4 set address name=$tap static $ip 255.255.0.0 | Out-Null; " +
            "if($LASTEXITCODE -ne 0){ throw ('netsh set address falhou: exit ' + $LASTEXITCODE) }; " +
            // On a domain-joined host the TAP is often classified 'DomainAuthenticated' and a
            // 'Network List Manager Policies' GPO forbids reclassifying it, so this cmdlet
            // throws PermissionDenied. That must NOT abort provisioning: the mDNS firewall
            // rules below are -Profile Any, so routing works regardless of the category.
            "$profile=Get-NetConnectionProfile -InterfaceAlias $tap -ErrorAction SilentlyContinue | Select-Object -First 1; " +
            "if($profile){ Set-NetConnectionProfile -InterfaceAlias $tap -NetworkCategory Private -ErrorAction SilentlyContinue }; " +
            $"Set-NetIPInterface -InterfaceIndex {tapIndex} -AddressFamily IPv4 -Forwarding Enabled; " +
            "$uplinks=Get-NetRoute -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | " +
            "Where-Object {$_.ifIndex -ne " + tapIndex + "} | Select-Object -ExpandProperty ifIndex -Unique; " +
            "foreach($index in $uplinks){Set-NetIPInterface -InterfaceIndex $index -AddressFamily IPv4 -Forwarding Enabled}; " +
            $"if(-not (Get-NetFirewallRule -DisplayName '{firewallIn}' -ErrorAction SilentlyContinue)){{" +
            $"New-NetFirewallRule -DisplayName '{firewallIn}' -Direction Inbound -Action Allow -Protocol UDP -LocalPort 5353 -InterfaceAlias $tap -Profile Any | Out-Null}}; " +
            $"if(-not (Get-NetFirewallRule -DisplayName '{firewallOut}' -ErrorAction SilentlyContinue)){{" +
            $"New-NetFirewallRule -DisplayName '{firewallOut}' -Direction Outbound -Action Allow -Protocol UDP -LocalPort 5353 -InterfaceAlias $tap -Profile Any | Out-Null}}; " +
            "$nat=Get-NetNat -Name 'LasecSimulNat' -ErrorAction SilentlyContinue; " +
            $"if(-not $nat){{try{{New-NetNat -Name 'LasecSimulNat' -InternalIPInterfaceAddressPrefix '{prefix}' | Out-Null}}catch{{Write-Output 'LASECSIMUL_NAT_CONFLICT'}}}} " +
            $"elseif($nat.InternalIPInterfaceAddressPrefix -ne '{prefix}'){{Write-Output 'LASECSIMUL_NAT_CONFLICT'}}";
        var result = RunPowerShell(command, true);
        if (result.ExitCode != 0)
            throw new InvalidOperationException($"Falha ao configurar a TAP roteada: {result.Output}");
        Console.WriteLine($"TAP roteada configurada: {tapName}={tapAddress}/16; namespace={networkNamespace}");
        if (!result.Output.Contains("LASECSIMUL_NAT_CONFLICT", StringComparison.OrdinalIgnoreCase)) return false;
        Console.WriteLine("Aviso: WinNAT já está ocupado por outra rede (Docker/WSL/Hyper-V); a TAP continua funcional sem NAT. Configure ICS ou libere uma instância WinNAT para habilitar internet na ESP32.");
        AppendSetupLog("Aviso: o WinNAT ja' e' de outra rede (Docker/WSL/Hyper-V): o ESP32 alcanca este computador, sem internet.");
        return true;
    }

    private static void RemoveRoutedTap(string tapName, int networkNamespace)
    {
        var tap = PsLiteral(tapName);
        var address = PsLiteral($"10.{networkNamespace}.0.1");
        var prefix = PsLiteral($"10.{networkNamespace}.0.0/16");
        var command =
            $"$a=Get-NetIPAddress -InterfaceAlias '{tap}' -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object {{$_.IPAddress -eq '{address}'}}; " +
            "if($a){$a | Remove-NetIPAddress -Confirm:$false -ErrorAction SilentlyContinue}; " +
            "Remove-NetFirewallRule -DisplayName 'LasecSimul mDNS TAP In' -ErrorAction SilentlyContinue; " +
            "Remove-NetFirewallRule -DisplayName 'LasecSimul mDNS TAP Out' -ErrorAction SilentlyContinue; " +
            $"$nat=Get-NetNat -Name 'LasecSimulNat' -ErrorAction SilentlyContinue; if($nat -and $nat.InternalIPInterfaceAddressPrefix -eq '{prefix}'){{Remove-NetNat -Name 'LasecSimulNat' -Confirm:$false -ErrorAction SilentlyContinue}}";
        RunPowerShell(command, true);
    }

    private static void RollBackBridge(BridgeInfo bridge, string tapName)
    {
        Console.Error.WriteLine("A configuração da bridge falhou; desfazendo a alteração para preservar a rede do host...");
        if (bridge.CreatedByLasecSimul)
        {
            Run("netsh.exe", new[] { "bridge", "destroy", bridge.Guid },
                capture: true, acceptFailure: true);
        }
        else if (TryGetAdapterIfIndex(tapName, out var tapIndex))
        {
            Run("netsh.exe", new[] { "bridge", "remove", tapIndex.ToString(), "from", bridge.Guid },
                capture: true, acceptFailure: true);
        }
        WaitForUsableHostNetwork(TimeSpan.FromSeconds(30));
    }

    private static string? WaitForBridgeGuid(TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            var guid = FindBridgeGuid();
            if (guid is not null) return guid;
            Thread.Sleep(500);
        }
        return null;
    }

    private static void AddAdapterToBridge(int adapterIndex, string bridgeGuid)
    {
        var result = Run("netsh.exe", new[] { "bridge", "add", adapterIndex.ToString(), "to", bridgeGuid },
                         capture: true, acceptFailure: true);
        if (result.ExitCode != 0 || LooksLikeNetshHelp(result.Output))
            throw new InvalidOperationException(
                $"Falha ao adicionar a interface {adapterIndex} à bridge {bridgeGuid}: {result.Output}");
    }

    private static bool LooksLikeNetshHelp(string output) =>
        Regex.IsMatch(output, @"(^|\r?\n)\s*(Usage|Utiliza[cç][aã]o)\s*:", RegexOptions.IgnoreCase);

    // `netsh bridge show adapter`: o Windows de antes listava so' os membros da bridge; os novos listam todo adaptador que
    // poderia ser um, com a coluna IsBridged (Yes/No, ou traduzida). Antes so' se procurava o nome, e no Windows novo a
    // TAP roteada parecia estar numa bridge para sempre: a instalacao nunca ficava "saudavel".
    internal static bool AdapterIsBridged(string netshOutput, string adapterName)
    {
        foreach (var line in netshOutput.Split('\n'))
        {
            var at = line.IndexOf(adapterName, StringComparison.OrdinalIgnoreCase);
            if (at < 0) continue;
            var columns = line[(at + adapterName.Length)..].Split(new[] { ' ', '\t', '\r' }, StringSplitOptions.RemoveEmptyEntries);
            if (columns.Length == 0) return true; // o formato antigo: estar na lista e' ser membro
            var answer = columns[0].Trim().ToLowerInvariant();
            return answer is not ("no" or "não" or "nao" or "false" or "nein" or "non" or "nee");
        }
        return false;
    }

    private static string? FindBridgeGuid()
    {
        var list = Run("netsh.exe", new[] { "bridge", "list" }, capture: true, acceptFailure: true);
        var guid = ExtractGuid(list.Output);
        if (guid is not null) return guid;

        var cim = RunPowerShell(
            "$b=Get-CimInstance Win32_NetworkAdapter -ErrorAction SilentlyContinue | " +
            "Where-Object {$_.ServiceName -eq 'BridgeMP'} | Select-Object -First 1; " +
            "if($b -and $b.GUID){$b.GUID}", true);
        return ExtractGuid(cim.Output);
    }

    private static string? ExtractGuid(string value)
    {
        var match = Regex.Match(value, @"\{?[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\}?");
        if (!match.Success) return null;
        return $"{{{match.Value.Trim('{', '}').ToUpperInvariant()}}}";
    }

    private static string? PreviouslyOwnedBridgeGuid()
    {
        var configPath = Path.Combine(MachineProgramDataDirectory(), "network.json");
        if (!File.Exists(configPath)) return null;
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(configPath));
            var root = document.RootElement;
            return root.TryGetProperty("bridgeCreatedByLasecSimul", out var created) && created.GetBoolean() &&
                   root.TryGetProperty("bridgeGuid", out var guid)
                ? guid.GetString() : null;
        }
        catch { return null; }
    }

    // `schtasks /Create /SC ONSTART` keeps the Task Scheduler defaults, all wrong for a service: the gateway was killed
    // after 72 h (ExecutionTimeLimit) and never came back, a notebook on battery did not start it or stopped it, and it ran
    // at priority 7 (below normal). With the gateway gone the Core falls back to the isolated network, where the computer
    // cannot reach the ESP32 (no ping, no HTTP, no .local). The XML says what the gateway needs: no time limit, batteries
    // allowed, normal priority, and a start every minute that does nothing while it runs (IgnoreNew) and brings it back
    // if it ever stops.
    private const string GatewayTaskMarker = "<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>";

    private static bool GatewayTaskIsCurrent(string taskXml) =>
        taskXml.Contains(GatewayTaskMarker, StringComparison.Ordinal) &&
        taskXml.Contains("<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>", StringComparison.Ordinal) &&
        taskXml.Contains("<Interval>PT1M</Interval>", StringComparison.Ordinal);

    internal static string GatewayTaskXml(string gatewayPath)
    {
        static string Xml(string text) => System.Security.SecurityElement.Escape(text) ?? "";
        return $"""
            <?xml version="1.0" encoding="UTF-16"?>
            <Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
              <RegistrationInfo>
                <Description>LasecSimul: liga os ESP32 simulados à rede do laboratório (TAP {Xml(TapName)}, porta {GatewayPort}).</Description>
              </RegistrationInfo>
              <Triggers>
                <BootTrigger>
                  <Repetition>
                    <Interval>PT1M</Interval>
                    <StopAtDurationEnd>false</StopAtDurationEnd>
                  </Repetition>
                  <Enabled>true</Enabled>
                </BootTrigger>
              </Triggers>
              <Principals>
                <Principal id="Author">
                  <UserId>S-1-5-18</UserId>
                  <RunLevel>HighestAvailable</RunLevel>
                </Principal>
              </Principals>
              <Settings>
                <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
                <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
                <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
                <AllowHardTerminate>true</AllowHardTerminate>
                <StartWhenAvailable>true</StartWhenAvailable>
                <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>
                <IdleSettings>
                  <StopOnIdleEnd>false</StopOnIdleEnd>
                  <RestartOnIdle>false</RestartOnIdle>
                </IdleSettings>
                <AllowStartOnDemand>true</AllowStartOnDemand>
                <Enabled>true</Enabled>
                <Hidden>false</Hidden>
                <RunOnlyIfIdle>false</RunOnlyIfIdle>
                <WakeToRun>false</WakeToRun>
                {GatewayTaskMarker}
                <Priority>4</Priority>
                <RestartOnFailure>
                  <Interval>PT1M</Interval>
                  <Count>999</Count>
                </RestartOnFailure>
              </Settings>
              <Actions Context="Author">
                <Exec>
                  <Command>{Xml(gatewayPath)}</Command>
                  <Arguments>--tap-name "{Xml(TapName)}" --port {GatewayPort}</Arguments>
                </Exec>
              </Actions>
            </Task>
            """;
    }

    private static void InstallGatewayTask(string gatewayPath)
    {
        var xmlPath = Path.Combine(Path.GetTempPath(), $"lasecsimul-gateway-task-{Environment.ProcessId}.xml");
        File.WriteAllText(xmlPath, GatewayTaskXml(gatewayPath), Encoding.Unicode);
        try
        {
            var create = Run("schtasks.exe", new[] { "/Create", "/TN", GatewayTaskName, "/XML", xmlPath, "/F" }, capture: true);
            if (create.ExitCode != 0) throw new InvalidOperationException($"Falha ao instalar a tarefa do gateway: {create.Output}");
        }
        finally
        {
            File.Delete(xmlPath);
        }
        Run("schtasks.exe", new[] { "/Run", "/TN", GatewayTaskName }, capture: true);
    }

    private static string InstallMachineUninstaller(string installDir)
    {
        var source = Environment.ProcessPath ?? throw new InvalidOperationException("Caminho do instalador indisponível.");
        var destination = Path.Combine(installDir, "LasecSimul.MachineSetup.exe");
        if (!Path.GetFullPath(source).Equals(Path.GetFullPath(destination), StringComparison.OrdinalIgnoreCase))
            File.Copy(source, destination, overwrite: true);
        return destination;
    }

    private static void RegisterMachineUninstaller(string uninstallerPath, string installDir)
    {
        using var key = Registry.LocalMachine.CreateSubKey(UninstallRegistryPath, writable: true)
            ?? throw new InvalidOperationException("Não foi possível registrar o desinstalador global.");
        var version = CurrentVersion();
        key.SetValue("DisplayName", MachineProductName);
        key.SetValue("DisplayVersion", version);
        key.SetValue("Publisher", "LasecSimul");
        key.SetValue("InstallLocation", installDir);
        key.SetValue("DisplayIcon", $"\"{uninstallerPath}\"");
        key.SetValue("UninstallString", $"\"{uninstallerPath}\" --uninstall-machine");
        key.SetValue("QuietUninstallString", $"\"{uninstallerPath}\" --uninstall-machine --quiet");
        key.SetValue("NoModify", 1, RegistryValueKind.DWord);
        key.SetValue("NoRepair", 1, RegistryValueKind.DWord);
        key.SetValue("EstimatedSize", 180000, RegistryValueKind.DWord);
    }

    private static int UninstallMachine(string[] args)
    {
        var quiet = args.Contains("--quiet", StringComparer.OrdinalIgnoreCase);
        if (!quiet)
        {
            Console.WriteLine("Esta operação remove o gateway, a TAP e a bridge globais de todos os usuários.");
            Console.Write("Digite REMOVER para continuar: ");
            if (!string.Equals(Console.ReadLine(), "REMOVER", StringComparison.Ordinal)) return 1602;
        }

        Run("schtasks.exe", new[] { "/End", "/TN", GatewayTaskName }, capture: true, acceptFailure: true);
        Run("schtasks.exe", new[] { "/Delete", "/TN", GatewayTaskName, "/F" }, capture: true, acceptFailure: true);
        // Versões antigas podiam deixar o processo SYSTEM vivo quando a tarefa não era encerrada.
        // O executável mantém o log aberto e impedia a remoção completa de ProgramData.
        Run("taskkill.exe", new[] { "/IM", "LasecSimul.NetworkGateway.exe", "/F" },
            capture: true, acceptFailure: true);
        Thread.Sleep(750);

        var configPath = Path.Combine(MachineProgramDataDirectory(), "network.json");
        string? bridgeGuid = null;
        string? tapDeviceInstanceId = null;
        var bridgeCreated = false;
        if (File.Exists(configPath))
        {
            try
            {
                using var document = JsonDocument.Parse(File.ReadAllText(configPath));
                var root = document.RootElement;
                if (root.TryGetProperty("bridgeGuid", out var guidValue)) bridgeGuid = guidValue.GetString();
                if (root.TryGetProperty("tapDeviceInstanceId", out var idValue)) tapDeviceInstanceId = idValue.GetString();
                if (root.TryGetProperty("bridgeCreatedByLasecSimul", out var createdValue)) bridgeCreated = createdValue.GetBoolean();
            }
            catch (Exception ex) { Console.Error.WriteLine($"Aviso: network.json inválido: {ex.Message}"); }
        }
        tapDeviceInstanceId ??= GetAdapterPnpDeviceId(TapName);
        if (bridgeGuid is null)
            RemoveRoutedTap(TapName, DefaultNetworkNamespace);

        if (!string.IsNullOrWhiteSpace(bridgeGuid))
        {
            if (bridgeCreated)
                Run("netsh.exe", new[] { "bridge", "destroy", bridgeGuid }, capture: true, acceptFailure: true);
            else if (TryGetAdapterIfIndex(TapName, out var tapIndex))
                Run("netsh.exe", new[] { "bridge", "remove", tapIndex.ToString(), "from", bridgeGuid }, capture: true, acceptFailure: true);
        }

        if (!string.IsNullOrWhiteSpace(tapDeviceInstanceId))
            Run("pnputil.exe", new[] { "/remove-device", tapDeviceInstanceId }, capture: true, acceptFailure: true);

        try { Registry.LocalMachine.DeleteSubKeyTree(UninstallRegistryPath, throwOnMissingSubKey: false); } catch { }
        TryDeleteDirectory(MachineProgramDataDirectory());

        var installDir = MachineInstallDirectory();
        var ownPath = Environment.ProcessPath;
        foreach (var file in Directory.Exists(installDir) ? Directory.EnumerateFiles(installDir) : Array.Empty<string>())
        {
            if (ownPath is not null && Path.GetFullPath(file).Equals(Path.GetFullPath(ownPath), StringComparison.OrdinalIgnoreCase)) continue;
            try { File.Delete(file); } catch { }
        }
        if (!string.IsNullOrWhiteSpace(ownPath)) MoveFileEx(ownPath, null, 0x4);
        MoveFileEx(installDir, null, 0x4);

        Console.WriteLine("Componentes globais removidos. O pacote TAP-Windows6 foi mantido no Driver Store para não afetar OpenVPN ou outro software; o adaptador LasecSimul foi removido.");
        Console.WriteLine("As extensões instaladas nos perfis dos usuários não foram removidas e podem ser desinstaladas pelo próprio VS Code.");
        return 0;
    }

    private static void TryDeleteDirectory(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, recursive: true); } catch { }
    }

    private static string? GetAdapterPnpDeviceId(string name)
    {
        var result = RunPowerShell($"$a=Get-NetAdapter -IncludeHidden -Name '{PsLiteral(name)}' -ErrorAction SilentlyContinue | Select-Object -First 1; if($a){{$a.PnPDeviceID}}", true);
        var value = result.Output.Trim();
        return value.Length == 0 ? null : value;
    }

    private static string MachineInstallDirectory() =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "LasecSimul");

    private static string MachineProgramDataDirectory() =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "LasecSimul");

    private static string SetupLogPath() => Path.Combine(MachineProgramDataDirectory(), "setup.log");

    private static void ResetSetupLog(string[] args)
    {
        try
        {
            var path = SetupLogPath();
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, $"{DateTimeOffset.Now:O} BEGIN: {string.Join(" ", args)}{Environment.NewLine}");
        }
        catch { }
    }

    private static void AppendSetupLog(string message)
    {
        try
        {
            var path = SetupLogPath();
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.AppendAllText(path, $"{DateTimeOffset.Now:O} {message}{Environment.NewLine}");
        }
        catch { }
    }

    private static string CurrentVersion() =>
        Assembly.GetExecutingAssembly().GetName().Version?.ToString(3) ?? "0.0.0";

    private static bool TryGetAdapterIfIndex(string name, out int ifIndex)
    {
        var result = RunPowerShell($"$a=Get-NetAdapter -IncludeHidden -Name '{PsLiteral(name)}' -ErrorAction SilentlyContinue; if($a){{$a.ifIndex}}", true);
        return int.TryParse(result.Output.Trim(), out ifIndex);
    }

    private static int RunElevated(string[] originalArgs, string operation)
    {
        var executable = Environment.ProcessPath ?? throw new InvalidOperationException("Caminho do instalador indisponível.");
        var info = new ProcessStartInfo { FileName = executable, UseShellExecute = true, Verb = "runas" };
        info.ArgumentList.Add(operation);
        if (originalArgs.Contains("--quiet", StringComparer.OrdinalIgnoreCase))
            info.ArgumentList.Add("--quiet");
        var physical = ValueAfter(originalArgs, "--bridge-interface");
        if (physical is not null) { info.ArgumentList.Add("--bridge-interface"); info.ArgumentList.Add(physical); }
        var networkMode = ValueAfter(originalArgs, "--network-mode");
        if (networkMode is not null) { info.ArgumentList.Add("--network-mode"); info.ArgumentList.Add(networkMode); }
        using var process = Process.Start(info) ?? throw new InvalidOperationException("Não foi possível iniciar o provisionamento elevado.");
        process.WaitForExit();
        return process.ExitCode;
    }

    private static bool IsAdministrator() => new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator);
    private static string? ValueAfter(string[] args, string name) { var i = Array.FindIndex(args, item => item.Equals(name, StringComparison.OrdinalIgnoreCase)); return i >= 0 && i + 1 < args.Length ? args[i + 1] : null; }
    private static string PsLiteral(string value) => value.Replace("'", "''");
    private static CommandResult RunPowerShell(string command, bool capture) => Run("powershell.exe", new[] { "-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", command }, capture);

    // Provisioning steps shell out to netsh / New-NetNat / Set-NetIPInterface /
    // devcon. Any of those can hang indefinitely on a broken host (WinNAT held by
    // Docker/WSL/Hyper-V, a stuck driver install, an adapter mid-reset), and a
    // plain WaitForExit() would then block the whole elevated installer forever
    // (observed: ~40 min "continuando a reparação" with no error). Bound every
    // command: on timeout, kill the process tree, log it, and fail fast with a
    // diagnostic instead of hanging.
    private const int DefaultCommandTimeoutSeconds = 120;

    private static CommandResult Run(string executable, IEnumerable<string> arguments, bool capture, bool acceptFailure = false, int timeoutSeconds = DefaultCommandTimeoutSeconds)
    {
        var info = new ProcessStartInfo { FileName = executable, UseShellExecute = false, RedirectStandardOutput = capture, RedirectStandardError = capture, CreateNoWindow = capture };
        var argumentList = arguments.ToArray();
        foreach (var argument in argumentList) info.ArgumentList.Add(argument);
        using var process = Process.Start(info) ?? throw new InvalidOperationException($"Não foi possível iniciar {executable}.");

        var outputBuilder = new System.Text.StringBuilder();
        if (capture)
        {
            // Drain both pipes asynchronously so a full stderr buffer cannot
            // deadlock the wait, and so we still capture partial output on timeout.
            process.OutputDataReceived += (_, e) => { if (e.Data != null) lock (outputBuilder) outputBuilder.AppendLine(e.Data); };
            process.ErrorDataReceived += (_, e) => { if (e.Data != null) lock (outputBuilder) outputBuilder.AppendLine(e.Data); };
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
        }

        var timeoutMs = timeoutSeconds > 0 ? timeoutSeconds * 1000 : -1;
        if (!process.WaitForExit(timeoutMs))
        {
            try { process.Kill(entireProcessTree: true); } catch { }
            try { process.WaitForExit(5000); } catch { }
            string partial;
            lock (outputBuilder) partial = outputBuilder.ToString().Trim();
            AppendSetupLog($"COMMAND: {executable} {string.Join(" ", argumentList)}; TIMEOUT após {timeoutSeconds}s (processo encerrado){Environment.NewLine}{partial}");
            if (acceptFailure) return new CommandResult(-1, partial);
            throw new InvalidOperationException(
                $"{executable} não respondeu em {timeoutSeconds}s e foi encerrado (provável travamento de rede: WinNAT ocupado por Docker/WSL/Hyper-V, driver TAP preso ou adaptador em reset). Veja {Path.Combine(Environment.GetEnvironmentVariable("ProgramData") ?? "C:\\ProgramData", "LasecSimul", "setup.log")}.");
        }
        string output;
        lock (outputBuilder) output = outputBuilder.ToString();
        AppendSetupLog($"COMMAND: {executable} {string.Join(" ", argumentList)}; exit={process.ExitCode}{Environment.NewLine}{output.Trim()}");
        if (!acceptFailure && process.ExitCode != 0 && !capture) throw new InvalidOperationException($"{executable} falhou com código {process.ExitCode}.");
        return new CommandResult(process.ExitCode, output);
    }

    private static string PreparePayloadDirectory() { var root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LasecSimul", "InstallerPayload"); Directory.CreateDirectory(root); return root; }
    // O gateway antigo pode ainda estar saindo (schtasks /End nao espera): o executavel fica em uso por alguns
    // segundos. Um gateway que sobrou e' encerrado; e' so' nosso.
    private static string ExtractGateway(string destination)
    {
        for (var attempt = 0; ; ++attempt)
        {
            try
            {
                return ExtractResource("NetworkGateway", destination);
            }
            catch (IOException) when (attempt < 20)
            {
                if (attempt == 0)
                    Run("taskkill.exe", new[] { "/F", "/IM", Path.GetFileName(destination) }, capture: true, acceptFailure: true);
                Thread.Sleep(500);
            }
        }
    }

    private static string ExtractResource(string resourceName, string destination) { Directory.CreateDirectory(Path.GetDirectoryName(destination)!); using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(resourceName) ?? throw new InvalidOperationException($"Recurso '{resourceName}' não foi embutido."); using var output = File.Create(destination); stream.CopyTo(output); return destination; }

    private static string? ResolveCodeCli()
    {
        var candidates = new List<string>();
        AddIfPresent(candidates, Environment.GetEnvironmentVariable("LASECSIMUL_CODE_CLI"));
        foreach (var name in new[] { "code.cmd", "code.exe", "code-insiders.cmd", "code-insiders.exe", "codium.cmd", "codium.exe" }) AddIfPresent(candidates, ResolveFromPath(name));
        AddIfPresent(candidates, Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "Microsoft VS Code", "bin", "code.cmd"));
        AddIfPresent(candidates, Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Microsoft VS Code", "bin", "code.cmd"));
        return candidates.FirstOrDefault();
    }
    private static void AddIfPresent(ICollection<string> values, string? path) { if (!string.IsNullOrWhiteSpace(path) && File.Exists(path) && !values.Contains(path, StringComparer.OrdinalIgnoreCase)) values.Add(path); }
    private static string? ResolveFromPath(string fileName) { foreach (var part in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)) { try { var candidate = Path.Combine(part, fileName); if (File.Exists(candidate)) return candidate; } catch { } } return null; }
    private static string? GetInstalledExtensionVersion(string cli)
    {
        var result = RunCodeCli(cli, new[] { "--list-extensions", "--show-versions" }, capture: true);
        if (result.ExitCode != 0) return null;
        foreach (var rawLine in result.Output.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
        {
            var line = rawLine.Trim();
            var separator = line.LastIndexOf('@');
            if (separator <= 0) continue;
            if (line[..separator].Equals(ExtensionId, StringComparison.OrdinalIgnoreCase))
                return line[(separator + 1)..];
        }
        return null;
    }

    private static int RunInstall(string cli, string vsix) =>
        RunCodeCli(cli, new[] { "--install-extension", vsix, "--force" }, capture: false).ExitCode;

    private static CommandResult RunCodeCli(string cli, IEnumerable<string> arguments, bool capture)
    {
        var info = new ProcessStartInfo
        {
            UseShellExecute = false,
            RedirectStandardOutput = capture,
            RedirectStandardError = capture,
            CreateNoWindow = capture,
        };
        if (cli.EndsWith(".cmd", StringComparison.OrdinalIgnoreCase))
        {
            info.FileName = Environment.GetEnvironmentVariable("ComSpec") ?? "cmd.exe";
            info.ArgumentList.Add("/d");
            info.ArgumentList.Add("/c");
            info.ArgumentList.Add(cli);
        }
        else info.FileName = cli;
        foreach (var argument in arguments) info.ArgumentList.Add(argument);
        using var process = Process.Start(info) ?? throw new InvalidOperationException("Não foi possível iniciar a CLI do VS Code.");
        var output = capture ? process.StandardOutput.ReadToEnd() + process.StandardError.ReadToEnd() : string.Empty;
        process.WaitForExit();
        return new CommandResult(process.ExitCode, output);
    }

    private readonly record struct CommandResult(int ExitCode, string Output);
    private readonly record struct PhysicalAdapter(int IfIndex, string Name, string Description, int RouteMetric);
    private readonly record struct BridgeInfo(string Guid, bool CreatedByLasecSimul);
    private readonly record struct MachineStatus(bool Healthy, string Details);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern bool MoveFileEx(string existingFileName, string? newFileName, uint flags);
}

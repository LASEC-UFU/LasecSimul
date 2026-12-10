import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import {
  buildCreateScript,
  buildRemoveScript,
  normalizeVirtualPortName,
  parseCom0comParameters,
  virtualPortPrivateName,
  virtualPortsFrom,
} from "./virtualPorts";

(async () => {
  const { test, finish } = createTestRunner("portas seriais virtuais do LasecSimul (com0com)");

  await test("nome da porta: COMn normalizado, nomes simples aceitos, reservados e inválidos recusados", () => {
    const name = (input: string) => {
      const result = normalizeVirtualPortName(input);
      return "name" in result ? result.name : `erro: ${result.error}`;
    };
    assert(name(" com3 ") === "COM3", name(" com3 "));
    assert(name("COM255") === "COM255", name("COM255"));
    assert(name("COM0").startsWith("erro"), "COM0");
    assert(name("COM256").startsWith("erro"), "COM256");
    assert(name("COMX").startsWith("erro"), "COMX");
    assert(name("CNCA0") === "CNCA0", name("CNCA0"));
    assert(name("Pactware_1") === "Pactware_1", name("Pactware_1"));
    assert(name("LSIM_COM3").startsWith("erro"), "o prefixo da ponta oculta é reservado");
    assert(name("lsim_x").startsWith("erro"), "o prefixo é reservado sem distinção de maiúsculas");
    assert(name("COM 3").startsWith("erro"), "espaço");
    assert(name("\\\\.\\COM3").startsWith("erro"), "caminho de dispositivo");
    assert(name("").startsWith("erro"), "vazio");
  });

  await test("ponta oculta: LSIM_ + nome (mesma convenção do Core e do plugin da Serial Port)", () => {
    assert(virtualPortPrivateName("COM3") === "LSIM_COM3", virtualPortPrivateName("COM3"));
  });

  await test("lista só os pares do LasecSimul cuja porta pública está presente agora", () => {
    const output = [
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCA0",
      "    PortName    REG_SZ    COM20",
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCB0",
      "    PortName    REG_SZ    -",
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCA7",
      "    PortName    REG_SZ    COM#",
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCB7",
      "    PortName    REG_SZ    LSIM_COM3",
      "    HiddenMode    REG_DWORD    0xffffffff",
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCB8",
      "    PortName    REG_SZ    LSIM_COM9",
      "    HiddenMode    REG_DWORD    0xffffffff",
      "",
      "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters\\CNCB9",
      "    PortName    REG_SZ    LSIM_Pactware",
      "",
    ].join("\r\n");
    const parameters = parseCom0comParameters(output);
    assert(parameters.get("CNCB7")?.PortName === "LSIM_COM3", JSON.stringify([...parameters]));
    assert(parameters.get("CNCB7")?.HiddenMode === "0xffffffff", "HiddenMode");
    // COM9's pair was removed (its parameters stay in the registry, but COM9 is not in SERIALCOMM).
    const ports = virtualPortsFrom(parameters, ["COM1", "COM20", "CNCB0", "com3", "Pactware"]);
    assert(JSON.stringify(ports) === JSON.stringify(["COM3", "Pactware"]), ports.join(","));
  });

  await test("script de criação: COMn nasce como COM# (classe Ports) e recebe o número pedido", () => {
    const script = buildCreateScript("C:\\ext\\bundled\\com0com\\x64", "COM3", "C:\\Temp\\it's.log");
    assert(script.includes("Set-Location -LiteralPath 'C:\\ext\\bundled\\com0com\\x64'"), "pasta do setupc");
    assert(script.includes("$log = 'C:\\Temp\\it''s.log'"), "aspas simples escapadas");
    assert(script.includes("'install', 'PortName=COM#', 'PortName=LSIM_COM3,HiddenMode=yes'"), "par instalado");
    assert(script.includes("'RealPortName=COM3'"), "número pedido");
    assert(script.includes("--silent"), "sem diálogos do setupc");
    assert(script.indexOf("Find-Pair (Invoke-Setupc @('list') -AllowFailure)") < script.indexOf("'install'"),
      "par já existente não é recriado; sem driver, o list inicial pode falhar");
  });

  await test("script de criação: nome que não é COMn vai direto como nome da porta", () => {
    const script = buildCreateScript("C:\\x", "Pactware", "C:\\l.log");
    assert(script.includes("'PortName=Pactware', 'PortName=LSIM_Pactware,HiddenMode=yes'"), "par instalado");
    assert(!script.includes("RealPortName"), "sem troca de número");
  });

  await test("script de remoção: remove só o par cuja ponta oculta é LSIM_<nome>", () => {
    const script = buildRemoveScript("C:\\x", "COM3", "C:\\l.log");
    assert(script.includes("Find-Pair (Invoke-Setupc @('list')) 'LSIM_COM3'"), "procura o par");
    assert(script.includes("Invoke-Setupc @('remove', $pair)"), "remove pelo número do par");
  });

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();

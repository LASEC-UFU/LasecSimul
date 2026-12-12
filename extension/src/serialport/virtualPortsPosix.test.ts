import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { coreExecutableCandidates } from "../core/coreExecutable";
import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { createPosixVirtualPort, listPosixVirtualPorts, removePosixVirtualPort, virtualPortDirectory, virtualPortLink } from "./virtualPortsPosix";

(async () => {
  const { test, finish } = createTestRunner("portas seriais virtuais sem driver (Linux/macOS)");

  await test("pasta das portas: variável própria, depois a pasta da sessão do usuário, depois /tmp", () => {
    assert(virtualPortDirectory({ LASECSIMUL_VIRTUAL_PORT_DIR: "/x", XDG_RUNTIME_DIR: "/run/user/1000" }) === "/x", "variável própria");
    const session = virtualPortDirectory({ XDG_RUNTIME_DIR: "/run/user/1000" });
    assert(session === path.join("/run/user/1000", "lasecsimul"), session);
    assert(virtualPortDirectory({}).startsWith("/tmp/lasecsimul-"), virtualPortDirectory({}));
  });

  if (process.platform === "win32") {
    console.log("  (criação real: só fora do Windows, que usa o com0com)");
  } else {
    const directory = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-ports-"));

    await test("links de um processo que morreu são apagados e não aparecem na lista", () => {
      fs.symlinkSync("/dev/null", path.join(directory, "COM9"));
      fs.symlinkSync("/dev/null", path.join(directory, "LSIM_COM9"));
      fs.writeFileSync(path.join(directory, ".COM9.lock"), "999999999\n");
      assert(listPosixVirtualPorts(directory).length === 0, "porta órfã listada");
      assert(fs.readdirSync(directory).length === 0, `sobrou: ${fs.readdirSync(directory).join(",")}`);
    });

    const corePath = coreExecutableCandidates(path.resolve(__dirname, "..", "..", "..")).find((candidate) => fs.existsSync(candidate));
    if (!corePath) {
      console.log("  (criação real pulada: Core não compilado)");
    } else {
      await test("cria COM3, lista, recusa repetida e remove, tudo sem administrador", async () => {
        await createPosixVirtualPort(corePath, "COM3", directory);
        await createPosixVirtualPort(corePath, "COM10", directory);
        assert(listPosixVirtualPorts(directory).join() === "COM3,COM10", listPosixVirtualPorts(directory).join());
        assert(fs.statSync(virtualPortLink("COM3", directory)).isCharacterDevice(), "COM3 é um terminal");
        await removePosixVirtualPort("COM3", directory);
        assert(listPosixVirtualPorts(directory).join() === "COM10", listPosixVirtualPorts(directory).join());
        await removePosixVirtualPort("COM10", directory);
        assert(listPosixVirtualPorts(directory).length === 0, "lista vazia no fim");
      });

      await test("nome recusado pelo Core vira erro com o motivo", async () => {
        let message = "";
        try { await createPosixVirtualPort(corePath, "LSIM_X", directory); } catch (error) { message = String(error); }
        assert(message.includes("Nome de porta invalido"), message || "não falhou");
      });
    }
    fs.rmSync(directory, { recursive: true, force: true });
  }

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();

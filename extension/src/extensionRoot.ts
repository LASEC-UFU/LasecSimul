import * as fs from "fs";
import * as path from "path";

let cachedRoot: string | undefined;

/**
 * Pasta da extensão (a do `package.json`), subindo a partir do arquivo em execução. Não conta níveis
 * de `__dirname`: no pacote publicado o código do host é um arquivo só (`out/extension.bundle.js`,
 * ver `scripts/package-release.js`) e no desenvolvimento são centenas em `out/**`.
 */
export function extensionRoot(): string {
  if (cachedRoot !== undefined) return cachedRoot;
  let directory = __dirname;
  while (!fs.existsSync(path.join(directory, "package.json"))) {
    const parent = path.dirname(directory);
    if (parent === directory) throw new Error(`package.json da extensão não encontrado acima de ${__dirname}`);
    directory = parent;
  }
  cachedRoot = directory;
  return directory;
}

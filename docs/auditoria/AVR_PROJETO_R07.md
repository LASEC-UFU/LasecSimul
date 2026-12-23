# Perfil AVR no arquivo de projeto — R07 parcial

Atualização posterior: [seleção e carga de firmware no editor](AVR_FIRMWARE_EDITOR_R07.md) liga o menu/Run ao provider explícito e valida o carregador TypeScript com o Core/DLLs reais. A inserção visual do perfil e os gates de placas/periféricos continuam abertos. As pendências abaixo descrevem a entrega anterior de persistência.

O componente raiz `mcu.checked` conserva agora o perfil de criação, o caminho do descritor e a geometria dos pinos no `.lsproj`. Os conversores reais projeto/editor preservam esses campos; a reconstrução e a inserção pelo CoreClient enviam `profile` e `chipDescriptor` no objeto checkedMcu, e os pinos no campo normal do comando. A geometria salva vem dos pinos atuais do editor.

Fragmento de componente no projeto:

```json
{
  "id": "avr",
  "typeId": "mcu.checked",
  "properties": {},
  "checkedMcu": {
    "profile": "avr-gpio",
    "chipDescriptor": "chips/atmega328p-16mhz.lqchip",
    "pins": [{"id": "PB0", "x": 0, "y": 0}, {"id": "PB5", "x": 64, "y": 12}]
  },
  "visual": {"x": 100, "y": 200, "rotation": 90}
}
```

O fluxo de gravação do editor relativiza o descritor em relação ao destino do projeto, incluindo Save As. Ao abrir, resolve o caminho em relação à pasta do projeto; mover a pasta com seus descritores conserva a referência. O serializer isolado valida e conserva o caminho fornecido, como faz com as outras referências; a conversão relativo/absoluto pertence aos conversores do editor.

O serializer recusa perfil ausente/inválido, configuração checked em outro tipo, campos inesperados, pinos duplicados/sem nome lógico ou coordenadas não finitas. A gravação também valida antes de substituir o arquivo anterior. O schema JSON declara a configuração e sua associação com `mcu.checked`. A conferência final do modelo/pinos e a leitura do arquivo continuam no Core ao criar o componente: a validação do JSON não prova que o arquivo existe ou representa o chip correto.

## Validação e reprodução

```powershell
cd extension
npm run compile
npx tsc -p tsconfig.test.json
node out-test/test/project/ProjectSerializer.test.js
node out-test/src/project/checkedMcuProject.test.js
node out-test/src/ipc/CoreClient.test.js
node out-test/src/core/schematicModel.test.js
```

O teste de serializer verifica salvar/reabrir, geometria/orientação, caminho Unicode, projeto relocado, recusas e preservação do arquivo após tentativa de salvar campo de autoload inválido. O teste do editor usa os conversores, estado e fila de inserção reais e um CoreClient real contra servidor IPC mock; só a superfície VS Code é substituída. Exige caminho absoluto no destino movido, pinos preservados/atualizados e payload exato sem disparar carga de firmware. Isso não é uma execução visual no VS Code nem uma nova campanha nativa.

Passaram a compilação de host/Webview/laboratório, os testes de serializer (incluindo quatro fixtures anteriores), o ensaio do editor, **16 testes CoreClient** e **18 testes do modelo esquemático**. [Manifesto e logs](execucao/r07-avr-project/manifesto.json) identificam fontes, ferramenta e comandos. A evidência nativa da [criação IPC](AVR_IPC_R07.md) permanece anterior e separada; o Core e as DLLs não foram recompilados nesta rodada.

## O que ainda falta

Este perfil continua explícito e experimental para componentes no circuito raiz. Não há seleção de placas na paleta, assistente de criação, integração checked a definições de subcircuito ou exportação Dashboard. Não se grava caminho de DLL nem se carrega firmware automaticamente ao abrir. O botão Run/fluxo visual de firmware checked ainda precisa ser integrado antes de anunciar operação completa pelo editor. Arduino Uno/Leonardo, demais IPs/ISA, comparação independente, velocidades globais/consumidores, desempenho IRQ100k, soak e distribuição/licenças continuam nos gates da auditoria integral.

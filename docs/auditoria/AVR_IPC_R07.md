# Criação AVR pelo IPC e cliente da extensão — R07 parcial

Atualização posterior: [perfil no arquivo de projeto](AVR_PROJETO_R07.md) acrescenta persistência e conversores do editor para o circuito raiz. A seleção visual, carga de firmware pelo editor e aceite de placas permanecem abertos.

O Core registra a fábrica explícita `mcu.checked`. O cliente TypeScript oferece `addCheckedMcu({profile: "avr-gpio", chipDescriptor}, pins, instanceName)`, que usa o comando normal `addComponent`. A criação lê e valida o descritor finito e monta o McuComponent/adaptador GPIO; biblioteca e firmware só são carregados pelo comando posterior `loadMcuFirmware`, com backend `lqemu` explícito.

Exemplo de criação IPC:

```json
{
  "typeId": "mcu.checked",
  "checkedMcu": {
    "profile": "avr-gpio",
    "chipDescriptor": "C:/chips/atmega328p-16mhz.lqchip"
  },
  "pins": [{"id": "PB0", "x": 0, "y": 0}, {"id": "PB5", "x": 10, "y": 0}]
}
```

O campo checkedMcu só é aceito para esse tipo, com as duas chaves previstas. Perfil, descritor, pinos duplicados/desconhecidos e coordenadas inválidas são recusados. A fábrica usa a mesma validação de perfil do adaptador e leitura limitada a 16 MiB. Criar o componente não carrega a DLL. O firmware posterior precisa corresponder ao descritor do componente.

## Evidência

`CheckedAvrIpcTest.cpp` inicia o CoreApplication real e conversa por named pipe, sem registrar fábrica de teste. Cria MCU, fonte 5 V, resistor 1 kohm e terra pelo IPC, conecta os fios e realiza dois ciclos de Start/carga/Resume/Stop no mesmo componente. Observadores internos verificam os níveis físicos após os ciclos 3/10/15; a consulta IPC verifica o nível final carregado de aproximadamente 4,807692 V. A CPU continua executando até a pausa em 1500 ns.

Passaram **16 cenários IPC/32 inicializações AVR**, com os dois modelos, os fatores 1/1,5/2/2,5/3/Livre, troca em execução e dois casos usando provider GCC no Core MSVC. Cada cenário recusa dez criações inválidas antes do componente válido, exige identidade de carga nova, instância estável, ausência de arena e unload após Stop. O ID da execução é aleatório: exige-se valor novo e não nulo; a geração de carga é crescente.

A consulta de tensões lê o snapshot assíncrono documentado do Core. A flag de pausa é publicada antes do callback de descanso que atualiza o quadro. O teste aguarda a publicação correta por até um segundo e exige que o tempo virtual permaneça em 1500 ns. A primeira versão do teste exigia atualização síncrona e falhou; essa premissa foi corrigida sem mudar o solver, o Scheduler ou o contrato da telemetria.

Também passaram **30 cenários/60 inicializações AVR pelo circuito**, **12 cenários F411** de regressão e **16 testes CoreClient**, além da compilação da extensão. Os fatores nesta campanha verificam causalidade e conteúdo; não medem velocidade sustentada.

O grafo comum completo foi compilado inicialmente em diretório isolado. Após as correções do teste, Ninja reutilizou os **80 objetos comuns inalterados** e recompilou/religou apenas o teste IPC. O manifesto final identifica o cache, fontes, objetos, ferramentas, DLLs externas e artefatos protegidos. Esse resultado é um build incremental validado, não uma segunda compilação limpa. O runner aceita `--ipc` e, opcionalmente, `--reuse-build <cache-isolado>`; sem essa opção constrói em diretório novo.

[Manifesto Core e logs](execucao/r07-avr-ipc/manifesto.json), [build inicial](execucao/r07-avr-ipc/build-initial.log) e [manifesto da extensão](execucao/r07-avr-ipc-client/manifesto.json). Só texto e disassembly do fixture próprio são publicados; executáveis, DLLs, ELF e fontes de terceiros ficam fora do pacote.

## Pendências preservadas

Este marco entrega a criação pelo SDK/IPC. Faltam metadados da paleta, seleção visual, serialização/reabertura de projeto, autoload de firmware e roteamento/aliases de placas. O perfil continua o laboratório GPIO descrito em [AVR_GPIO_CORE_R07.md](AVR_GPIO_CORE_R07.md): não certifica Uno/Leonardo, ISA completa ou periféricos ausentes. Continuam abertos Xtensa/LX6/LX7, Due, demais gates F411, IRQ100k, gráficos/FPGA/CLP/áudio com velocidades globais, soak e distribuição reconstruível/licenças. O objetivo integral da auditoria permanece aberto.

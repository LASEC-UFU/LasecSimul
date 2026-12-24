# R08: criação SAM3X pela fábrica do Core e cliente TypeScript real

Marco posterior: [SAM3X no editor e em projetos portáveis](SAM3X_EDITOR_R08.md)
avança paleta, salvamento e carga de firmware do componente experimental.
As restrições de interface registradas nesta etapa descrevem seu aceite original.

O perfil experimental `sam3x-pio-clock` passa a ser uma opção explícita de
`mcu.checked`, ao lado de `avr-gpio`. O Core pode inspecionar o descritor,
criar o MCU, ligar seus pinos e carregar firmware pelo IPC habitual, sem
registrar uma fábrica especial no teste. O `CoreClient` expõe essas operações
e o carregamento explícito de grupos do serviço LQEMU.

A interface de seleção de placas e a persistência de projetos SAM ainda
não estão aceitas. A extensão continua com o fluxo de inserção AVR anterior.
Esta entrega é a fronteira Core/SDK/IPC necessária para essa integração.

## Comportamento e contrato

`inspectCheckedMcu` aceita somente `profile` e `chipDescriptor`. A seleção
`sam3x-pio-clock` usa o adaptador SAM já existente para validar o descritor,
retornando `cortex-m3` e 103 nomes lógicos; PC0/ERASE permanece fora do PIO.
O overload C++ anterior conserva a seleção AVR, mantendo compatibilidade.

Inspecionar ou criar um componente não carrega a DLL nem inicia a CPU.
Perfis desconhecidos, descritor de outra família, campos de biblioteca na
criação/inspeção e pinos inválidos ou duplicados são recusados. Coordenadas
continuam sujeitas à validação anterior da fábrica. A biblioteca nativa e
o firmware são escolhidos separadamente, por caminhos explícitos.

Exemplo do cliente, com caminhos já resolvidos pelo chamador:

```typescript
const profile = { profile: "sam3x-pio-clock" as const, chipDescriptor };
const info = await client.inspectCheckedMcu(profile);
const chip = await client.addCheckedMcu(profile);
await client.run({ startPaused: true });
const loaded = await client.loadCheckedMcuFirmwareGroup([{
  instanceId: chip.instanceId, cpuLibrary, chipDescriptor,
  firmwarePath, firmwareFormat: "elf",
}]);
await client.resume();
```

O helper de grupo pede `backend: lqemu-service`, conserva as identidades
de execução/instância/geração como strings e valida um ou dois membros,
IDs canônicos únicos, caminhos vazios e campos estranhos antes do envio.
As restrições de capacidades continuam sendo verificadas pelo Core.
O clock dinâmico SAM usado aqui requer grupo com um único MCU; aceitar
dois membros no helper não certifica SAM com clocks independentes.

## Validação funcional

O firmware é exatamente o ELF do [startup SAM/CMSIS publicado](SAM3X_SDK_STARTUP_R08.md),
com `Reset_Handler`, `SystemInit`, cálculo de clock e linker originais do
SDK fixado. A aplicação e os handlers PIO/SysTick são próprios. Não é
execução de `main/init`, variante ou sketch Arduino completos.

A campanha C++ usa um `CoreApplication` real, fábricas padrão e named pipe.
Após as recusas de configuração, liga PB27 a PB26, carregando a saída com
1 kΩ para terra. O próprio circuito realimenta a entrada e produz a IRQ;
o teste não injeta diretamente o evento PIO. A tensão alta esperada inclui
a resistência de saída de 46 Ω e o stamp de entrada de 10 MΩ já existente:
`(3,3 / 46) / (1 / 46 + 1 / 1000 + 1e-7)`.

Em cada época, os pinos devem estar altos aos 18.000.000 ns relativos e
baixos aos 22.000.000 ns, com pausa nesse segundo instante. O teste exige
igualdade elétrica entre entrada e saída, saúde do MCU, ausência da arena
legada, publicação do nível baixo, geração crescente e retenção da mesma
identidade de execução/instância. Há três cargas e paradas de firmware
na mesma execução; não são três reinícios globais do runtime nativo.

A grade cobre 1/1,5/2/2,5/3/Livre e troca 1→3→Livre, com idle desligado e
ligado: 14 processos, 42 épocas. A troca retorna a 1 no começo de cada
época, passa a 3 em 10 ms e a Livre em 19 ms de tempo virtual.

O cliente TypeScript também conversa com esse Core real, sem servidor IPC
simulado. Uma fonte elétrica externa produz a borda de PB26 após observar
PB27 alto; três épocas verificam alto/baixo, ordem temporal, gerações,
retenção de execução, mudanças 1→3→Livre e encerramento do processo.
Esse ensaio usa observação assíncrona, sem alegar os mesmos instantes
exatos da sonda C++ agendada no Scheduler.

As regressões repetem os 52 processos/104 épocas do startup SDK, incluindo
os quatro controles de reset ignorado, e exigem traces/estados idênticos
à referência. Outros 16 processos/32 épocas verificam o IPC AVR anterior,
incluindo retirada da DLL. A compilação TypeScript do projeto e a suíte
unitária do `CoreClient` também fazem parte da campanha.

## Composição e evidências

O runner `engine/integration/qemu-static/test_sam3x_ipc.py` recebe
`--native <build/report.json> --sdk <referência-sdk/report.json> --baseline
<referência-pio/report.json> --output <pasta-nova>`. `--smoke` reduz a grade;
o aceite publicado exige a campanha completa. O build é copiado para uma
pasta privada, com cache reconfigurado e referências preservadas por hash.
TypeScript compila primeiro; C/C++ usa no máximo duas tarefas depois.

O provedor ARM e o ELF do SDK são reutilizados por hash. A DLL permanece
`e1c2c17c2ea091f483b3ca191d131f3971bdbb3f06f743360c8913e637ec3848`.
Não há alteração dos IPs SAM ou do backend nativo nesta etapa. Os quatro
arquivos Core alterados em relação à campanha SDK anterior são registrados
explicitamente no relatório, preservando a procedência da referência.
Dos 80 objetos comuns do Core, 78 permaneceram idênticos; foram recompilados
o `CoreApplication` e o objeto de dados gerados, além da fábrica/biblioteca
checked e dos clientes necessários.

O publisher `publish_sam3x_ipc.py` verifica a grade, os hashes, os logs e
a igualdade dos traces antes de produzir o
[manifesto](execucao/r08-sam3x-ipc/manifesto.json) e o
[pacote textual](execucao/r08-sam3x-ipc/evidencia-texto.zip).
O pacote contém fontes próprias, relatórios e logs; os corpos do SDK,
DLLs, ELFs, ROMs, áudio e logs privados do computador ficam fora.
São 1.249 entradas textuais. Um fonte TypeScript preexistente contém um
separador NUL literal; ele é preservado como string JSON escapada, com
hash e caminho originais, permitindo reconstruir seus bytes sem incluir
uma entrada binária. Esse fonte não foi alterado no produto.

## Limites e próximos gates

Os fatores são configurações de ritmo; a igualdade dos instantes virtuais
não demonstra que o PC sustente o fator solicitado. Não há medição nova
de throughput, IRQ100k, consumo de memória ou temperatura nesta etapa.

Continuam pendentes paleta/seleção de placa, persistência SAM, depuração,
Arduino completo e bibliotecas, ROM/GPNVM, demais IPs e fidelidade física.
Restart/unload/rollback nativos completos, clocks independentes, distribuição
e licenças, soak/RSS, taxas sustentadas globais e os demais alvos da auditoria
também permanecem abertos. A meta integral continua ativa.

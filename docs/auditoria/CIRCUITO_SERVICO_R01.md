# Serviço ligado ao circuito e ao IPC — R01/R04 parcial

A `SimulationSession` agora pode carregar um grupo de uma ou duas MCUs no serviço nativo persistente. Cada `McuComponent` usa seu próprio binding, memória, módulos, pinos e identidade de execução. A nova rota IPC é explícita; a extensão ainda não ganhou uma seleção gráfica desse modo. O backend exclusivo existente continua disponível.

Atualização posterior: [owner residente](OWNER_RESIDENTE_R01.md) separa Stop da execução e shutdown final. As descrições abaixo de fechamento terminal em `stopSimulation` registram o comportamento deste primeiro marco; a implementação posterior conserva serviço/worker durante Stop/Start e fecha ambos no shutdown.

## Contrato implementado

`loadCheckedMcuFirmwareGroup` recebe imagens e `loadCheckedMcuFirmwareFileGroup` decodifica todos os arquivos no caminho frio. O carregador confere componentes distintos, biblioteca comum, descritores/modelos, memória e disponibilidade dos componentes antes de abrir os bindings. O plano fixa quantidade, ordem e perfis dos cores durante a vida do serviço. Trocar esse plano ou carregar sobre uma MCU em execução é recusado.

Uma única tarefa no worker do Scheduler prepara a época e abre todos os membros. Nenhuma instrução convidada é executada durante essa tarefa. Se um membro falhar, o carregador tenta retirar todos; erro de retirada é propagado, sem liberar à força recursos ainda ocupados. A validação fria não substitui recusas do provedor ao criar/mapear o contexto.

Depois de `stopMcuFirmware` em todos os membros, o mesmo grupo pode ser carregado outra vez, preservando fase nativa e avançando as gerações dos componentes. O runtime antigo só é substituído depois de construídos os metadados do novo. A retirada cancela os wakeups dos módulos e invalida os callbacks do driver. Fechar um membro não fecha o peer. `stopSimulation` fecha os bindings e depois o serviço, ainda no worker dono, antes de parar o Scheduler.

O serviço atual exige `LASECSIMUL_LQEMU_CLOCK=rational` no processo, antes de sua inicialização. Adaptadores que exigem alteração dinâmica de clock são recusados nesta rota. Falha na preparação da época fecha o serviço no owner. O encerramento final é terminal: esse marco não implementa nova inicialização nativa após `stopSimulation`, unload da DLL, hot-plug ou múltiplos serviços independentes no mesmo processo.

## IPC

Mensagem `loadMcuFirmwareGroup`, protocolo existente, com payload:

```json
{
  "backend": "lqemu-service",
  "instances": [
    {
      "instanceId": "0",
      "cpuLibrary": "C:/pacote/lqemu-cpu-arm.dll",
      "chipDescriptor": "C:/pacote/perfil.lqchip",
      "firmwarePath": "C:/firmware/programa.bin",
      "firmwareFormat": "bin"
    }
  ]
}
```

Cada membro aceita formato `auto`, `elf` ou `bin` e `rawBase` opcional. `instanceId` é uma string decimal de 32 bits, integralmente validada. A resposta conserva a identificação da requisição e devolve `instances` com a identidade de execução de cada componente. GDB e `startPaused` são recusados; isso não cria um depurador por grupo. O exemplo descreve o contrato, não um pacote distribuível já aprovado.

## Evidência

[Manifesto e hashes](execucao/r01-service-mcu-group/manifesto.json) e [ZIP textual](execucao/r01-service-mcu-group/evidence.zip). O Core foi compilado em diretório novo, com MSVC e grafo compartilhado de 117 tarefas. O provedor nativo não mudou: foi reutilizado com SHA256 e fontes conferidos contra o marco de idle. O executável existente em `core/build/Release` e os outros quatro artefatos protegidos permaneceram intactos.

| Ensaio | Resultado |
|---|---|
| Grupo real, 16/12 MHz × seis fatores | 12 casos, três recargas por caso, 72 sessões válidas |
| Falha no mapeamento do segundo membro | 24 bindings abertos e retirados antes de executar firmware; grupo válido admitido depois |
| Recusas por componentes/perfis, payload e grupo ocupado | 156 recusas esperadas na matriz de grupos |
| Caminho exclusivo e IPC anterior | seis casos aprovados |
| Scheduler e McuComponent | duas suítes aprovadas |
| Modo de clock sem a capacidade racional | recusa, fechamento terminal no owner e memórias retiradas |

O fixture liga a saída de cada MCU à entrada da outra, com resistor e terra, usando o circuito/MNA real da Session. Os dois firmwares escrevem, leem o peer e publicam o eco. As verificações exigem nível elétrico acima de 3 V, eco igual a um, timestamps nas bordas calculadas e ausência de arena externa. Nos fatores `1`, `1.5`, `2`, `2.5`, `3` e Livre (`0`), os mesmos dados e bordas são exigidos. O perfil de 12 MHz confere a fase racional retida entre recargas; não reinicia artificialmente essa fase em cada grupo.

As tentativas anteriores ficam identificadas na evidência: seleção involuntária de GCC encontrou incompatibilidades preexistentes do Core em PythonRuntime/CrashGuard; uma execução sem clock racional foi recusada. Um diagnóstico posterior usou um teste positivo para provocar essa recusa e verificou leases cedo demais, antes da destruição dos captures da tarefa. O controle dedicado usa uma barreira no owner antes dessa verificação. A matriz positiva anterior já havia passado; a publicação usa a nova execução completa com o controle dedicado.

Reprodução: `engine/integration/qemu-static/test_service_mcu_group.py --help` descreve os caminhos explícitos do provedor, descritores e dependências locais. Usar uma saída inexistente. O runner congela hashes/fontes, confere os inputs nativos, compila o Core e roda a matriz. `collect_service_mcu_group.py` verifica a época antes de publicar apenas evidência textual. Fontes/bibliotecas externas continuam locais; esta campanha não resolve o provisionamento/licenças de R02.

## Ganho, custo e sequência

O ganho comprovado é ligar o serviço às MCUs e ao circuito da aplicação, com carga por IPC, recarga conjunta e retirada verificadas. Os ensaios anteriores de drivers isolados passam a ter uma fatia real de Session/McuComponent e pinos elétricos.

O custo atual é manter a API de grupo e o plano fixo, exigir clock racional e usar grants settled de uma instrução. O impacto de desempenho desses grants ainda precisa ser medido. Não há nova medição da regressão de IRQ a 100 kHz nem demonstração de vazão sustentada a 3x. Esse teste curto também não aprova aquisição de gráficos, áudio, FPGA ou CLP acelerados.

R01/R04 continuam abertos para seleção na interface, lifecycle completo/reinício, reset e clock em operação, demais produtores de IRQ/timers/DMA, falhas nativas parciais e soak. O próximo avanço de hardware deve ter perfil e firmware F411 próprios. Xtensa LX6/LX7, AVR e SAM3X, distribuição reconstruível e o aceite global de fatores/Livre continuam no objetivo integral da auditoria.

# Proposta de arquitetura especializada

Proposta H derivada dos achados A02–A06 da [auditoria](AUDITORIA_ARQUITETURAL_LQEMU.md), não implementação aprovada.

```mermaid
flowchart TD
 HOST[LasecSimul: sessão / gráficos / FPGA / CLP] --> API[API MCU estável por capacidades]
 API --> CTX[Contexto MCU: estado e domínio de vida]
 CTX --> MAP[Mapa compilado Flash / SRAM / ROM / MMIO]
 CTX --> TIME[Contrato comum de tempo e próximo evento]
 CTX --> CHIP[Modelo e descritor do chip]
 CHIP --> IP[IP compartilhável + IP específico]
 CTX --> ISA[Backend de ISA selecionável]
 ISA --> AT[ARM: TCG preservado inicialmente]
 ISA --> XT[Xtensa: TCG e perfil próprio]
 ISA --> AV[AVR: escolha após comparação]
 IP --> TIME
 TIME --> SIGNAL[Sinais observáveis / transações / backpressure]
 SIGNAL --> HOST
 API --> DBG[Debug opcional por capacidade]
 REF[QEMU de referência e firmware físico] -. oráculos .-> TEST[Testes diferenciais e benchmarks]
 TEST -. valida .-> CTX
```

## Fronteiras mínimas

API com criar/configurar/carregar, executar orçamento, consultar próximo evento/estado, IRQ/entrada, pausa/resume/reset, acesso debug, cancelar/fechar e consultar capacidades. Todas retornam status explícito. `request_exit` continua sendo operação concorrente especial com garantia de vida do handle; não tornar qualquer método thread-safe por promessa. Bibliotecas da ISA não expõem ObjectClass/CPUState/BQL ao Core.

O contexto possui memória, eventos, leases e estado do chip. Registradores não precisam de reflexão QOM genérica em runtime. Descritores são compilados em tabelas verificadas antes da execução. CPU traduzida acessa RAM estável diretamente quando seguro; MMIO entra em IP com timestamp e horizonte. Registros com efeitos laterais não podem ser tratados como RAM nem como polling repetível sem prova.

Um contrato comum de tempo define unidade, fase racional, ordenação, cancelamento, horizontes e conversão de orçamento. Não exige que um único heap físico sirva todos os domínios; exige equivalência observável entre filas. SysTick, timers, IRQ, DMA, fios e gráficos não podem discordar sobre o instante de um evento. Em idle, saltar só até o mínimo de eventos internos/externos admissíveis; WFI não autoriza saltar sobre entrada de outro MCU.

Firmware loader valida arquitetura, limites, segmentos e permissões antes de publicar a imagem. Suportar código em SRAM e reprogramação de Flash exige invalidar blocos traduzidos. Debug usa capacidades explícitas, inclusive limitações de stepping temporal e watchpoints. EEPROM AVR e Harvard ficam no modelo, não num alias artificial único de RAM.

## Contrato de vida a decidir primeiro

| Alternativa | Vantagem | Bloqueio/prova necessária |
|---|---|---|
| módulo/contextos reiniciáveis no processo Core | menor custo de IPC e bom objetivo final | retirar singleton/estado terminal ou reconstruir contexto; múltiplas instâncias, reset, falha parcial e repetição; custo não medido |
| processo isolado por sessão usando referência | término do processo recupera estado global; isolamento de falhas | transporte/latência e integração ainda precisam cumprir tempo/dados; não equivale ao objetivo final de biblioteca |
| módulo fixado no processo com sessão reutilizável | dispensa unload frequente | precisa ainda de reset/recriação da sessão; o runtime atual não se torna reutilizável apenas evitando FreeLibrary |

Recomenda-se experimentar primeiro duas sessões sequenciais e duas instâncias sob a API, com critérios de produto definidos. Se contexto reiniciável for viável, manter objetivo in-process; se não, quantificar custo de fallback isolado antes de investir em remover todo QOM. A estratégia de distribuição não deve esconder vazamentos reiniciando processos silenciosamente.

## Destino dos componentes

- **Preservar:** ISA, TCG/TB/chaining/invalidação, oráculos, descritores e IPs que passam no corpus.
- **Simplificar:** bootstrap de MCU, recipes, configuração e propriedade de recursos; módulos independentes de Windows/QEMU quando possível.
- **Substituir condicionalmente:** QOM/Machine/qdev do perfil por contexto explícito; fila nativa apenas após migrar produtores e provar equivalência.
- **Isolar:** GDB/debug, tracing pesado, transporte legado, suporte de dispositivo opcional, bibliotecas externas necessárias a capacidades específicas.
- **Candidatos a excluir do perfil:** serviços de VM/PC sem consumidor, preservados no Git; não excluir mecanismos compartilhados pela ISA por associação nominal.
- **Desenvolver:** backend/SoC Xtensa Light, decisão AVR, perfis F411/SAM/ATmega, periféricos ausentes, embalagem e aceite global.

Camadas adicionais precisam justificar custo: preferir tabelas C e interfaces existentes a um novo framework universal de plugins. Versões de ABI e bits de capacidade devem permitir diferenças reais entre famílias sem uma chamada por instrução.

## Avanço implementado em R01

O [serviço público experimental](SERVICO_PUBLICO_CORE_R01.md) materializa módulo fixado com sessões reutilizáveis e um ou dois cores M4 no processo. A API opcional e o host real do Core foram exercitados; o caminho legado permanece disponível. Isso resolve uma fronteira de propriedade e acesso, sem aprovar timers, clocks, Scheduler/circuito ou outras ISAs. O serviço continua único e terminal; não é autorização para reinicializar registries globais.

Posteriormente, o [serviço Xtensa retido](XTENSA_SERVICO_CORE_R06.md) usa a mesma
ABI para um core 0 LX6/LX7, com épocas, sample/join/begin e circuito real.
O Core seleciona o provedor pelo modelo; o serviço mantém o tempo racional
e retira mapas/callbacks entre firmwares. O bootstrap global continua único
e terminal; multicore Xtensa, rollback, unload e placa completa não foram aceitos.

O [avanço de dois núcleos Xtensa](XTENSA_DOIS_CORES_R06.md) implementa dois
slots retidos, RAMBlock compartilhado com vidas de mapas independentes e
coortes no circuito real. Os grafos executam intercalados na thread dona;
fases individuais/rejoin permanecem explícitos. Os IPs de boot/IPC/IRQ/cache
do SoC, rollback e unload/restart nativo mantêm seus gates próprios.

A [verificação temporal de snapshots](RESERVA_CONTINUA_CONTRATO_R10.md)
confirma que save/load ARM exclusivo restaura CPU/controladores no tempo
presente e exclui a memória mapeada. Essa operação não autoriza execução
contínua especulativa: a reserva precisa cobrir relógios, filas, controladores,
memória e seus observadores, preservando entradas tardias e cancelamentos.
O contrato proposto mantém essa extensão separada da semântica atual de load;
os 12 processos publicados demonstram a limitação, não rollback implementado.

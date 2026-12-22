# R01: contrato de sessões e experimento inicial

O alvo permanece um backend especializado integrado ao Core, com múltiplos MCUs e tempo virtual coerente. Isolamento em processos é comparador e possível fallback explícito, não uma redefinição do objetivo. Este documento distingue o contrato desejado da limitação demonstrada pelo provedor existente. Não altera ABI nem libera unload.

## Estados e responsabilidades desejados

| Estado/operação | Regra |
|---|---|
| create → created | copiar/validar descritor e capacidades; não executar firmware; erro preserva saída e não publica handle parcial |
| start → ready | inicializar a instância sem executar guest não autorizado; recusa de start mantém handle fechável; não contaminar outra instância |
| ready/paused | owner pode mapear/configurar memória, carregar/resetar/inspecionar e preparar entradas conforme capacidade; ausência de run não congela eventos do circuito por suposição |
| run → ready | owner único por instância, orçamento/horizonte explícitos, retorno por motivo; callbacks MMIO não podem reentrar em run/reset/close |
| request_exit | único pedido concorrente especial, com garantia de vida; recusar novos produtores quando começar o fechamento; não substituir join/barreira de destruição |
| closing | bloquear novas operações mutáveis; EAGAIN/EBUSY preserva handle e progresso; repetir close no owner até conclusão; timeout é falha, não licença para free forçado |
| closed | handle nulo; close repetido é idempotente; liberar instância não pode selar recursos globais necessários a outras instâncias ou próximas sessões |
| terminal do serviço | distinto de close de uma sessão; somente após todos os consumidores, threads e callbacks terminarem; unload requer prova separada |
| reset | redefinir estado declarado do chip; não recriar implicitamente processo nem tratar reset como fechamento terminal |

Fases acima descrevem o contrato-alvo. O provedor atual já satisfaz apenas partes: APIs de criação/fechamento, owner, retornos e proteção de handles; não sessões reutilizáveis/múltiplas no mesmo runtime. Um futuro backend deve publicar capacidades, plataforma, isolamento, concorrência suportada e limitações temporais. Recusar uma capacidade é diagnóstico, não atendimento ao requisito de múltiplos MCUs.

Memória de dados e estado mutable pertencem à instância. Compartilhar ROM/código imutável é permitido com ownership; compartilhar RAM entre MCUs exige região explícita e ordem de eventos definida. Eventos de IRQ, clock, DMA e fios têm contexto/origem próprios. Em um circuito, todas as instâncias concordam no tempo virtual e respeitam o horizonte de entradas externas; não se pode avançar um MCU além de mensagens ainda não publicadas por outro.

## Evidência nova: dois modos de recusa

Fontes: `engine/tests/cpu_checked_lifecycle_probe.c`, reutilizando o cliente ABI existente, e `run_checked_lifecycle.py`. Biblioteca ARM aceita: SHA256 `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`, sem modificações.

| Experimento | Resultado em GCC e MSVC | Interpretação |
|---|---|---|
| executar cliente completo e fechar; tentar nova sessão no mesmo processo | segunda create retorna -EBUSY, saída preservada | serviço tornou-se terminal; nova sessão ainda não existe |
| primeira CPU ativa; tentar segunda no mesmo processo | create passa, start retorna -EBUSY; segundo handle fecha; primeira executa código e conserva registrador esperado | exclusividade ocorre no start; recusa não corrompeu a primeira neste caso |
| duas sessões sequenciais em processos novos | ambas passam no cliente completo, guest=39, MMIO, SysTick, idle, snapshot e close | reinício por novo processo funciona neste corpus; não é reutilização do serviço |
| duas VMs em processos distintos, ambas esperando barreira após start nativo | ambas anunciam nativeActive=1 antes do sinal; após liberar, cada primeira CPU executa duas instruções, conserva r0=7 e fecha | existência simultânea dos runtimes isolados demonstrada; não apenas sobreposição de lançamentos |

São seis casos por toolchain, 12 observações aceitas no total, incluindo recusas esperadas. Cada build também passou em 46 testes portáteis. A primeira sonda supôs que a recusa sequencial aconteceria em start; o ensaio mostrou que ela já ocorre em create. A sonda foi corrigida para verificar a saída preservada e registrar exatamente essa limitação. O ensaio exploratório anterior fica separado e não recebe aceite.

Proveniência dos fontes: a comparação final encontrou CRLF no CMake do worktree compilado e LF no blob Git. Os outros três fontes comparados são byte a byte idênticos. `execucao/r01-lifecycle/source-validation.json` registra ambas as identidades e a igualdade após normalização de LF; `compiled-source-snapshot.zip` conserva os quatro arquivos exatos usados nos builds, com SHA conferido contra o manifesto anterior. Os logs e manifests originais não foram reescritos para ocultar essa diferença.

O runner usa evento Windows com nome único e aguarda ambos os avisos de prontidão com processos vivos, antes de liberar a barreira. Lê stdout continuamente, aplica prazos, finaliza processos restantes em falha e não chama FreeLibrary. Logs/inputs/executáveis são vinculados por SHA em `execucao/r01-lifecycle/`. Tempos de execução do harness são diagnósticos de startup e teste curto; não medem throughput de firmware, RSS, custo de IPC ou latência do circuito.

## Decisão e próximos gates

1. Não zerar runtime_claimed/core_runtime_used ou reabrir registries isoladamente. A recusa resulta de domínio global e fechamento terminal, não apenas de uma flag.
2. Manter contexto in-process reutilizável como alvo e levantar o menor fecho de bootstrap/clock/memória/CPU que precisa pertencer à instância. Não ampliar automaticamente a destruição de todos os tipos QOM.
3. Para comparar processo isolado como fallback, implementar um protocolo experimental com horizonte, entradas/saídas timestampadas, cancelamento e backpressure; medir a mesma carga contra referência. As sondas atuais não constituem esse transporte.
4. Escolher a rota de produto após comparar esse transporte com o custo/prova do contexto reutilizável, preservando CPU API, modelos e corpus. Não promover duas implementações permanentes sem critério de convergência.
5. Para fechar R01: duas sessões reais no serviço suportado, duas instâncias/circuito, falhas por fase, isolamento/causalidade, cancelamento e close retomável. Para R10: ampliar a 1000 ciclos/soak/RSS e todos os chips do escopo. R01 permanece parcial.

## Experimento posterior: contextos no mesmo serviço

O [fixture privado de dois contextos](EXPERIMENTO_DOIS_CONTEXTOS_R01.md) criou duas instâncias ARMv7M no mesmo bootstrap e executou Thumb/TCG com mapas, registradores, RAM e callbacks MMIO distintos. Houve recusa de thread estrangeira com saídas preservadas e três controles negativos. O close do contexto 0 retornou `-ENOTSUP`, deixando-o `CLOSING`; o contexto 1 ainda executou outra instrução. O worker terminou por `_exit`, com o serviço retido: isso não é prova de liberação ou reutilização.

A API checked normal dessa DLL privada também foi exercitada em 12 observações GCC/MSVC e conservou as recusas descritas acima. Portanto a prova nova vale para a fronteira interna experimental, não para uma capacidade multi-instância publicada. A DLL de referência aceita permanece inalterada; R01 ainda precisa do lifecycle e da integração suportados.

## Avanço posterior: owner-close e grupo terminal

No [protocolo de encerramento do grupo](ENCERRAMENTO_GRUPO_R01.md), o contexto 0 alcançou `OWNER_CLOSED`, com seus mapas/AS reclamados e backing marcado como inacessível, enquanto o contexto 1 ainda executou. Os objetos CPU/core só foram liberados depois da saída permanente do RR owner. O grupo então terminou I/O/RCU/TCG e liberou os quatro buffers. Passaram 22 workers positivos, cinco controles negativos e 12 observações da API normal; as repetições foram em processos novos.

A liberação do grupo passou; sessões sequenciais reutilizando o mesmo serviço e destruição individual completa com owner vivo continuam sem implementação. A política ensaiada é privada, fixa em dois cores M4 homogêneos e sem outros produtores. Não muda os requisitos de exclusão, causalidade, capacidades, falhas ou testes prolongados. A interpretação numérica do log antigo de close foi corrigida no documento: `-95` era literal; a prova anterior sustentava a comparação simbólica com `ENOTSUP`.

## Fronteira interna implementada depois desses experimentos

[Sessões reutilizáveis](SESSOES_REUTILIZAVEIS_R01.md) acrescentam a distinção concreta entre sessão e serviço. O handle fechado permanece como tombstone enquanto ainda pode haver usuários tardios; só `release`, após exclusão de todos os usuários, libera seu armazenamento. O gate desse handle não é reutilizado junto com o runner físico. O componente retira os mapas e confirma sua reclamabilidade antes de tornar a CPU dormente/reabrível. Os buffers e opaque antigos podem então ser devolvidos conforme esse contrato de sessão, sem esperar o shutdown terminal do grupo.

O componente foi exercitado com 64 sessões sucessivas no mesmo serviço e peer ativo, incluindo um pedido retido após admissão e referência externa de memória. Uma preflight recusada por hold ativo mantém a sessão utilizável; uma drenagem já iniciada permanece irreversível e retomável. Isso atualiza o estado da implementação interna, mas não altera as capacidades da API checked normal nem substitui o aceite do Core/circuito, clocks, falhas e corpus. O serviço nativo não é recriado depois de seu shutdown terminal.

## Capacidade pública experimental implementada

A implementação posterior em [SERVICO_PUBLICO_CORE_R01.md](SERVICO_PUBLICO_CORE_R01.md) publica o serviço opcional e o integra ao host de baixo nível do Core. Um ou dois cores M4 compartilham bootstrap, mas conservam bindings de sessão próprios. A API normal permanece exclusiva. A nova tabela anuncia somente operações básicas/debug/IRQ; não anuncia timer/idle/clock/snapshot. A recusa explícita por fronteira exige escalonar peers. A integração temporal ao Scheduler, falhas nativas parciais e soak continuam pendentes; este avanço não fecha R01 nem reinicia um serviço terminal.

Uma [extensão temporal de leitura](TEMPO_SERVICO_R01.md) acrescenta relógio próprio/global, bias, ciclos e geração do slot em uma transação coerente. Fechar/reabrir binding não zera relógio nativo; core dormente pode ter relógio próprio anterior à fronteira global. O contrato exige considerar a origem e a reinserção, em vez de converter somente o contador reiniciado em timestamp absoluto do circuito. A extensão é opcional, recusa modo legado e não concede alteração de clock nem despacho de timers.

As [coortes no Scheduler](SCHEDULER_SERVICO_R01.md) usam essa leitura para fixar uma origem comum, guardando a fase e o avanço próprio de cada core. A época exige todos os slots sem binding e os drivers iniciando no mesmo instante aceito do Core; uma nova época só pode ser amostrada após o fechamento da anterior. Traces entre dois firmwares, cancelamento, exceções e três coortes foram exercitados nos fatores configurados. Isso não concede entrada tardia/hot-plug, não suporta ainda idle nativo e não fecha o aceite do circuito/IRQ/timers/clock/DMA ou falhas parciais.

O avanço posterior de [idle/sincronização](IDLE_SERVICO_R01.md) acrescenta operações explícitas antes de época/grant: alinhar clocks dormentes ao maior instante já concluído e reinserir um core antes de recalcular seu orçamento. A leitura temporal não mudou para uma operação mutante. Bindings em drenagem ficam fora da timeline nativa, evitando prender o peer depois de cancelamento; o reset da próxima sessão os reativa. Idle racional/SysTick/NVIC foram exercitados, com contadores e horizonte verificados, sem conceder hot-plug, mudança de frequência, fidelidade física ou aprovação integral de R01/R04.

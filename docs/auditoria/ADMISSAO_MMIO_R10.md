# Admissão de MMIO por instância e acesso pelo Core — R10

A [prova isolada anterior](RENDEZVOUS_MMIO_R10.md) ganhou uma capacidade opcional experimental vinculada à instância da CPU e acessível pelos wrappers C++ do Core. Está **desligada por padrão**. O Scheduler continua com grants de um ciclo no circuito contínuo. Não há aceleração de circuito demonstrada nesta etapa.

## Contrato e compatibilidade

`cpu_io_admission.h` define uma tabela ABI 1 separada: consulta/configuração com geração e revisão, fronteira inclusiva em ciclos de instrução zero-based, relatório de recusa e contador saturado. Cada instância possui seu estado; TLS mantém somente um ponteiro emprestado durante a execução. Reset válido e reabertura de binding recebem nova geração e desativam a admissão. O fechamento limpa o estado, incluindo MMIO pendente.

O guarda fica depois da validação do acesso e antes da contabilização/callback. Um acesso além da fronteira restaura a instrução não executada pelo mecanismo nativo e retorna EXIT; o relatório distingue a recusa. IRQ e pedido de saída continuam disponíveis. Mapeamento, escrita de registradores/debug/código, breakpoint/watchpoint, clock e snapshot exigem desativação prévia. Serviços conservam sua recusa preexistente de snapshots. Mutações diretas em buffers mapeados continuam responsabilidade do chamador.

`CheckedCpuSession` e `CheckedCpuService` carregam a capacidade opcional e validam a tabela antes de criar uma CPU. Provedor sem o símbolo continua funcionando; os métodos novos retornam ENOTSUP e preservam a saída. Isso não constitui uma fronteira de segurança contra DLLs.

A composição opt-in fixa os **203 nomes e ordinais anteriores**, acrescentando o lookup no ordinal 204. O lookup não tem dllexport automático: ligar o mesmo código com a definição anterior conserva exatamente os 203 exports e torna a capacidade indisponível. A tentativa intermediária que deslocava 198 ordinais foi recusada e corrigida.

A DLL aceita tem SHA-256 `e8ce2983111a061b912a36a24ab60ba9064fcea1d03dbf05f2c60660b1d7f71b`. Foram recompiladas três unidades e reutilizados 719 objetos nativos fixados por hash. O Core recompilou Session/Service e a primeira unidade de teste, reutilizando 87 objetos do aplicativo e a biblioteca aceita; o teste final recompilou somente sua unidade. Não houve rebuild nativo completo, alteração do provedor instalado ou incorporação no pacote relocável fechado de cinco fontes. Essa integração e a closure do builder normal permanecem pendentes em R02.

## Evidência aceita

| Campanha | Resultado e alcance |
|---|---|
| API C | 96 processos: 32 referência antiga, 32 nova desligada, 32 ligada; oito padrões Thumb, 16/12 MHz e exclusivo/serviço de uma CPU |
| Ciclo de vida da API | 64 processos com a DLL nova: geração/revisão, argumentos inválidos, saída preservada, getter fora do owner/em callback, reset pendente e reabertura |
| Wrappers C++ | 11 processos normais/fallback/duas instâncias/fechamento pendente e 12 recusas de seis tabelas ABI malformadas antes de criar CPU |
| Corpus anterior | 147 processos: 20 clientes, 12 Scheduler, 48 Arduino e 67 HAL; capacidade desligada, traces anteriores preservados |
| Aplicativo principal/editor | Sete fatores/troca, 28 épocas HAL/GPIO, 14 históricos HAL digitais/analógicos iguais com 601 linhas cada; controle negativo GPIO no lugar de HAL recusado |
| IRQ100k | 56 janelas, 14 pares por backend, mesmo benchmark/firmware/descritor, sem compilação concorrente ou profiling; 10.000 IRQs por janela |

Na API C foram comparados eventos, registradores, posição/fase racional, subsequência de estados e RAM final de 4.096 bytes. Esses programas usam periférico de teste e não certificam a fidelidade física dos IPs. Duas instâncias C++ demonstram isolamento da configuração, não lookahead multicore ou clocks independentes. As recusas de ABI não substituem controles negativos semânticos do protótipo anterior; ampliar a matriz ligada com falhas de restauração, timers, DMA, debug e atomics permanece necessário.

O aplicativo real usou a DLL e o executável novos, com capacidade desligada e superfície VS Code simulada. Preservados os hashes HAL anteriores: digital `625bcde5804e805ec303a589aac5d2ee8a04a0050e50bd7a9feff73be70209ef`, analógico `c39424c366887b34a22926ff5c38582af041755dca5d87c839fbdece44c36f62`. Não houve leitura nova de registradores de clock por IPC nem medição de throughput do editor.

## Custo observado com a capacidade desligada

| Backend | Mediana da razão pareada nova/referência | Pares mais rápidos | Medianas dos blocos referência → nova |
|---|---:|---:|---|
| Exclusivo | 1,001638 (+0,164%) | 7/14 | 0,297602x → 0,293048x; 0,283128x → 0,288761x |
| Serviço | 0,990687 (−0,931%) | 5/14 | 0,295736x → 0,292231x; 0,294015x → 0,291608x |

Razões individuais: 0,9141–1,1624 no exclusivo e 0,8919–1,2549 no serviço. Não se alega ganho nem ausência de regressão: a pequena queda observada no serviço está registrada e deve ser acompanhada na integração. Traces MMIO, RAM e controles negativos também passaram. IRQ100k continua perto de **0,29x**, abaixo de tempo real. Esta etapa não corrige o requisito nem explica causalmente os 1,11x/1,71x históricos.

## Próxima integração e gates abertos

Antes dos lotes no circuito, o Core precisa reservar a fronteira antes de o solver confirmar o tempo e limitar execução/idle por todas as entradas, IRQs, timers e instrumentos. Descobrir MMIO passado depois de avançar o solver não é aceitável. O ciclo nativo zero-based e a borda de conclusão usada no Core diferem por uma instrução (`+1`); `allowed_cycle=0` admite ciclo zero e não representa janela vazia. A partida precisa de um primeiro passo assentado ou de um contrato explícito para janela vazia.

Os fatores 1,00x–3,00x e Livre continuam sendo requisitos globais para CPU/FPGA/CLP/áudio/gráficos, preservando eventos e amostras e informando a taxa obtida. Faltam integração do Scheduler, matriz ligada ampliada, desempenho sustentado/IRQ100k, soak integrado, sete plataformas/fidelidade/periféricos, lifecycle terminal/unload/restart, rebuild independente/CI/fontes/notices/licenças e distribuição. **A meta integral permanece ativa.**

O [manifesto final](execucao/r10-io-admission-final/manifesto.json) e o [pacote textual final](execucao/r10-io-admission-final/evidencia-texto.zip) contêm 382 entradas, fontes próprios, hashes, comandos, relatórios e logs funcionais selecionados. SHA-256 do ZIP final: `45083b4c0ea02ddab1a8cefab8f37648a58900dd64361e3e8e35deb55afeca79`. O pacote inicial permanece preservado; o final normaliza BOM/fim de linha do publicador, sem repetir campanhas ou alterar seus resultados. Nenhum inclui executáveis, objetos, fontes SDK ou logs privados do PC.

Tentativas intermediárias de include, errno/ESTALE e expectativas do teste de snapshot/clock foram corrigidas e conservadas na campanha privada. Somente os resultados finais descritos foram aceitos.

Evolução posterior: a [integração discreta no Scheduler](SCHEDULER_ADMISSAO_MMIO_R10.md) foi validada com a capacidade opcional; a reserva de entradas contínuas permanece pendente.

Evolução posterior: o [preflight do perfil de admissão](PERFIL_ADMISSAO_PREFLIGHT_R02.md) incorpora os fontes novos e a definição de exports. Seu rebuild completo e replay funcional ainda aguardam aceite.

Aceite posterior: a [reconstrução completa do perfil de admissão](PERFIL_ADMISSAO_REBUILD_R02.md) passou em 722 unidades e no replay funcional. Isso fecha o perfil próprio da capacidade, mantendo os gates de SDK independente/CI/licenças e integração contínua abertos.

# Exclusão contínua de CPU e checkpoint — R10

## Contrato comum

`CheckedCpuSession::run()` e `idle()` mantêm uma marca de execução ativa durante toda a chamada nativa, inclusive callbacks MMIO e rotas de saída. O portão de `accessStatus()` recusa com `-EBUSY` qualquer outra operação síncrona da sessão enquanto essa marca estiver ativa. Isso inclui configuração de IRQ, memória, registradores, debug, reset, checkpoint e APIs de passo. `close()` e as operações de checkpoint também têm recusa explícita.

`requestExit()` permanece o único canal assíncrono permitido para solicitar a saída do guest. O estado de execução é limpo por RAII mesmo se o provider retornar erro ou uma exceção atravessar a chamada. A regra fica no wrapper compartilhado do Core, portanto vale igualmente para qualquer backend ligado por `CheckedCpuSession`; não depende de código específico ARM.

## Memória gerenciada compartilhada

`CheckedMemoryStorage` aceita vários runtimes apenas quando pertencem ao mesmo thread dono e ao mesmo domínio `AcceptedAccess`. Cada runtime mantém sua invalidação. Liberar um consumidor não invalida os demais; domínios estrangeiros e threads diferentes são recusados. Isso permite reutilizar a mesma RAM entre CPUs relacionadas sem enfraquecer a reserva de acesso.

A cobertura atual comprova a regra de associação e liberação em teste unitário e reproduz 48 casos LX6/LX7 comparando rastros com o baseline. Ainda não comprova compartilhamento entre Schedulers/threads distintos, rollback global ou todos os produtores de memória. A evidência está em [memória compartilhada Xtensa R10](MEMORIA_COMPARTILHADA_XTENSA_R10.md).

## Alcance por plataforma

| Área | Alcance | Estado |
|---|---|---|
| Sessões de CPU no Core | ARM, Xtensa e futuros backends que usem `CheckedCpuSession` | Exclusão síncrona comum validada no caminho Core |
| RAM gerenciada compartilhada | runtimes no mesmo owner/thread e mesmo domínio aceito | Validada para LX6/LX7; integração mais ampla em aberto |
| Coalescência das oito guardas por frame M-profile | implementação de frame ARM | Ainda experimental; não generalizar para FPGA/CLP |
| FPGA e CLP | controladores que não passam por `CheckedCpuSession` | Precisam de um lease/guard equivalente no respectivo driver antes de aplicar o contrato |

“Global” significa um contrato uniforme nas fronteiras comuns de execução e memória, com mecanismos locais equivalentes nos drivers fora dessa fronteira. Não significa remover guardas de checkpoint de componentes que podem iniciar checkpoint ou rodar sem essa sessão.

## Requisito global do produto

O pedido do usuário amplia o critério de aceite para todo o LasecSimul. A escala de tempo selecionada deve ser aplicada pelo Core comum e preservada pelos adaptadores de cada domínio: MCU/LQEMU (incluindo ESP32), FPGA, CLP/PLC, solver/gráficos, áudio e demais componentes temporizados. Frequências e timestamps configurados continuam definidos em tempo virtual; o fator controla quanto tempo virtual é processado por segundo real. Eventos, IRQs, DMA, áudio e atualização de gráficos precisam manter a ordem e os instantes virtuais correspondentes.

As opções de produto são 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre. Livre significa avançar até o limite sustentável do host, sem prometer um fator fixo. Relatórios precisam distinguir o fator solicitado do fator observado. Um resultado de FPGA, MCU ou fixture isolado não certifica os demais domínios.

Para transformar o contrato de exclusão e ausência de checkpoint em base de otimização global, cada caminho deve provar uma reserva contínua durante o trecho otimizado, sem APIs síncronas concorrentes nem checkpoint interno nesse trecho. A publicação só pode ocorrer depois de equivalência de saída/estado e de testes negativos de interrupção, erro, parada e invalidação. Onde não existir essa prova, mantém-se a guarda correspondente. A otimização ARM de frame continua experimental e não pode ser aplicada por analogia a Xtensa, AVR, FPGA ou CLP.

| Domínio | Fronteira a integrar | Evidência para promoção global |
|---|---|---|
| MCU/LQEMU | contrato comum de sessão, deadline e recibo de estado | IRQ100k, fatores sustentados, estado/MMIO/DMA e negativos de memória/exceção |
| FPGA | avanço GHDL/VPI e sincronização com o Core | formas de onda/timestamps equivalentes, parada/reentrada, 1x/3x/Livre sustentados |
| CLP/PLC | ciclo de scan, I/O e agenda do Core | ordem de scan/I/O, timestamps, parada e fatores sustentados |
| Solver, gráficos e áudio | produção/consumo temporal e renderização | mesmos eventos virtuais, sem descarte de amostras/bordas, perfis sustentados |

O ganho comum só é declarado quando a mesma campanha mede os caminhos integrados e mostra o tempo virtual concluído por tempo real, junto com os controles funcionais. Otimizações locais podem ser incorporadas antes disso, mas permanecem identificadas por domínio e não contam como cobertura global.

## Evidência de reentrada

O teste `checked_cpu_scheduler_test` executou um callback MMIO e tentou iniciar checkpoint, configurar IRQ e fechar a sessão durante o `run`. As três chamadas retornaram `-EBUSY`; a execução prosseguiu e completou o trace esperado. O teste `checked_memory_storage_test` passou com compartilhamento no mesmo domínio, liberação de um peer e recusas para domínio/thread externos.

A proteção garante exclusão pela API gerenciada. Ela não prova que código interno arbitrário de um provider nunca cria checkpoint; o contrato de implementação do provider permanece necessário.

## Relação com desempenho

A exclusão comum torna verificável uma condição necessária para agrupar consultas que se repetem dentro de um frame. Ela não é, isoladamente, a promoção do fast path ARM. A variante privada ainda precisa de negativos de MPU, execução de código na região da pilha, faults intermediárias e estados lazy/FPU; até esses casos e a integração no produto passarem, as oito guardas nativas permanecem no caminho público.

O ganho do fixture de frame é aproximadamente +1,5% pareado sobre a variante imediatamente anterior, e seu fator de ~1,97x não é resultado de IRQ a 100 kHz. A meta global de 3x, preservação de eventos e fidelidade temporal segue aberta.

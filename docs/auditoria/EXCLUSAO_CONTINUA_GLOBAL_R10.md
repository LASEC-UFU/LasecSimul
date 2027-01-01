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

## Evidência de reentrada

O teste `checked_cpu_scheduler_test` executou um callback MMIO e tentou iniciar checkpoint, configurar IRQ e fechar a sessão durante o `run`. As três chamadas retornaram `-EBUSY`; a execução prosseguiu e completou o trace esperado. O teste `checked_memory_storage_test` passou com compartilhamento no mesmo domínio, liberação de um peer e recusas para domínio/thread externos.

A proteção garante exclusão pela API gerenciada. Ela não prova que código interno arbitrário de um provider nunca cria checkpoint; o contrato de implementação do provider permanece necessário.

## Relação com desempenho

A exclusão comum torna verificável uma condição necessária para agrupar consultas que se repetem dentro de um frame. Ela não é, isoladamente, a promoção do fast path ARM. A variante privada ainda precisa de negativos de MPU, execução de código na região da pilha, faults intermediárias e estados lazy/FPU; até esses casos e a integração no produto passarem, as oito guardas nativas permanecem no caminho público.

O ganho do fixture de frame é aproximadamente +1,5% pareado sobre a variante imediatamente anterior, e seu fator de ~1,97x não é resultado de IRQ a 100 kHz. A meta global de 3x, preservação de eventos e fidelidade temporal segue aberta.

# Domínio declarado de entradas para sondagens privadas

Esta etapa de R01/R10 acrescenta ao Scheduler um registro revogável de
produtores de entrada. Ele permite consultar até quando uma sondagem privada
pode considerar estáveis as entradas declaradas, sem avançar o tempo do Core.
Não habilita lotes maiores no caminho de produção nem aceita estado de CPU
em um instante futuro. A meta da auditoria permanece aberta.

## Contrato implementado

`core/src/simulation/InputDomain.hpp` fornece registros móveis, com identidade
monotônica e duração independente do Scheduler. O produtor deve invalidar sua
promessa **antes** de modificar o modelo e publicar uma nova promessa somente
depois de obter um estado aceito. Publicação altera apenas metadados próprios;
não toma o mutex do Scheduler nem chama o provedor nativo. Isso permite usá-la
em callbacks de aceitação que já executam sob o mutex do Core. As alterações
reais continuam sujeitas à serialização do Core e à propriedade dos modelos.

A consulta `Scheduler::speculationInputWindow` exige o token do proprietário,
ticket de cancelamento e reserva de acesso ao estado aceito. Exige cobertura
para CPU e memória emprestada; cada callback ativo acrescenta sua categoria.
Todos os produtores registrados participam, inclusive registros duplicados ou
da categoria adicional. Produtor desconhecido, promessa de outro instante,
prazo vencido, categoria ausente ou revisão esgotada recusa uma janela positiva.
Trocar callbacks revoga a cobertura anterior, mesmo mantendo a mesma categoria.

O prazo é limitado por todas as entradas da fila, inclusive eventos quiet.
Consultas posteriores podem reduzir o horizonte, nunca ampliá-lo. Registro,
remoção, invalidação e republicação cancelam o ticket publicado. O cancelamento
não chama a CPU: a sondagem precisa usar quanta limitados e verificar o ticket.
Reset revoga as promessas; destruição cancela os tickets, e handles sobreviventes
ficam inativos. Se uma janela foi consultada e recusada, o commit também é
recusado. O commit existente continua limitado ao instante já aceito.

O registro é um contrato cooperativo: uma máscara completa não descobre
escritores por ponteiros crus, não certifica callbacks arbitrários e não
substitui o inventário dos produtores reais de uma placa.

## Verificação

A campanha `test_accepted_commit.py --input-domain` recompila Scheduler,
Session/Service e clientes com GCC e MSVC, com no máximo dois compiladores.
Passaram 114 processos funcionais e seis controles negativos. Os testes
anteriores de commit/acesso continuam incluídos: 280 cenários e 4.000 corridas
de ingresso. Os dois clientes de domínio acrescentam 66 cenários e 400 corridas
de invalidação contra commit no instante aceito.

Trinta processos com a DLL ARM v8 cobrem 12, 16 e 168 MHz, com ambos os
compiladores, nos modos fechado, alteração concorrente, desconhecido, promessa
antiga e categoria ausente. Os modos recusados não abrem checkpoint nem
executam a CPU. Os modos fechado e concorrente executam 16 instruções privadas
e obrigatoriamente abortam. Os testes comparam os 128 KiB completos de RAM,
R0–R15, xPSR, ciclos e todos os campos do relógio. Na alteração concorrente,
a escrita aceita ocorre após a restauração e permanece exatamente uma vez.
O instante aceito do Core não avança durante a sondagem.

Os seis mutantes eliminam validação, participação no commit, recusa de tempo
futuro, exigência de categoria, cancelamento ou recusa de promessa antiga.
Cada executável alterado precisa falhar no marcador correspondente.

O Main oficial é recompilado com um compilador e cache de desenvolvimento.
O coletor de fontes agora inclui arquivos novos ainda não rastreados pelo Git,
evitando omitir o novo header do snapshot e da tabela de hashes. Os testes
CTest de acesso/commit usam uma cópia do build para preservar todos os objetos
inventariados pelo recibo do Main. O teste do editor usa Main/IPC reais, DLL v8,
PATH sem SDK e superfície VS Code simulada; compara os históricos completos
nas taxas Livre, 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e troca de taxa.

Os resultados finais ficam em
[`execucao/r10-input-domain/manifesto.json`](execucao/r10-input-domain/manifesto.json)
e no ZIP textual associado. O leitor `verify_input_domain_evidence.py` verifica
o arquivo sem carregar DLL. Os controles desse leitor alteram uma execução
recusada e a contagem de corridas, renovando os hashes, e exigem recusa semântica.
Não são publicados SDK, binários, configurações do usuário ou telemetria do PC.

As tentativas anteriores foram preservadas localmente: v1 revelou retorno
ausente no cliente GCC e índice incorreto de xPSR; v2 chegou aos casos positivos
mas parou ao ler fontes UTF-8 pela página de código padrão na preparação dos
mutantes. A v3 usa índice ARM 25, retorno explícito e leitura UTF-8 e passou.

## Fronteiras reais ainda a integrar

| Caminho existente | Trabalho necessário antes de aceitar tempo futuro |
|---|---|
| `CheckedCpuScheduler` e timers/IRQ nativos | Relacionar o prazo à fase exata da CPU, a interrupções e a limites internos; abortar antes de expor MMIO não aceito. |
| Memória emprestada e `McuComponentChecked` | Cobrir todos os proprietários e observadores; a preparação de execução publica IRQ e drena invalidações de memória. |
| `CheckedStm32GpioAdapter::acceptInputs` | A aceitação pode avançar DMA e modificar RAM, timers, USART e pedidos de IRQ; precisa revogação anterior e prazo demonstrável. |
| `SimulationSession` e solver | Cobrir começo/commit de passo, estabilização, entradas aceitas, comandos e publicação de snapshots, preservando a ordem causal. |
| FPGA, CLP, Python, dispositivos nativos e artefatos | Registrar produtores reais, limites e observadores; o hook genérico sozinho não prova a cobertura dos modelos. |
| Gráficos, áudio e créditos de consumidores | Preservar cada amostra e seu timestamp virtual, com controle de fluxo nas taxas escolhidas e em Livre. |

Somente depois dessa cobertura será possível definir aceitação temporal que
não precise desfazer história irreversível do solver ou de outros componentes.
Esta etapa não faz essa aceitação e não apresenta medição de throughput.
IRQ100k ainda está aproximadamente em 0,30–0,315x na campanha v8 anterior;
isso não satisfaz tempo real nem os fatores sustentados desejados. Continuam
pendentes lotes reais medidos, hardware/fidelidade das sete plataformas,
soak/RSS, interface real e o fechamento de fontes/SDK/notices/CI/distribuição.

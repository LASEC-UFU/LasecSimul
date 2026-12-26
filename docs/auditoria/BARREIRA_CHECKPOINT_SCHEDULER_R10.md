# Barreira de rollback no Scheduler

Esta etapa liga o checkpoint privado de CPU à fronteira de execução do
Scheduler. Um temporizador executado após a aceitação e estabilização do
circuito pode registrar uma restauração obrigatória. Antes de devolver o
controle ao Scheduler, esse estado precisa ser restaurado, tanto na saída
normal quanto na saída por exceção.

Não é uma reserva contínua de produtores e observadores. Nenhum driver do
produto passa a especular automaticamente ou a conceder mais instruções.
Esta etapa não demonstra ganho de throughput nem resolve o IRQ a 100 kHz.

## Contrato

`Scheduler::guardSpeculation(rollback)` retorna um token exclusivo. Somente a
thread que está executando um `makeSettledTimer` pode registrar a barreira.
Callback vazio, registro aninhado e registro por outra thread são recusados.
O token não é reutilizado por `reset()`.

A barreira deve ser registrada **antes** de abrir o checkpoint nativo; seu
callback deve saber lidar com uma abertura que ainda não aconteceu ou que
falhou. A CPU e o armazenamento capturados precisam continuar vivos até a
restauração terminar. O código dentro do callback não pode publicar estado
especulativo, executar observadores ou modificar entradas aceitas. Leitores
externos e acessos diretos à RAM compartilhada ainda precisam de um protocolo
próprio de reserva; a barreira não torna esses acessos seguros por si só.

Ao retornar do temporizador, o Scheduler restaura o estado antes de incorporar
novos trabalhos e executar qualquer outro callback. `rollbackSpeculation(token)`
permite antecipar essa operação. `runUntil`, `start`, `stop` na thread dona e
o reset do owner também exigem a restauração antes de seus efeitos.

A restauração roda fora do mutex do Core, para permitir chamadas nativas com
afinidade de thread. Reentrada durante a restauração é recusada. Se ela lançar
uma exceção, a barreira e o token permanecem ativos: a thread dona precisa
concluir a restauração antes de continuar ou destruir os dados capturados.
Uma tentativa síncrona de execução por outra thread é recusada enquanto
esse estado pertence à dona. Esta API experimental não altera o contrato
geral de acesso concorrente ao grafo do Core.

## Verificação reproduzível

O driver `engine/integration/qemu-static/test_scheduler_checkpoint.py` recebe
os relatórios privados já aceitos do SDK e da capacidade nativa de checkpoint,
a instalação do Visual Studio e um diretório de saída inexistente:

```text
python -B engine/integration/qemu-static/test_scheduler_checkpoint.py \
  --native <relatorio-sdk> --checkpoint <relatorio-checkpoint-core> \
  --vs <Visual-Studio-BuildTools> --output <nova-campanha>
```

Ele recompila Session, Service, Scheduler e o novo cliente com GCC e MSVC,
sequencialmente, capturando os includes. A DLL nativa é reutilizada por hash.
Os executáveis são novos e usam o layout atual de `Scheduler`; não se liga
um objeto novo a um grafo antigo do Core com offsets de classe incompatíveis.
Isso não equivale a um rebuild ou ensaio completo da aplicação.

O cliente usa `CheckedCpuSession` e a DLL real, sem hooks de checkpoint por
variáveis de ambiente. Compara 128 KiB de RAM, os 16 registradores e o relógio
próprio antes e depois do descarte. Depois executa a carga com SysTick até o
mesmo resultado da referência de uma instrução por grant, em 12, 16 e 168 MHz.
Observadores de comandos, passos de tempo, entradas aceitas, estado estável,
artefatos, eventos quiet/hard e tarefas do owner verificam o estado aceito.
O solver também executa com trabalho dirty real e verifica o estado
restaurado. No cenário de falha, duas restaurações consecutivas lançam
exceção; a segunda ocorre na entrada de `runUntil`, antes dos observadores.
A terceira restauração permite continuar. A contagem dos observadores não
avança durante a tentativa que ainda falha.

Os cenários incluem retorno, restauração explícita, exceção, restauração que
falha e é repetida, reentrada, parada, reset e worker. Dois mutantes retiram,
separadamente, a restauração na saída normal e na excepcional. O driver também
executa as regressões anteriores da capacidade Core e a retenção do owner.

## Resultado aceito

Campanha privada `campaign-v6`, na raiz indicada por
`%TEMP%/lqemu-scheduler-checkpoint-current.txt`: **76 processos**.

- 54 casos: nove cenários × três frequências × GCC/MSVC. RAM completa e
  estado final iguais por frequência, com 714 ciclos e cinco atendimentos
  do SysTick. No reset, uma segunda barreira recebe token maior que o antigo.
- 18 regressões da capacidade de checkpoint Core, usando os clientes
  anteriores preservados por hash e o mesmo provedor.
- Dois testes de retenção do owner recompilados com o Scheduler atual.
- Dois controles negativos: retirar o rollback normal ou excepcional causa
  falha na comparação da RAM. Esses processos são esperados como falhas,
  estão incluídos nos 76 e não são casos positivos adicionais.

GCC e MSVC recompilaram os quatro fontes do cliente atual. Um compilador
por vez; nenhum rebuild nativo. Includes, objetos, executáveis, DLL e
relatórios anteriores foram conferidos por hash. As campanhas v1–v4
pararam na preparação: parsing de dependências Windows, avisos de
diagnósticos antigos e callbacks obrigatórios ausentes no novo fixture.
v5 passou; v6 acrescentou a verificação do solver e da falha persistente.

O [manifesto público](execucao/r10-scheduler-checkpoint-fence/manifesto.json)
acompanha um ZIP com **89 entradas textuais**: fontes próprios, relatório
com hashes e logs funcionais. SHA-256 do ZIP:

```text
f56d466e5bb3450c38953e73a3af4d9ee0cb1d07188aecc88ea131a55650cc58
```

Não contém binários, corpos do SDK, stdout de compiladores ou telemetria do
PC. O logger do computador foi preservado. A publicação não instala nem
promove o provedor experimental.

## Limites e próxima integração

O callback estável de `SimulationSession` também executa PLC, Python, HART,
sinais e telemetria. Não pode ser omitido nem tratado como observador sem
efeitos. A barreira oferece um limite para descartar trabalho privado antes
dessas chamadas; ainda falta reservar seus produtores, definir aceitação
atômica e demonstrar lotes maiores preservando a ordem dos eventos.

Continuam abertos o protocolo contínuo completo, coortes, DMA e entradas
tardias, desempenho IRQ100k, sete plataformas e fidelidade de hardware,
lifecycle nativo, pacing e soak globais de MCU/FPGA/CLP/áudio/gráficos, e
SDK/fontes/notices/CI/distribuição. As velocidades 1,00× a 3,00× e Livre
precisam preservar timestamps virtuais, ordenação e duração simulada em todos
esses consumidores. A meta integral da auditoria permanece ativa.

# Tratamento de falha pré-evento — R10

## Causa e mudança

O controle sem replay do [runtime gerenciado](RUNTIME_GERENCIADO_VIVO_R10.md)
identificava 0 ciclos recuperados contra 1 esperado e impedia a entrada, mas
terminava com 0xC0000409. A exceção da preparação saía do callback e alcançava
a thread do Scheduler sem um tratador do participante. Não era evidência de
falha de RAM ou aquecimento do PC.

setBeforeEventCallback recebe agora um segundo callback opcional, destinado
somente à falha da preparação. O Scheduler pausa primeiro, entrega a exceção
original fora do mutex do Core e não chama a ação daquele evento. O participante
é responsável por encerrar o contexto nativo no worker dono. O evento retirado
não é repetido e o Scheduler não inventa recuperação de estado.

Sem tratador, a exceção continua propagando como antes. Falhas da ação do evento
não são interceptadas por esse novo callback. Um tratador não pode lançar nem
retomar a execução. A fila restante fica preservada, parada pela pausa; retomar
exige que o chamador tenha resolvido o estado de erro. Não há limpeza automática
de tokens desconhecidos, nem garantia de recuperação de qualquer falha nativa.

O piloto privado registra um tratador que marca o driver como falho, cancela
a previsão e usa o encerramento existente do runtime. Uma falha desse próprio
encerramento é identificada por managedFailureCleanup=failed, mantendo a pausa.
Não se transforma uma recuperação recusada em autorização para a entrada.

## Verificação

Os testes GCC exercitam seis cenários e um controle negativo: FIFO e mutex
liberado, evento de componente, propagação padrão, revogação OtherInput, entrega
da exceção com pausa e worker real que continua aceitando tarefa de limpeza.
O caso de falha preserva o evento futuro da fila e encerra o worker por stop.

O Main atual foi reconstruído e os **sete CTests MSVC passaram**. A primeira
execução revelou que comparar a identidade de exception_ptr não é portável:
o MSVC pode copiar a exceção relançada. O teste passou a exigir tipo/mensagem
preservados. A falha e seu fonte original ficam arquivados. O cache de testes
é copiado, reconfigurado e conferido por hash; a repetição recompilou somente
o fixture alterado, sem modificar o grafo validado do Main.

Na composição nativa atual passaram quatro processos funcionais de comparação
com referência gerenciada e dois de entrada tardia, com RAM completa, 17
registradores, contador/clock racional e MMIO/timestamps equivalentes. O controle
sem replay registrou 0 ciclos contra 1 esperado, não executou a ação, entregou
a mensagem original ao runtime e terminou com **código 1**, após liberar contexto
TCG, cache executável e recursos/threads RCU. Não apareceu falha da limpeza.

As **28 janelas** sem diagnóstico e sem compilação concorrente mediram IRQ100k:

| Backend | Mediana do fator | Razão pareada candidato/referência |
|---|---:|---:|
| Exclusivo, composição privada | 0,328767x | 1,114212 |
| Serviço, executor vivo desligado | 0,302313x | 0,992931 |

É uma nova referência da composição atual. Não se atribui à correção de falha
um ganho de velocidade sobre os 0,326980x anteriores; não houve ablação que
isole esse efeito. A melhora de 11,42% é sobre o stepping gerenciado da mesma
campanha. 3x continua aproximadamente 9,13 vezes distante.

## Evidência e reprodução

[Manifesto](execucao/r10-event-failure-v1/manifesto.json) e
[arquivo textual](execucao/r10-event-failure-v1/evidencias.zip): **168 entradas**,
SHA-256 `a532852f3e73d6ce3f1ec346930e72e649218dab0e162a38828549194728aa4d`.
Incluem tentativas anteriores, fontes próprios, comandos/logs, estados e
recibos. Não contêm DLL/OBJ, SDK completo ou telemetria/logPC.csv; continuam
dependendo dos inputs externos identificados por hash. Não são pacote limpo.

Não se recompilou o provedor nativo anterior. Os dois headers de memória
compartilhada ainda pendentes são inputs identificados, sem inclusão no commit.
O Main usa cache de desenvolvimento; não foi declarado build limpo.

```powershell
python -B engine/integration/qemu-static/test_scheduler_before_event.py --output <gcc-v2>
python -B engine/integration/qemu-static/build_avr_clock_editor.py --reference <configure-reference> --cache-root <prior-main-core> --output <workspace/main-v2>
python -B engine/integration/qemu-static/test_scheduler_commit_main.py --core <workspace/main-v2/report.json> --cache-root <prior-test-core> --output <workspace/ctest-v3> --borrowed-access --command-input --peripheral-input --before-event
python -B engine/integration/qemu-static/build_irq_managed_failure.py --core <workspace/main-v2/report.json> --output <workspace/candidate-v2>
python -B engine/integration/qemu-static/build_irq_managed_failure.py --baseline --core <workspace/main-v2/report.json> --output <workspace/baseline-v2>
python -B engine/integration/qemu-static/test_irq_live_experiment.py --build <workspace/candidate-v2/report.json> --baseline <workspace/baseline-v2/report.json> --reference <fixture-report> --provider <ingress-fast.dll> --output <workspace/campaign-v1> --pairs 7
python -B engine/integration/qemu-static/build_managed_live_control.py --build <workspace/candidate-v2/report.json> --output <workspace/control-v1>
python -B engine/integration/qemu-static/test_managed_failure.py --build <workspace/candidate-v2/report.json> --campaign <workspace/campaign-v1/report.json> --native <ingress-report> --control <workspace/control-v1/report.json> --output <workspace/late-v1>
python -B engine/integration/qemu-static/publish_event_failure.py --experiment <workspace> --main <workspace/main-v2/report.json> --native <ingress-report> --output <evidence-new-directory>
```

Usar diretórios novos, Python sem -O e no máximo dois compiladores ao todo.
CTests aceitam cache opcional; não reutilizar um diretório de saída existente.

## Escopo ainda aberto

Essa opção não captura todas as exceções de todos os callbacks do Scheduler.
O registro no runtime permanece um experimento fechado, de um MCU. Solver,
produtores assíncronos, comandos/debug fora da fila, reset, coortes, tratamento
de falhas nativas posteriores ao rollback e promoção geral continuam pendentes.
Não é uma lease e não aumenta o tempo virtual admissível.

A meta de velocidade continua sendo 3 segundos virtuais por segundo real a 3x,
frequências configuradas preservadas, com modos 1/1,5/2/2,5/3/livre para MCU,
FPGA, CLP, áudio e gráficos. A auditoria integral permanece ativa.

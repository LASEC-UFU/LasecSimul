# R63 — ingress de eventos durante leases

## Alteracao

As quatro APIs genericas de agendamento agora registram o ingresso antes de
publicar o evento e revogam/aguardam leases ativos quando chamadas por uma
thread externa. Um evento emitido pelo proprio dono do lease e aceito apenas
quando seu timestamp fica dentro do horizonte reservado. Escritas staged do
LQEMU passam o lease explicitamente e usam `scheduleAtInWindow`, evitando uma
consulta bloqueante ao InputDomain para cada escrita.

Isso fecha o caso em que um callback externo podia inserir evento sem cancelar
uma janela de execucao continua. A mudanca e no Scheduler compartilhado e
protege os consumidores que usam essas APIs; ela nao prova cobertura de
produtores que alterem estado fora do Scheduler/InputDomain.

## Verificacao

- `scheduler_input_domain`: 1/1 passou. O teste cobre ingresso externo que
  cancela e aguarda o lease, agendamento pelo dono dentro do lease e rejeicao
  de timestamp alem do horizonte.
- Benchmark IRQ100k: 21 pares alternados, 50.000 IRQ por amostra, profiling
  desligado, mesmos DLL, descriptor, firmware e parametros da campanha R62.
- Mediana base: 0.49728x; candidata: 0.49532x.
- Razao candidata/base pareada: 0.998315 (-0.169%). IC bootstrap 95%:
  [0.984206, 1.002746]. Resultado sem ganho de throughput demonstrado; o fast
  path remove o custo extra observado no caminho generico, mas o intervalo
  ainda inclui variacao de ate aproximadamente 1.6% para baixo.

Dados brutos e campanha reproduzivel estao em `campaign.py`, `results.json` e
`pair-*-*.log`. O benchmark executavel e objetos de build nao fazem parte do
registro versionado.

## Limites e proximo gate

Este resultado nao aproxima o IRQ100k de 1.00x, muito menos de 3.00x. A
execucao global sem checkpoint, a matriz de estabilidade por plataforma e a
equivalencia temporal entre MCU, ESP32, FPGA, PLC/CLP, audio e graficos seguem
abertas. A R63 resolve apenas a consistencia do ingresso de eventos com leases
e mede o impacto deste caminho.

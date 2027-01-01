# Recibo acumulado de ciclos na sessão checked

## Mudança

O caminho exclusivo de `CheckedCpuSession` recebia o delta de ciclos no
resultado de `run()`/`idle()` e, imediatamente depois, despachava outra operação
ao provedor para ler o contador absoluto e comparar os dois valores. No ARM,
esse segundo acesso atravessa o runtime proprietário e pode aguardar o worker.

A sessão agora acumula os deltas exatos de `run()`, `idle()` e conclusão de
instrução planejada. A primeira consulta absoluta sem recibo ainda chama o
provedor e inicializa a contagem. As seguintes usam o valor acumulado. Reset,
load, alterações de checkpoint/prefixo, erro nativo e overflow invalidam o
recibo, forçando uma leitura real na próxima consulta. O Scheduler continua
fazendo sua comparação de contador a cada conclusão.

O serviço multi-core não usa esse cache. Um peer pode mover relógios/contadores
nativos compartilhados; esse caminho continua consultando a amostra coerente
do serviço. Assim, a otimização é comum ao caminho exclusivo das ISAs que usam
`CheckedCpuSession`, mas não muda o contrato de coorte.

## Verificação atual

- O alvo MSVC `checked_mcu_session_test` foi reconstruído com o `lqemu_checked_host.lib` atualizado.
- A sessão ARM passou com 16 MHz, origem zero e timestamps de escrita/leitura/eco iguais ao fixture.
- A sessão ARM passou com clock racional de 12 MHz e origem não nula (`123456789 ns`), preservando os timestamps calculados.
- O controle de escrita MMIO de largura inválida continuou recusado e encerrou a sessão sem retenção de leases.
- O teste atual de dois cores do serviço falhou na asserção de liberação de lease após uma abertura parcial recusada (`CheckedMcuGroupTest.cpp:91`). Esse caminho não usa o cache. A causa ainda não foi atribuída e o gate de serviço não é declarado verde nesta execução.

Logs reproduzíveis do build e dos três casos exclusivos estão junto deste documento. A fonte do fixture e o provedor DLL são artefatos temporários anteriores, identificados nos registros de campanha do serviço; por isso, esta prova valida a alteração do host Core, mas não substitui um rebuild limpo da DLL.

## Desempenho e alcance

Por construção, no caminho exclusivo sem operações invalidantes, as consultas nativas absolutas caem de uma por `run()`/`idle()` para uma leitura inicial; cada delta subsequente é incorporado ao recibo local. Isso remove uma travessia síncrona em cada pump. Ainda não há campanha pareada IRQ100k com a nova composição, portanto não há ganho de throughput atribuído nem promoção da otimização para todo o produto.

Próximo gate: reconstruir a composição ARM atual, verificar contagem de consultas e comparar baseline/candidato em pares alternados com trace integral de CPU/RAM/MMIO/IRQ. Depois medir AVR em modo de step e Xtensa em sessão exclusiva; serviço multi-core segue pelo sample coerente. A mesma abordagem só deve ser levada a outros componentes quando existir um recibo exato equivalente e as invalidações forem explícitas.

## Evidência

[`execucao/r10-cycle-receipt-cache/`](execucao/r10-cycle-receipt-cache/) contém `build.log` e os três logs de execução. A campanha não modifica frequência, timestamps nem o pacing global; ela remove trabalho redundante na fronteira da sessão.

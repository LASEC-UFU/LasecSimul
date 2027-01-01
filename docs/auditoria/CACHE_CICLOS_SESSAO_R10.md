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
- O fixture de dois cores primeiro expôs uma verificação assíncrona prematura: o future pode terminar antes que a captura da tarefa libere os leases. O teste agora drena uma owner-task antes da verificação. A liberação passa, mas um novo grupo depois da falha parcial é recusado com `checked service is terminal after execution shutdown`, tanto com a DLL temporária quanto com a DLL ARM atual do workspace. Esse caminho não usa o cache; o gate de lifecycle do serviço continua aberto.

Logs reproduzíveis do build, dos três casos exclusivos e das falhas do serviço estão junto deste documento. A primeira execução do serviço usou entradas temporárias anteriores; a segunda usou a DLL ARM atual do workspace. A prova exclusiva valida a alteração do host Core, mas não substitui um rebuild limpo do runtime nativo.

## Desempenho e alcance

Por construção, no caminho exclusivo sem operações invalidantes, as consultas nativas absolutas caem de uma por `run()`/`idle()` para uma leitura inicial; cada delta subsequente é incorporado ao recibo local. Isso remove uma travessia síncrona em cada pump. A campanha pareada IRQ100k com a composição atual está registrada abaixo. Ela não estabelece ganho causal de throughput; por isso a otimização segue sem promoção global de produto.

Próximo gate: medir por separado o serviço multi-core e outras ISAs, depois generalizar recibos exatos apenas onde as invalidações forem explícitas. A escala de tempo virtual permanece um contrato global: uma única razão temporal coordena MCU, FPGA, CLP e periféricos, sem alterar frequências configuradas nem a ordem ou os instantes virtuais dos eventos.

## Evidência

[`execucao/r10-cycle-receipt-cache/`](execucao/r10-cycle-receipt-cache/) contém o build, os três logs de execução exclusiva e os dois logs de lifecycle do serviço. A mudança não altera frequências, timestamps nem o pacing global; ela remove trabalho redundante na fronteira da sessão.


### Revalidacao com o host Core reconstruido

Em 2027-01-01, o build MSVC recompilou o Core checked atual e os dois fixtures. As duas sessoes ARM (16 MHz e 12 MHz fracionario com origem nao nula) e o controle de largura invalida passaram novamente. O fixture multicore, agora executado com o host recem-reconstruido e a DLL ARM atual disponivel no workspace, liberou os leases apos a drenagem e confirmou a recusa terminal da tentativa seguinte. A DLL nativa nao foi reconstruida; os logs e hashes desta rodada estao no manifesto atualizado. A campanha pareada e suas limitações estão registradas abaixo.


## Campanha IRQ100k pareada

A campanha em Release utilizou um baseline reconstruido com o `CheckedCpuSession.cpp` do commit anterior ao recibo e o mesmo restante grafo. Os arquivos baseline e candidato usaram a mesma ordem de objetos. O provider ARM, descriptor F405 com clock/Timer2, firmware, CPU 4, 100 ms de aquecimento e janela de 500 ms virtual foram iguais. Foram 28 pares alternados, sem profiling; cada execucao confirmou 50.000 IRQs, afinidade restaurada e shutdown concluido.

Baseline: mediana 0,289085x. Candidato: 0,290486x. Razao pareada mediana: 1,006929x; 17 dos 28 pares favoreceram o candidato. O bootstrap de 95% para a mediana da razao ficou em 0,991648x a 1,036854x, incluindo ausencia de efeito. Assim, a mudanca remove uma consulta nativa por pump no caminho exclusivo, mas esta campanha nao estabelece ganho causal de throughput. A RAM completa de 128 KiB coincidiu nos limites de aquecimento e fim. O resultado nao vale automaticamente para o servico multicore ou outras ISAs.

[`execucao/r10-cycle-receipt-cache/irq100k-cycle-receipt-layout-matched.json`](execucao/r10-cycle-receipt-cache/irq100k-cycle-receipt-layout-matched.json) guarda 28 pares, hashes e resumo; os logs por execucao estao ao lado. A primeira tentativa de baseline com ordem de objetos distinta foi excluida desta conclusao.

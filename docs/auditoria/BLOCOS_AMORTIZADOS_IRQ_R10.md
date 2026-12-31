# Redução dos blocos curtos de IRQ — R10

## Resultado pedido

No piloto privado, os blocos aceitos caíram de **40.000 para 19.999** nos mesmos
200 ms virtuais, incluindo aquecimento: aproximadamente **50% menos blocos**.
As aberturas reais de checkpoint também caíram, de **40.015 para 20.021**.
Não se trata apenas de renomear o contador. Os 20 mil eventos de IRQ dessa janela
mantêm frequência, ordem e efeitos.

A comparação direta, alternando sete pares por backend, mostrou **16,17% de
ganho pareado** sobre a versão com blocos curtos, com mediana **0,342118x** no
exclusivo. O serviço de controle teve razão 1,005169. Essa redução não fecha
3x: ainda faltam aproximadamente 8,8 vezes de throughput nessa carga.

| Campanha | Fator exclusivo | Razão pareada | Referência |
|---|---:|---:|---|
| Blocos curtos habilitados, mínimo 2 | 0,295066x | 0,984662 | stepping gerenciado no mesmo provedor |
| Mínimo 4, custo amortizado | 0,337871x | 1,131388 | stepping gerenciado no mesmo provedor |
| Comparação direta mínimo 4 / mínimo 2 | 0,342118x | 1,161691 | versão com 40 mil blocos |
| Contexto reutilizado / contexto sem cache, mínimo 4 | 0,339328x | 1,017413 | mesma composição sem cache de contexto |

As três primeiras campanhas têm 28 janelas cada; a ablação do contexto tem 12,
totalizando **96 janelas medidas**, sem profiling nem compilação concorrente.
A ablação de contexto é um indício pequeno: o controle de serviço variou 0,96%.
Não atribuir a ela todo o ganho nem multiplicar resultados de campanhas distintas.
Também não usar o antigo 0,328767x como baseline contemporâneo desta composição.

## Como os 40 mil voltaram a cerca de 20 mil

A nova certificação nativa permitiu um bloco que atravessa a entrada da IRQ e
termina antes da escrita no timer. Nesse firmware ele contém somente duas
instruções. Depois do MMIO há outro bloco, de nove unidades. O primeiro bloco
remove passos unitários, mas exige outro checkpoint/commit em cada IRQ.
Ter menos passos unitários, isoladamente, ficou mais caro.

O planejador privado agora exige um mínimo de quatro unidades para conservar
o futuro. Um trecho menor é restaurado e executado pelo caminho unitário; a
recusa é memorizada pelo cache conservador de PC existente, evitando repetir
a descoberta em toda IRQ. O trecho maior continua em bloco. Um horizonte menor
que o mínimo também evita a consulta/abertura inútil. O valor 4 foi ensaiado
para este perfil, não é um limite universal certificado para outros firmwares.

O custo escolhido implica mais chamadas normais: 60.016 contra 20.013 na versão
de 40 mil blocos. Ainda assim, remover checkpoints curtos caros foi mais rápido.
Blocos previstos pelo driver ficaram em 19.999, com 179.991 unidades previstas.
Não se fundiu execução através do efeito do MMIO, não se alterou o firmware e
não se eliminou evento para produzir o ganho.

A certificação da entrada de IRQ permanece disponível no protótipo sem o limiar
e para pesquisa de prefixos maiores. O cache de recusa por PC só escolhe stepping,
não autoriza execução desconhecida. Ele pode perder oportunidades quando outros
inputs mudam o caminho de controle; adaptação por contexto/firmaware ainda precisa
de desenho e medição antes de uso geral.

## Fronteira nativa separada da origem

A origem completa continua destinada ao rollback. Acrescentou-se uma captura
separada da fronteira da instrução interrompida, após restauração por retaddr.
Isso permite conservar as mudanças legítimas anteriores de SP/estado de IRQ/NVIC,
sem comparar esses campos exclusivamente à origem anterior à interrupção.

A expansão é privada e restrita: STR Thumb16 com imediato, sem writeback ou IT,
palavra alinhada, endereço efetivo conferido, região MMIO pertencente ao mesmo
contexto de CPU, opcode em ROM RX sem alias gravável. Outros casos continuam no
contrato anterior. Helpers/acessos divididos, outras instruções, perfis e cenários
não exercitados não recebem aprovação automática. Não se removeu simplesmente
a comparação de estado.

A descoberta encontrou dois acessos que exigiam CPU quiescente: contexto e leitura
de opcode. O contexto validado ao abrir a transação agora é conservado durante
sua vida. A leitura interna de ROM usa o mapa já congelado, somente no dono ativo,
sob BQL, com vínculo/checkpoint vivo. A API pública de snapshot permanece recusando
acesso indevido a CPU ativa. As verificações quiescentes completas continuam no
início; dentro da transação, a variante de cache conserva dono/fase/worklist,
identidade CPU/NVIC e coerência dos contadores. As demais verificações de memória,
clock e restauração continuam nos caminhos de resolução.

O snapshot público completo detectou ainda dois bytes divergentes que RAM,
registradores amostrados e MMIO não revelavam: metadata de síndrome da recompilação
de I/O. Ela passou a ser preservada antes de cpu_io_recompile e restaurada no
commit da fronteira. Não se mascararam bytes no oráculo. O snapshot inteiro de
5.183 bytes coincide agora nas fronteiras observadas.

## Validação e escopo

Passaram 16 processos de comparação das quatro campanhas, com RAM, 17 registradores,
contador/clock e MMIO/timestamps. O exclusivo compara também o snapshot público
inteiro. O modo serviço não oferece esse snapshot; a capacidade fica explicitamente
marcada como indisponível, mantendo as outras comparações.

Uma entrada inserida depois da abertura do novo bloco de IRQ obriga rollback e
materialização de uma unidade antes da ação. RAM, registradores, clock, snapshot
e MMIO finais coincidem com a referência. Uma variante corrompe somente R7 na
origem quando o bloco atravessa a mudança de SP: o teste detecta a divergência de
registrador e snapshot, enquanto RAM/clock/MMIO e shutdown continuam corretos.
Isso verifica que a nova fronteira não substituiu a origem necessária ao rollback.

Passaram também **48 processos da regressão v1**, em 12/16/168 MHz, cobrindo ALU,
FPU, MMIO, sono, código automodificável, descarte, revisão e saída. Comparam RAM
completa e snapshot nativo, além dos contadores/registradores/clock. Os clientes
foram ligados ao Main atual: uma unidade recompilada e quatro reutilizadas com
conferência das dependências. A integração principal recompila cinco unidades
privadas por configuração; os ajustes posteriores reutilizam quatro unidades
ao trocar apenas o driver, ou driver/sessão ao trocar dois componentes.

O provedor tem cinco variantes: completa, sem cache, somente cache, estrita e
origem corrompida. As duas últimas de ablação não representam plataformas novas
certificadas; são peças experimentais. Foram recompiladas três unidades nativas
por variante, com 719 reutilizadas. Os 205 exports originais e os dois exports
privados anteriores, com seus ordinais, imports e recursos, foram preservados.
Não houve build limpo, rebuild integral nativo ou promoção do provedor ao produto.

O registro no runtime segue limitado ao circuito fechado de um MCU M4F. Lease
geral de solver/produtores/observadores, comandos/debug fora da fila, reset/coortes,
casos adicionais de fronteira/IRQ aninhada e DMA completo continuam pendentes.
As fontes do Core do produto não foram alteradas nesta etapa. Os dois headers
pendentes de memória compartilhada entram no grafo por hash, sem inclusão neste
commit. O gerador sem wake foi compilado para ablações futuras; não se atribuem
resultados de desempenho a ele nesta série.

## Continuidade da meta

Para reduzir o custo abaixo desse patamar, investigar reutilização/atualização
incremental de estado nas fronteiras aceitas e execução sem checkpoint por bloco
somente sob reserva causal real, com fallback de recuperação. Não fundir MMIO/IRQ
perdendo seus efeitos nem transformar uma reserva desconhecida em estabilidade.
A capacidade de certificar a fronteira e o limiar de custo ficam preservados
para composições futuras, mesmo quando uma peça isolada não rende ganho.

Contrato global mantido: 1 segundo real representa 3 segundos virtuais a 3x,
frequências configuradas preservadas. Modos 1/1,5/2/2,5/3/livre abrangem MCU,
FPGA, CLP, áudio e gráficos, com eventos/amostras nos tempos virtuais corretos.
3x, sete plataformas/fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/
distribuição permanecem abertos na auditoria integral. Meta ativa.

## Evidência e reprodução

[Manifesto](execucao/r10-irq-boundary-v2/manifesto.json) e
[arquivo textual](execucao/r10-irq-boundary-v2/evidencias.zip): **536 entradas**,
SHA-256 `3feba7986ed5e3b86339bddcdf4372eb2a364681f909625c17ef87f3e936e991`.
Incluem fontes próprios, comandos/logs, estados, corpus em hexadecimal, tentativas
anteriores e patch de cputlb sobre o pai identificado. Não incluem DLL/OBJ, corpo
externo completo de cputlb/SDK ou logPC.csv. Não são distribuição autossuficiente.

Usar Python sem -O, saídas novas e recibos íntegros do Main/provedor de ingresso.
Limitar a dois compiladores ao todo e finalizar compilações antes de medir.

```powershell
python -B engine/integration/qemu-static/prepare_irq_boundary.py --native <ingress-native-report> --output <workspace/source-v9>
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v9/parent-native.json> --plan <workspace/source-v9/plan.json> --output <workspace/native-v9>
python -B engine/integration/qemu-static/build_managed_boundary_probe.py --core <main-report> --output <workspace/candidate-v3>
python -B engine/integration/qemu-static/build_managed_boundary_probe.py --baseline --core <main-report> --output <workspace/baseline-v2>
python -B engine/integration/qemu-static/build_boundary_catchup.py --build <workspace/candidate-v3/report.json> --output <workspace/candidate-v4>
python -B engine/integration/qemu-static/build_boundary_minimum.py --build <workspace/candidate-v4/report.json> --template <workspace/candidate-v3/report.json> --minimum 4 --output <workspace/minimum-4-v1>
python -B engine/integration/qemu-static/test_irq_live_experiment.py --build <workspace/minimum-4-v1/report.json> --baseline <workspace/baseline-v2/report.json> --reference <fixture-report> --provider <workspace/native-v9/fast/provider.dll> --output <workspace/minimum-4-campaign-v1> --pairs 7
python -B engine/integration/qemu-static/test_irq_live_experiment.py --build <workspace/candidate-v4/report.json> --baseline <workspace/baseline-v2/report.json> --reference <fixture-report> --provider <workspace/native-v9/fast/provider.dll> --output <workspace/full-campaign-v1> --pairs 7
python -B engine/integration/qemu-static/test_boundary_comparison.py --build <workspace/minimum-4-v1/report.json> --baseline <workspace/candidate-v4/report.json> --reference <fixture-report> --provider <workspace/native-v9/fast/provider.dll> --output <workspace/minimum-direct-v1> --pairs 7
python -B engine/integration/qemu-static/test_boundary_comparison.py --build <workspace/minimum-4-v1/report.json> --baseline <workspace/minimum-4-v1/report.json> --reference <fixture-report> --provider <workspace/native-v9/fast/provider.dll> --baseline-provider <workspace/native-v9/uncached/provider.dll> --output <workspace/cache-direct-v1> --pairs 3
python -B engine/integration/qemu-static/test_irq_boundary_recovery.py --build <workspace/candidate-v4/report.json> --campaign <workspace/minimum-4-campaign-v1/report.json> --native <workspace/native-v9/report.json> --output <workspace/recovery-v2>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --live --core <main-report> --reuse <prior-clients-report> --output <workspace/clients-v1>
python -B engine/integration/qemu-static/test_irq_boundary_regression.py --experiment <workspace> --descriptor <descriptor> --native <workspace/native-v9/report.json> --clients <workspace/clients-v1/report.json> --output <workspace/regression-v1>
python -B engine/integration/qemu-static/publish_irq_boundary.py --experiment <workspace> --output <new-evidence-directory>
```

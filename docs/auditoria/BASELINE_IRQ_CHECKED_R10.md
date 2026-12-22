# Baseline IRQ do caminho checked/Core — R10 parcial

A composição checked exclusiva foi medida com firmware próprio F411 em HSI nominal de 16 MHz, TIM2 a 1/10/100 kHz e espera WFI entre interrupções. O resultado expõe um gargalo que precisa ser corrigido antes de promover esse caminho por desempenho: o driver contínuo continua agendando um ciclo de CPU por vez durante WFI.

## Medição e limites

Foram sete repetições intercaladas por frequência, com ordem invertida alternadamente, 100 ms virtuais de aquecimento e 100 ms medidos por processo, em Livre e sem profiling do Scheduler. O owner foi fixado na CPU lógica 4 e a afinidade anterior foi restaurada antes do encerramento. Ryzen 9 5950X, 32 CPUs lógicas, plano Balanced preservado; metadata antes/depois e hashes de entradas/binários estão na evidência. O estado de frequência efetivo e toda carga concorrente do host não foram controlados.

| IRQ | Mediana virtual/real | Mínimo–máximo observado |
|---|---:|---:|
| 1 kHz | 0,02895x | 0,02292–0,03860x |
| 10 kHz | 0,02840x | 0,02448–0,03874x |
| 100 kHz | 0,02461x | 0,02320–0,03644x |

Houve dispersão e melhora nas últimas repetições sem mudança dos inputs. Não atribuímos essa variação a frequência/boost, plano de energia ou uma otimização do código sem medição causal. O teste curto estabelece o gargalo/corpus e não uma capacidade universal do computador.

Essa composição usa `lqemu-cpu-arm.dll` e a integração checked atual; o teste histórico de 1,11x/1,71x usava outro caminho, clock e firmware. **A regressão histórica não está declarada resolvida**, e não se deve interpretar a tabela como uma queda causal de 1,71x para 0,02461x provocada pelo último commit.

## Correção funcional exigida

O guest conta cada atendimento em SRAM e registra IPSR=44 (TIM2). O período é derivado de ARR com HSI de 16 MHz. O host exige a contagem exata no aquecimento e no intervalo medido; a diferença é 100, 1.000 ou 10.000 IRQs por 100 ms. Um firmware com incremento duplicado foi recusado pelo oráculo, antes de aceitar qualquer taxa. Não há descarte de eventos para aumentar a vazão.

O executável do benchmark foi compilado e ligado aos 80 objetos exatos do grafo Core do [marco de owner residente](OWNER_RESIDENTE_R01.md), com hashes conferidos. O provedor continua `6c903428379f715d40c7b3c20a4b14263379f11f0543167611398ff2e5505200`. Isso é reuso explícito de objetos Core já validados, sem nova reconstrução nativa ou alteração do executável instalado.

## Diagnóstico e próxima alteração

Uma execução separada com profiling a 100 kHz registrou **3.230.001 eventos e 3.210.001 passos** para 100 ms virtuais, apesar de apenas 10.000 atendimentos de IRQ. O tempo acumulado de settle foi cerca de 352 ms, enquanto a execução diagnóstica consumiu aproximadamente 4,52 s de parede. Esses valores não são somados ao benchmark sem profiling nem constituem um perfil completo de CPU.

O caminho contínuo de `CheckedCpuScheduler::step()` restringe tanto execução quanto idle a um ciclo aceito por vez. A semelhança entre 1 e 100 kHz, o contador de passos e a inspeção sustentam otimizar primeiro o **idle**. Não demonstram que seja o único custo.

A otimização deve consultar o próximo deadline nativo sem avançar tempo ou despachar callbacks, respeitar eventos do Core e acordar quando surgirem entradas/IRQ externas. A API checked atual expõe `idle(maximum)`, que já modifica tempo e pode disparar timers, mas não uma consulta independente do próximo deadline. Usar um salto arbitrário ou aplicar uma IRQ antes de contabilizar o período dormindo alteraria timestamps/latência. A capacidade nova deve ser opcional, preservar o caminho anterior quando ausente e ter controles negativos para timer nativo, IRQ antecipada, fase fracionária, cancelamento e clock.

Depois da correção: comparar caminhos no mesmo provedor por seleção explícita, com ordem intercalada, mesmos dados/timestamps e métricas de eventos. Repetir o corpus F411/F401 e os testes do serviço. R01/R04/R09/R10 e o objetivo completo da auditoria continuam abertos.

Comandos, fontes próprios e logs: [manifesto](execucao/r10-checked-irq-baseline/manifesto.json) e [ZIP textual](execucao/r10-checked-irq-baseline/evidence.zip). Reprodução: `benchmark_checked_irq.py --help`; requer o grafo Core aceito, provedor e descritor indicados explicitamente. A evidência não contém DLL, ELF nem fontes externos.

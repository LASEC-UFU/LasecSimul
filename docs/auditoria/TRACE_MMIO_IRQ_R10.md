# Sequência MMIO de IRQ100k no Core

Em 25/12/2026, os caminhos exclusivo e serviço de um core produziram a
mesma sequência completa de **20.006 escritas MMIO aceitas pelo Core**,
incluindo timestamps, endereços, larguras e valores. Foram seis processos:
dois backends × guarda de pump desligada, ligada e padrão. A RAM completa
de 128 KiB coincidiu nas fronteiras de 100 e 200 ms virtuais.

Este é um gate funcional adicional à [comparação dos backends](IRQ_CORE_BACKENDS_R10.md)
e à [promoção da guarda de serviço](PUMP_SERVICO_R10.md). Não houve mudança
de produto, promoção de provedor ou nova medição válida de throughput.
IRQ100k em tempo real e a causa histórica de 1,714x continuam abertos.

## Método e cobertura

O runner `compare_irq_mmio_trace.py` compila uma cópia privada instrumentada
de `McuComponentChecked.cpp` e o cliente existente com MSVC/O2. Liga os
objetos comuns e a biblioteca host congelados da campanha de pump de
serviço. Os artefatos reutilizados, fontes próprios, entradas do compilador
e dependências efetivamente incluídas ficam vinculados por hashes,
conferidos antes/depois. É build diagnóstico incremental, com uma tarefa
de compilação, e testes sequenciais; não é rebuild limpo de distribuição.

A instrumentação registra acessos bem-sucedidos nas callbacks de leitura
e escrita, usando o instante virtual aceito pelo Scheduler. O registro
contém operação, instante em ns, endereço, largura e valor. A comparação
exige igualdade de cada entrada e de sua posição na sequência.

Mantiveram-se firmware, descritor, DLL ARM de produto com SHA-256
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`,
HSI nominal de 16 MHz, IRQ100k, Livre e owner no processador lógico 4.
Todos os processos confirmaram 9.999 IRQs no aquecimento e mais 10.000 na
janela medida, paradas exatas em 100/200 ms, restauração da afinidade e
retorno de shutdown. Os tempos sob escrita de logs não são benchmarks.

O oráculo específico de `checked_irq.S` exige sete escritas de configuração
nos endereços/valores do firmware, seguidas por 19.999 escritas de zero em
TIM2_SR, todas de 32 bits e com 10.000 ns entre limpezas consecutivas.
Assim, a igualdade entre modos não é o único controle contra perda de
registros. Sete controles negativos do comparador rejeitaram mudança de
timestamp, endereço, largura, valor, perda, duplicação e troca de ordem.

**O firmware não realiza leituras MMIO**: lê o contador em RAM. Portanto,
a callback de leitura foi instrumentada, mas não exercitada neste ensaio.
O trace cobre os acessos MMIO entregues aos módulos Core; não cobre RAM,
Flash ou MMIO interno do provedor, como NVIC. Também não é um trace completo
de entrega/aceitação de IRQ ou de pinos elétricos. Os contadores exatos
atestam atendimento neste fixture, sem provar equivalência universal.

## Evidências e limites

O [manifesto](execucao/r10-irq-mmio-trace/manifesto.json) e o
[pacote textual](execucao/r10-irq-mmio-trace/evidencia-texto.zip) conservam
os seis traces integrais, estados, comandos, logs, hashes, dependências,
fontes próprios original/instrumentado e verificador. Não contêm binários,
corpos de fontes/headers de terceiros ou telemetria privada do computador.

Duas tentativas anteriores ficaram preservadas em diretórios privados:
a primeira não compilou por faltar o include da API de CPU na nova unidade;
a segunda executou o primeiro processo, mas o parser recusou o fixture
por exigir indevidamente uma leitura MMIO. A execução aceita corrigiu essas
expectativas, acrescentou o oráculo do firmware e repetiu os seis modos.
Não se modificou o firmware nem se descartaram divergências de timestamps.

O próximo gate funcional deve incluir leituras MMIO com efeitos laterais,
entradas externas e trace de IRQ. O trabalho de desempenho deve investigar
o custo por slice sem ampliar grants que permitam ultrapassar entradas
do circuito. Este resultado não demonstra ganho adicional de velocidade.
Fatores globais com FPGA/CLP/áudio/gráficos, sete plataformas e periféricos,
fidelidade física, lifecycle completo, soak/RSS e distribuição/CI/notices
continuam pendentes. A meta integral da auditoria permanece ativa.

```text
python engine/integration/qemu-static/compare_irq_mmio_trace.py --baseline <benchmark-aceito-de-pump-servico> --output <pasta-nova> --evidence-output <evidencia-nova>
```

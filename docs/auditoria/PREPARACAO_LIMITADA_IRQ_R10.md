# Preparação limitada a uma unidade — experimento R10

O experimento mediu uma consequência do
[perfil de preparação](IRQ_COMPILADORES_PREPARACAO_R10.md): evitar calcular
um orçamento nativo grande quando o grant efetivo já está limitado a uma
unidade. A candidata **não mostrou ganho consistente e não foi promovida**.
A correção de IRQ100k e a auditoria integral continuam abertas.

## Mudança privada e contrato conservado

O caminho atual prepara icount a partir de deadlines e depois limita
o orçamento no executor. A candidata acrescenta uma entrada interna para
preparação limitada, usada pelo slice ARM somente quando `limit==1`.
Os demais grants conservam a preparação anterior.

O cálculo mantém publicação/rejoin do relógio global, consulta dos timers
virtuais e de tempo real, limites de peers/lockstep, marcação de espera,
notificação de deadline vencido e finalização icount. Não aumenta o grant.
Com relógio válido e teto um, basta distinguir zero de pelo menos um ciclo:
para deadline inteiro em ps e fase menor que um ps, isso equivale a comparar
o deadline com a parte inteira do relógio. Os demais casos usam o cálculo
anterior, e o resultado é limitado ao teto.

Foram gerados quatro arquivos privados e recompiladas três das 722
unidades: slice ARM, preparação icount e composição de clock. As outras
719 unidades foram reutilizadas com hashes e includes conferidos. Não
houve alteração dos fontes canônicos de produto, do provider aceito ou
dos headers/tabelas da ABI pública. A candidata continua experimental;
isso não certifica a superfície binária ou todos os modos de execução.

## Resultado medido

O mesmo executável Core do marco
[contador de serviço](CONTADOR_SERVICO_R10.md), ELF TIM2/HSI de 16 MHz,
descritor e parâmetros foram usados nos dois caminhos. A referência é
a DLL reconstruída com o [SDK restaurado](SDK_RUNTIME_REBUILD_R02.md),
SHA-256 `8fa9ec1d86fb5f38cc3e6a65ec53f65b9485f8c235603153af34eeebe300b612`.

Foram 14 pares por backend, em ordem alternada: 56 janelas, cada uma com
100 ms virtuais de aquecimento e 100 ms medidos, IRQ100k e Livre. Todas
confirmaram 10.000 IRQs, IPSR esperado, encerramento limpo e restauração
da afinidade na CPU lógica 4. Compilação e instrumentação não concorreram
com a medição. O plano de energia foi conferido antes/depois e preservado.

| Backend | Mediana pareada candidata/referência | Pares mais rápidos | Medianas dos blocos referência → candidata |
|---|---:|---:|---|
| Exclusivo | 0,985143 (−1,486%) | 3/14 | 0,292391x → 0,290734x; 0,294787x → 0,289275x |
| Serviço | 1,010340 (+1,034%) | 10/14 | 0,295905x → 0,301680x; 0,297221x → 0,298282x |

As razões individuais variaram de 0,829861 a 1,042365 no exclusivo e de
0,785110 a 1,364121 no serviço. Todos os pares foram conservados. Há
dispersão e perda observada no exclusivo; frequência efetiva e toda a
carga concorrente do host não foram isoladas. O pequeno avanço no serviço
não sustenta promoção nem explica os 1,11x/1,71x históricos.

Quatro controles com contador de firmware incorreto foram recusados.
As quatro capturas de RAM completa, no aquecimento/final de cada caminho
e backend, foram iguais. Esses checks cobrem o fixture selecionado, não
equivalência geral de timers, DMA, debug, cancelamento ou clocks.

## Decisão e próximos gates

A referência permanece em produção. A candidata falhou no gate inicial
de ganho; não foram executados seu rebuild integral nem o corpus completo.
O resultado afasta esta preparação limitada como correção suficiente da
carga, sem provar que todas as formas de preparação têm o mesmo custo.

O caminho que admite lotes maiores no circuito ainda precisa de reserva
de fronteira e tratamento de entradas/IRQs tardias, incluindo rollback
do estado que avance antes do solver. Não se pode simplesmente ligar a
admissão discreta em boards contínuos ou aumentar seus grants. Timers,
memória/DMA, observadores e peers devem conservar o instante de visibilidade.

[Manifesto](execucao/r10-bounded-prepare/manifesto.json) e pacote textual
preservam fontes próprios, patch generator, comandos, hashes, closures,
estados e logs de todas as janelas. Os corpos das unidades QEMU/composição,
SDK, binários e logs privados do PC ficam fora da publicação.

```text
python engine/integration/qemu-static/experiment_bounded_prepare.py --native NATIVE_REPORT --benchmark SERVICE_COUNTER_BENCHMARK --output NOVO_DESTINO
```

Continuam necessários os artefatos congelados indicados pelos relatórios.
IRQ100k em tempo real, reserva/rollback, sete plataformas/fidelidade,
lifecycle, soak/RSS, SDK/fontes/notices/CI/distribuição e velocidades globais
CPU/FPGA/CLP/áudio/gráficos permanecem abertos. A meta integral segue ativa.

# Caminhos da ABI por grant e leitura da amostra 1,714x

Esta campanha amplia o [ensaio anterior de grants](GRANTS_NATIVOS_R10.md)
e o [perfil de fases](PERFIL_FASES_IRQ_R10.md). Ela mede os caminhos públicos
checked exclusivo e serviço de um core, sem Core/circuito, MMIO de guest,
IRQ de guest ou consumidor externo. Não muda grants, timers, fronteiras,
fontes ou seleção de backend do produto. IRQ100k continua aberto.

## Método e oráculo

`cpu_grant_benchmark.c` usa um programa próprio de duas instruções,
`adds r0,#1` e branch para o início, nos mesmos endereços Flash/SRAM.
Cada janela executa 4.194.304 instruções depois de 65.536 de aquecimento.
O resultado exige R0 exato, PC de retorno ao loop, ciclos exatos, nenhum
MMIO e outputs válidos. O programa de controle muda o incremento para 2;
os quatro processos negativos foram rejeitados antes das janelas medidas,
com fechamento de handles e afinidade restaurada.

Foram 196 janelas: sete grants × sete repetições × dois caminhos de API ×
dois compiladores do cliente. A ordem dos grants alterna e rotaciona entre
rodadas. Houve também 28 janelas de consulta de ciclos: 4.194.304 chamadas
por janela, sem executar guest, com ciclos/R0/PC preservados. Essa consulta
tem trabalho diferente de run; seus tempos não são parcelas subtraíveis
para decompor o slice.

Todos os clientes foram compilados antes dos controles/medições, com GCC
e MSVC em O2. O runner registra dependências reais de ambos. A mesma DLL
não instrumentada foi usada, SHA256
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
Não houve compilação nativa. O owner foi fixado na CPU lógica 4 e restaurado
em todos os processos, incluindo negativos. O plano de energia permaneceu
igual antes/depois; frequência efetiva e carga concorrente não foram
isoladas. As janelas finais variaram de aproximadamente 14,2 ms a 3,594 s reais.

O primeiro smoke parou na preparação combinada create/start/open do
serviço. O cliente passou a verificar create separadamente e a respeitar
o retry `-EAGAIN` documentado de start. Logs e fonte anterior foram
preservados. Os smokes aprovados são preparação, não as medições aceitas.

## Resultado observado

Medianas de sete janelas, em **ns por instrução** do loop:

| Grant | MSVC exclusivo | MSVC serviço | GCC exclusivo | GCC serviço |
|---:|---:|---:|---:|---:|
| 1 | 787,733 | 599,772 | 762,440 | 559,533 |
| 2 | 360,984 | 288,428 | 364,044 | 251,508 |
| 4 | 184,926 | 145,277 | 182,934 | 126,771 |
| 16 | 50,267 | 40,376 | 49,665 | 34,855 |
| 64 | 16,382 | 13,830 | 16,184 | 13,109 |
| 256 | 7,963 | 7,354 | 7,908 | 7,131 |
| 1.024 | 5,752 | 5,603 | 5,745 | 5,553 |

Todas as janelas conservaram a quantidade exata de instruções, sem chamadas
curtas neste estímulo. Mínimos, máximos e cada observação ficam no relatório.
As consultas de ciclos observaram medianas de 18,322/27,077 ns por chamada
nos caminhos exclusivo/serviço com MSVC, e 17,618/28,083 ns com GCC.

O trabalho por slice pequeno tem custo alto em relação ao loop amortizado.
Isso inclui preparação/finalização, verificações e efeitos de tamanho dos
blocos/chaining TCG; não isola cada componente nem mede só a fronteira da
DLL. A consulta mais barata também não prova que os demais custos podem
ser removidos. O caminho de serviço foi mais barato para run neste recorte,
mas o custo de sua integração temporal no Core não está incluído.

Essas razões não são ganhos do simulador: o modo contínuo do Core usa
fronteiras de um ciclo para preservar a interação com o circuito. Aumentar
seu grant com base neste loop sem entradas externas não seria uma correção
demonstrada de desempenho ou causalidade.

## O que o registro específico de 1,714x mostra

O runner verificou o hash do relatório original, o hash da DLL contra seu
build report e o arquivo de fontes próprios contra seu manifesto. O
`module_runner.c` arquivado coincide com o hash listado pelo build.

A execução de 1,714172x registrou 11.228.542 instruções e 1.674.434 slices:
**6,705873 instruções por slice**, incluindo slices sem instruções. Isso é
diferente do orçamento de um ciclo do caminho contínuo atual, mas as
composições, firmware e clocks também são diferentes. Não se multiplica
essa média pelas razões do microbenchmark para prever uma taxa de IRQ.

O campo de log chamado `native` contém `module.native_dispatches`, cujos
incrementos acompanham despacho de timers. **Não é contagem de entradas
no TCG ou chamadas da API.** Dividir instruções por esse campo e chamar o
resultado de instruções por chamada seria uma interpretação incorreta.
O valor próximo de 13 instruções por slice pertence à
[campanha posterior de rearme](../../engine/integration/qemu-static/results/2026-12-20-irq-owner-rearm-pinned-0-owned.json),
não a essa amostra específica de 1,714x.

A [análise histórica já preservada](../../engine/integration/qemu-static/results/2026-12-20-irq-171-analysis.json)
mostra que as três execuções originais tinham os mesmos binários,
configuração e trabalho por tempo virtual dentro da tolerância de 0,1%.
Portanto, este novo ensaio não explica por que uma dessas execuções iguais
foi mais rápida. A posição/frequência do owner na execução original não
foi registrada; a causa exata do outlier continua não comprovada. O efeito
de posicionamento observado depois também não reconstitui esse dado ausente.

## Evidências e próximo gate

[Manifesto](execucao/r10-native-grant-paths/manifesto.json) e
[arquivo de texto](execucao/r10-native-grant-paths/evidencia-texto.zip) conservam
comandos, logs de todas as janelas, hashes, dependências, fontes próprios
e a extração histórica. A cópia histórica de `module_runner.c` é própria
do projeto. Não incluem binários, corpos de SDK/QEMU ou logs privados do PC.

Na revisão de compatibilidade, o novo ensaio foi separado do runner anterior,
cuja interface e casos MMIO foram preservados. A
[primeira série completa](execucao/r10-native-grants-before-separation/contexto.json)
continua arquivada com seus nomes de fonte efetivamente executados naquela
época. Seus resultados não são misturados às medianas finais da tabela;
o cliente C medido é idêntico nas duas séries. O novo runner tem nome próprio
e foi executado novamente para vincular seus arquivos e evidências finais.
O [contrato MMIO já documentado](FRONTEIRA_MMIO_R04.md) continua sendo gate
para qualquer batching no circuito.

```text
python engine/integration/qemu-static/benchmark_native_grant_paths.py --native <relatorio-nativo> --core-baseline <relatorio-Core> --output <pasta-nova> --evidence-output <evidencia-nova>
```

O próximo comparador deve executar o mesmo firmware IRQ no circuito real
pelos caminhos exclusivo/serviço, com contagem de IRQ, timestamps e fronteiras
iguais. Só então cabe avaliar uma alteração de produto. A investigação do
custo interno de um slice continua pertinente; os experimentos anteriores
de Call menor e fusão da finalização não demonstraram ganho consistente.
Permanecem abertos IRQ100k em tempo real, fatores globais, precisão, demais
plataformas/periféricos, lifecycle completo, soak/RSS e distribuição/CI.

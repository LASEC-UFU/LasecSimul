# Custo de entrada nativa por grant - R10 parcial

Continuação: a [comparação dos caminhos da ABI](CAMINHOS_GRANTS_NATIVOS_R10.md)
acrescenta GCC, serviço de um core, consultas sem execução e a leitura dos
contadores da amostra 1,714x. O runner e os casos MMIO desta campanha anterior
permanecem preservados, com sua interface original.

`benchmark_native_grants.py` compila um cliente MSVC independente da DLL
checked, usando apenas headers publicos e lookup dinamico. O codigo proprio
Thumb consiste em `adds r0,#1; b back`, sem MMIO, RAM, WFI, IRQ ou perifericos.
O cliente valida todas as chamadas, ciclos/instrucoes, R0=131072 e PC=0x100
apos 262144 instrucoes. Callbacks recusam implicitamente a hipotese sem MMIO
se qualquer acesso aparecer. Isso nao mede ciclos fisicos de silicio.

## Resultado

[Manifesto, comandos e logs](execucao/r10-grants-nativos/manifesto.json).

Sete repeticoes por grant, ordem crescente/decrescente alternada, novo processo
por caso devido ao runtime exclusivo, mesmo provider/descritor. Aquecimento
de 4096 instrucoes antes de medir; owner na CPU logica 4 com afinidade restaurada.
Um caso adicional confirma recusa de grant zero. Compilacao /O2 /W4 /WX.

| Grant | Mediana ns/chamada | Mediana ns/instrucao |
|---:|---:|---:|
| 1 | 815,006 | 815,006 |
| 4 | 780,818 | 195,205 |
| 16 | 830,829 | 51,927 |
| 64 | 1081,519 | 16,899 |
| 256 | 2072,852 | 8,097 |

Os 35 casos passaram no mesmo oraculo de estado, sem executar uma aplicacao
diferente para os grants maiores. O contador nao e incrementado pelo host.
R0 e PC sao conferidos fora da janela cronometrada. Close pode exigir novas
tentativas EAGAIN/EBUSY; backing so e liberado apos o handle ser limpo. O modulo
ARM continua residente ate terminar o processo, conforme o contrato existente.

Durante a preparacao, o primeiro cliente usou nome de modelo incorreto; outra
tentativa assumiu aquecimento sem saidas iniciais e close imediato. Foram
corrigidos para cortex-m4f, consumo de retornos EXIT no aquecimento e retirada
retryable. Essas tentativas nao entram nas medianas aceitas.

## Consequencia arquitetural

O resultado confirma amortizacao relevante da fronteira de chamada neste
corpus simples, coerente com o [perfil do Core](PERFIL_FASES_IRQ_R10.md).
Nao separa cada validacao interna do provider nem prova que o TCG puro custe
8 ns em firmware real. Cache aquecido, codigo curto e ausencia de dispositivos
sao limitacoes deliberadas do experimento. Nao representa throughput do Core,
ganho de 100 vezes em IRQ100k, comparacao com 1,11x/1,71x ou aceite de 3x.

Nenhum grant do circuito foi ampliado. Para aproveitar a amortizacao no produto
sera necessario identificar uma fronteira observavel segura, com parada antes
de MMIO e limites de IRQ/timers/DMA/entradas. Ler MMIO no futuro ou expor escrita
de RAM antes de tempo aceito nao e uma otimizacao equivalente. O proximo gate
e o contrato de execucao limitada por essas fronteiras, preservando fallback
por instrucao e verificando traces contra ele. A auditoria integral segue ativa.

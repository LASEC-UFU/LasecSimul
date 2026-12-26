# Captura de checkpoint com uma serialização

## Mudança implementada

O [diagnóstico anterior](CUSTO_CHECKPOINT_R10.md) mediu duas serializações
de aproximadamente 112 µs na abertura de cada checkpoint. A consulta de
tamanho construía o blob completo e o descartava; a gravação o construía
novamente, antes da decodificação e da cópia de RAM.

O novo helper privado `lq_tcg_arm_snapshot_capture` entrega o blob completo
já alocado após uma única serialização. O checkpoint passa esse blob ao
mesmo decoder e o libera com `g_free`. O armazenamento continua dentro do
provedor nativo, sem transferência de responsabilidade entre CRTs.

O produtor comum também atende `lq_tcg_arm_save`, preservando seu contrato:
consulta de tamanho, `ENOSPC` com publicação de `needed`, buffer curto
intacto e demais recusas com saídas preservadas. Os formatos v2/v3 e seus
cinco segmentos permanecem iguais. A abertura de checkpoint continua
decodificando e validando CPU/controladores, conferindo ptimer, copiando
toda a RAM gravável e reservando o relógio. Não se retiraram essas etapas.

O helper é interno: o conjunto público permanece com 205 exports. Imports
de runtime e recursos da DLL foram comparados ao provedor anterior.

## Verificação diferencial

O build privado produziu uma DLL normal, uma diagnóstica e um controle
corrompido. Cada provedor usa duas unidades novas e 720 unidades da base
conferidas por hash. A DLL normal não contém o comparador diagnóstico.

A variante diagnóstica compara **cada byte** do blob com a função anterior
preservada no teste. Também exercita argumentos nulos, preservação de
saídas, consulta de tamanho, buffer curto, tamanho publicado, gravação
completa e sentinelas após o buffer. Seus custos não entram nas medições
de desempenho da DLL normal.

Passaram **470 processos funcionais**:

- 320 execuções do corpus de checkpoint nas variantes normal/diagnóstica:
  292 comparações de estado/RAM e 28 guardas de exceção/helpers;
- 132 execuções do laço de RAM GCC/MSVC, em 12/16/168 MHz, comparando toda
  a RAM antes/depois, 16 registradores + xPSR e os cinco campos do relógio;
- 18 processos de snapshot público/save/load, nos dois compiladores e nas
  três frequências, incluindo o provedor anterior como referência.

Dois controles alteraram o blob antes da comparação; ambos foram
recusados com o marcador específico do comparador. A primeira tentativa
do runner interrompeu-se numa comparação incorreta do texto de um teste
de exceção, apesar de o executável retornar sucesso. O marcador foi
corrigido e a campanha completa repetida em `functional-v2`.

## Desempenho medido

Foram executadas **420 janelas**, organizadas em 140 trios com chamadas
unitárias, checkpoint anterior e checkpoint novo. Mesmos dados de
entrada e trabalho, ordem alternada/embaralhada, sete repetições para cada
combinação. Compilação e comparação diagnóstica ficaram fora dessas
janelas. Outros 24 processos mediram os wrappers separadamente.

No caminho prefixo + Scheduler vazio, as medianas foram:

| Unidades/lote | Tempo novo, µs/lote | Anterior / novo | Unitário / novo |
|---:|---:|---:|---:|
| 1 | 133,30 | 1,855 | 0,00655 |
| 16 | 133,65 | 1,851 | 0,10476 |
| 64 | 134,06 | 1,840 | 0,42059 |
| 256 | 134,46 | 1,847 | 1,66408 |
| 1024 | 141,17 | 1,798 | 6,37438 |

A mediana das três médias de abertura perfiladas nesse caminho caiu de
243,58 µs para 128,65 µs. São medidas de um laço sintético sem MMIO/IRQ,
com 128 KiB de RAM, orçamento contado por instruções e instantes já
aceitos num Scheduler vazio. As razões não são fatores de velocidade do
LasecSimul nem de um circuito completo.

Lotes curtos continuam caros: o lote de 16 ficou aproximadamente 9,5 vezes
mais lento que chamadas unitárias nesse cliente. O ganho contra a captura
anterior não autoriza aumentar os grants do driver.

## Receita e limites

A atualização fechada v5 contém três deltas sobre o perfil v4, somando
36 payloads herdados/atualizados. Ela preserva o perfil anterior e congela
o novo carregador no pacote relocável. SHA-256 do perfil:
`c68c003a3a2169f18c2cc5c9f1ecda709c5376535cddebaa0c889567bdde66c1`.

Passaram seis controles do perfil novo, seis do perfil v4 anterior e
12 controles do pacote. Alterações nos carregadores/payloads e destinos
inválidos são recusados antes de compilar.

A cópia relocada, com 1.725 arquivos, reconstruiu as **722 unidades novas**,
sem reutilização de objetos, com 2.177 dependências conferidas. A verificação
independente confirmou os 36 payloads, os 205 exports/ordinais, imports e
recursos equivalentes e ausência de comandos privados e do comparador
diagnóstico na DLL normal. SHA-256 do provedor reconstruído:
`4c2cab7a7dbd18109867267e0b975c43c3c43b721856ac3be9dc41991a497701`.

O replay desse provedor passou em 232 processos contra a campanha privada:
160 de checkpoint, 66 do laço de RAM e seis de save/load público.
Essa receita não foi promovida ao runtime instalado do produto.

O primeiro runner de replay completou os 160 casos de checkpoint e parou
ao buscar o hash dos executáveis do laço no relatório errado. A busca passou
a usar o relatório de build já fixado por hash na referência; `replay-v2`
repetiu e concluiu os 232 casos. Não houve alteração na DLL para essa correção.

Evidência publicada: [manifesto](execucao/r10-single-capture/manifesto.json)
e [1.895 entradas textuais](execucao/r10-single-capture/evidencia-texto.zip).
SHA-256 do ZIP:
`16ae83824c227ebb5baf821b9ce5a4a67df6c517adf4470f3a9ad79fdd2f6de1`.
O pacote inclui fontes próprias, receita e relatórios/logs; não inclui
corpos dos SDKs, DLLs nem telemetria do computador.

O driver continua com grants contínuos unitários. Captura direta mais
barata, reserva de entradas, aceitação temporal e integração de lotes
seguem pendentes. IRQ100k permanece na medição anterior de aproximadamente
0,28–0,29x, sem nova medição de firmware/circuito nesta etapa. Os demais
gates de hardware, fatores/Livre, FPGA/CLP/áudio/gráficos, soak/RSS,
notices/distribuição e CI da auditoria permanecem abertos.

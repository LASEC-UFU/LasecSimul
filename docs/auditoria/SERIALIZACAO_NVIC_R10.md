# Serialização direta da seção NVIC

## Mudança e escopo

A [captura única anterior](CAPTURA_UNICA_CHECKPOINT_R10.md) ainda percorria
os 512 vetores do NVIC pelos callbacks genéricos de VMState. Cada vetor
contém prioridade de 16 bits e quatro campos de oito bits. A seção não
possui hooks de pré/pós-save no provedor fixado; sua subseção opcional é
exclusiva do modelo com segurança.

O produtor passa a escrever explicitamente esses números em big endian,
o grupo de prioridade e o sentinela, com o mesmo cabeçalho. Inclui todos
os 512 vetores, mesmo os não implementados pelo chip. A especialização
aplica-se à descrição v4 sem a extensão M Security; os outros casos
conservam o produtor genérico. Nenhum campo foi removido do snapshot.

O formato público v2/v3 permanece igual. O decoder completo, as invariantes
de vetores/prioridades, a consistência CPU/IRQ/tempo, a cópia integral de
RAM e os preflights de restauração continuam no caminho de checkpoint.
Não houve alteração no orçamento unitário do driver ou no Scheduler.

## Comparação funcional

Três variantes privadas recompilaram uma unidade cada e reutilizaram
721 objetos da referência, todos conferidos por hash. A normal não contém
o comparador diagnóstico. As três mantêm os 205 exports/ordinais, imports
e recursos da DLL de referência.

Passaram **470 processos funcionais**, nos clientes GCC/MSVC:

- 320 execuções do corpus de checkpoint, nas variantes normal/diagnóstica;
- 132 execuções do laço em 12/16/168 MHz, com toda a RAM antes/depois,
  16 registradores + xPSR e os cinco campos de relógio comparados;
- 18 execuções de save/load público, incluindo a referência.

A variante diagnóstica compara cada byte do blob completo com o produtor
anterior. Em cada processo que captura estado, também compara 16 estados
sintéticos de todos os 512 vetores: campos de oito bits não reduzidos a
booleanos, extremos de prioridade assinada e grupo de prioridade arbitrário.
Esses estados ficam numa cópia privada do NVIC e não são aplicados ao guest.
Foram **146 processos × 8.192 vetores**, ou 1.196.032 combinações comparadas.
Casos unitários, baselines sem captura e verificações de hooks ignorados
não são contados nessa prova sintética.

Dois controles de corrupção do blob foram recusados pelo comparador, com
erro específico. A primeira campanha passou nas comparações dos 470
processos e nos controles, mas o runner recusou a contagem final por exigir
captura em baselines. Uma segunda tentativa identificou que o baseline do
cliente Core efetivamente captura. A classificação foi corrigida por tipo
de cliente; `functional-v3` repetiu e aceitou a campanha completa. A DLL
permaneceu igual nessas correções do runner.

## Desempenho observado

Foram medidas **300 janelas não perfiladas**, em 100 trios de chamadas
unitárias, checkpoint anterior de captura única e checkpoint novo.
São cinco repetições de quatro modos e cinco tamanhos de lote, com ordem
alternada/embaralhada e trabalho idêntico por trio. Os 24 processos de
perfil vieram depois. Nenhuma compilação ou variante diagnóstica concorreu
com as janelas de throughput.

No caminho prefixo + Scheduler vazio:

| Unidades/lote | Novo, µs/lote | Anterior / novo, mediana | Mínimo–máximo | Unitário / novo |
|---:|---:|---:|---:|---:|
| 1 | 44,16 | 3,007 | 2,288–3,135 | 0,01978 |
| 16 | 44,52 | 2,992 | 2,946–3,007 | 0,31235 |
| 64 | 44,40 | 2,994 | 2,042–3,007 | 1,25772 |
| 256 | 45,12 | 2,959 | 2,683–3,029 | 4,98321 |
| 1024 | 51,51 | 2,718 | 2,550–2,793 | 17,16490 |

A mediana das três médias de abertura perfiladas caiu de **129,02 µs
para 40,44 µs**. Há dispersão, especialmente em lotes 1/64. As razões
pareadas e os estados completos ficam na evidência da campanha.

O lote de 16 ainda fica aproximadamente 3,2 vezes mais lento que chamadas
unitárias; o lote de 64 passa a ganhar nesse cliente sintético. Isso não
certifica domínio de entradas futuras nem permite aumentar os grants reais.
O cliente usa laço sem MMIO/IRQ, RAM de 128 KiB, orçamento por instruções
e instantes já aceitos em Scheduler vazio. Os números não são fatores de
velocidade de um circuito completo ou de fidelidade de ciclos físicos.

## Receita e pendências

O perfil fechado v6 aplica um delta sobre v5, mantendo 36 payloads na
composição. SHA-256 do perfil:
`8d2c26c15905754f4c8e01506c041a1ae7ef2718d2eb5b9a2384b7640b4f8a23`.
O pacote relocável possui 1.728 arquivos e congela os quatro carregadores.
Passaram seis recusas do perfil novo, seis do perfil v5 e 13 do pacote,
incluindo alteração no novo carregador, antes de compilar.

A cópia relocada reconstruiu **722 unidades novas, sem reutilizar objetos**,
com 2.177 dependências conferidas, configuração e geração novas. A verificação
confirmou os 36 payloads, os 205 exports/ordinais, imports e recursos
equivalentes e ausência dos comandos privados e do comparador diagnóstico.
O replay da DLL reconstruída passou nos **232 processos**: 160 casos de
checkpoint, 66 do laço e seis de save/load público. SHA-256 do provedor:
`1586c6d7b47770edf0972b4e6b36e564c0abf57d5bfad5f86465339064294bc6`.
O runtime instalado não foi promovido; Main/editor não foram recompostos
nesta etapa, que não altera o Core, a extensão ou os grants do driver.

A primeira reconstrução parou antes de compilar: a configuração criou 221
arquivos `.pyc` extras no SDK e o inventário fechado recusou o resultado.
Todos os 17.970 arquivos declarados conservaram seus hashes. O `-B` do
launcher não era herdado pelos processos Python do configure. O launcher
passa a exportar `PYTHONDONTWRITEBYTECODE=1` aos descendentes. A nova tentativa
usa uma cópia com apenas os 17.970 arquivos declarados, conferidos antes e
depois da cópia, sem apagar os extras ou alterar a cópia original do SDK.
O novo pacote foi congelado em outro diretório e repetiu os 13 controles.

Evidência publicada: [manifesto](execucao/r10-nvic-snapshot/manifesto.json)
e [2.278 entradas textuais](execucao/r10-nvic-snapshot/evidencia-texto.zip).
SHA-256 do ZIP:
`f0bd9696026bb9baaa8626d7f690ae468a36c6f8d9abde85880ad6d07fa18784`.
Inclui dez imagens distintas de RAM em hexadecimal, deduplicadas por hash,
os estados/logs da referência e dos candidatos, fontes próprios, perfis e
recibos. Não inclui corpos dos SDKs, DLLs ou telemetria do PC.

O leitor do pacote conferiu novamente 470 comparações funcionais,
232 comparações do replay e 324 janelas (300 de throughput + 24 de perfil),
usando só a evidência publicada, sem DLL e sem os caminhos temporários
originais. Dois controles alteraram um registrador e um byte de RAM e
recalcularam os fingerprints do ZIP/manifesto: ambos foram recusados na
comparação semântica específica. O pacote aceito ficou intacto. Ver
[resultado do leitor e controles](execucao/r10-nvic-snapshot/verificacao-evidencia.json).

Para repetir a conferência a partir do checkout:

```powershell
python -B engine/integration/qemu-static/verify_nvic_evidence.py --manifest docs/auditoria/execucao/r10-nvic-snapshot/manifesto.json
```

IRQ100k continua com a medição anterior de aproximadamente 0,28–0,29x;
não houve nova medição de firmware/circuito nesta campanha. Captura CPU
mais barata, reserva de entradas, aceitação temporal e lotes reais seguem
abertos. Também permanecem os gates multiarquitetura, fatores/Livre para
FPGA/CLP/áudio/gráficos, soak/RSS, notices/distribuição e CI da auditoria.

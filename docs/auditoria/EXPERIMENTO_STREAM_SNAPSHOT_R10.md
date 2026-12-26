# Experimento de canal único para snapshot

## Hipótese e candidato privado

Após a [serialização direta do NVIC](SERIALIZACAO_NVIC_R10.md), a abertura
do checkpoint ainda custa aproximadamente 40 µs. O produtor restante cria
um `QIOChannelBuffer` e um `QEMUFile` para cada seção genérica. O experimento
reutiliza um par durante a captura inteira, mantendo flush por seção,
limites de tamanho, cabeçalhos e produtores VMState originais. Copia apenas
os bytes novos de cada seção e fecha o canal antes de publicar o blob.

O candidato foi gerado em diretório privado a partir do fonte fixado da
DLL v6 reconstruída. Cada variante recompilou uma unidade e reutilizou
721 objetos conferidos por hash. O fonte do produto permaneceu igual ao
commit `b05b354d3`; não houve promoção do candidato ou reconstrução de
722 unidades nesta campanha. Os 205 exports/ordinais, imports e recursos
das variantes normal/diagnóstica/controle são iguais à referência.

## Correção e falhas

Passaram 470 processos GCC/MSVC: 320 do corpus de checkpoint, 132 do laço
de RAM e 18 de save/load público, em 12/16/168 MHz conforme o corpus.
Nos laços foram comparados RAM completa antes/depois, 16 registradores +
xPSR e os cinco campos do relógio. O corpus inclui 292 comparações de
estado/RAM e 28 guardas de exceção/helpers. O comparador confere cada byte
do blob com o produtor anterior; dois blobs corrompidos foram recusados.

Em 146 processos que capturam estado, a variante diagnóstica injeta dois
tipos de erro: gravação no stream e fechamento após produzir as seções.
São 292 cenários, cada um exercitando captura privada e save público.
Ambos retornaram `EIO` preservando ponteiro/tamanho ou buffer/`needed` do
chamador. Os testes e marcadores não existem na DLL normal medida.

## Medições e dispersão

O protocolo existente foi reutilizado: 300 janelas não perfiladas,
100 trios com chamadas unitárias/referência/candidato, cinco repetições
de quatro modos e cinco lotes; ordem alternada/embaralhada. Outros
24 processos perfilaram os wrappers depois do throughput. Não houve
compilação ou comparador diagnóstico concorrente com essas janelas.

Prefixo + Scheduler vazio, medianas dos pares:

| Unidades/lote | Novo, µs/lote | Anterior / novo | Mínimo–máximo | Unitário / novo |
|---:|---:|---:|---:|---:|
| 1 | 40,01 | 1,128 | 0,713–1,133 | 0,02168 |
| 16 | 39,06 | 1,152 | 1,131–1,225 | 0,35984 |
| 64 | 39,54 | 1,143 | 1,130–1,148 | 1,40537 |
| 256 | 40,21 | 1,130 | 0,699–1,166 | 5,42296 |
| 1024 | 46,04 | 1,129 | 1,065–1,163 | 19,02434 |

A abertura perfilada caiu de 40,21 para 35,19 µs, usando a mediana das
três médias do caminho Core. Houve pares desfavoráveis ao candidato nos
lotes 1 e 256. As medianas de razões pareadas não são razões entre as
medianas independentes dos tempos absolutos.

A dispersão motivou uma campanha focada: 15 trios por lote 16/256,
262.144 instruções por janela, 90 janelas não perfiladas mais uma referência
unitária. Mesma RAM completa, registradores e relógio em todos os 91
processos; nenhum perfil ou build concorrente.

| Lote | Anterior / novo, mediana | Mínimo–máximo | Novo, µs/lote | Unitário / novo |
|---:|---:|---:|---:|---:|
| 16 | 1,137 | 1,004–1,225 | 39,57 | 0,35514 |
| 256 | 1,125 | 0,634–1,429 | 40,20 | 5,57657 |

A tendência mediana de ganho é pequena frente ao problema dos lotes
curtos. A dispersão persiste; não foi atribuída com exatidão a uma causa
do host. O lote de 16 ainda custa aproximadamente 2,8 vezes o caminho
unitário. O candidato fica disponível como referência para uma mudança
conjunta na captura da CPU. O runtime instalado conserva a versão atual.

As cargas são laços sintéticos sem MMIO/IRQ, RAM de 128 KiB, orçamento
por instruções e instantes já aceitos em Scheduler vazio. Não representam
fatores de velocidade do circuito completo ou ciclos físicos certificados.
IRQ100k permanece na medição anterior de aproximadamente 0,28–0,29x.
Reserva de entradas, aceitação temporal, lotes reais e demais gates da
auditoria seguem abertos.

## Evidência publicada

- [Manifesto principal](execucao/r10-snapshot-stream/manifesto.json) e
  [1.889 entradas textuais](execucao/r10-snapshot-stream/evidencia-texto.zip),
  incluindo dez imagens completas de RAM deduplicadas por hash e fontes
  do candidato. SHA-256 do ZIP:
  `1d7f2b46ed8e7df9f17337b18d38532d7dbe5d0147ab9727946c1fb572458b44`.
- [Leitor e controles](execucao/r10-snapshot-stream/verificacao-evidencia.json):
  470 comparações funcionais e 324 janelas conferidas só pelo ZIP, sem DLL
  ou caminhos temporários. Alterações de registrador/RAM com fingerprints
  renovados foram recusadas na comparação semântica.
- [Manifesto focado](execucao/r10-snapshot-stream/foco-manifesto.json) e
  [evidência focada](execucao/r10-snapshot-stream/foco-evidencia.zip):
  91 comparações completas reconferidas sem DLL/caminhos temporários.
  SHA-256: `e19567d14c12d89038c59bd283a085e5b3abf888f65d83fc84fcf36b0689956f`.

Os pacotes não incluem DLLs, corpos dos SDKs ou telemetria do PC.

```powershell
python -B engine/integration/qemu-static/verify_stream_evidence.py --manifest docs/auditoria/execucao/r10-snapshot-stream/manifesto.json
python -B engine/integration/qemu-static/measure_snapshot_stream_focus.py verify --manifest docs/auditoria/execucao/r10-snapshot-stream/foco-manifesto.json
```

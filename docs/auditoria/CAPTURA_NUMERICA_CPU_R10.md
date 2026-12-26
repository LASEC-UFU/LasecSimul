# Captura numérica de CPU/common/DWT

## Implementação

O [experimento de canal único](EXPERIMENTO_STREAM_SNAPSHOT_R10.md) reduziu
uma parte pequena do custo. Esta etapa escreve diretamente as seções
CPU common v1, ARM Cortex-M4 v22 e DWT v1. Preserva o formato público
v2/v3, os cinco segmentos, o decoder completo e os preflights existentes.
No checkpoint com SysTick ligado ao Core, todas as seções passam a ter
produtores numéricos; não se cria um canal QIO para cada seção da CPU.

O novo `arm_snapshot_numeric.inc` usa armazenamento limitado a 8 KiB,
escrita big endian e verificações de tamanho antes de publicar. A seção
ARM conserva os hooks nativos de pré/pós-save, os acessores de xPSR/FPSCR,
todos os registradores e bancos existentes, estado exclusivo, exceção,
FPU, MPU, IRQ e evento. Não substitui campos não usados pelo M4 por zeros:
seus valores reais continuam no arquivo e o decoder mantém suas recusas.

O caminho rápido ARM restringe-se ao modelo e à gramática revisados.
Outros modelos/versões, cpregs ou subseções opcionais não tratadas seguem
pelo produtor VMState anterior. Common exige a descrição original v1
sem hooks de save; DWT exige v1 sem hooks/subseções próprios. A subseção
de multiplicação/divisão do clock DWT continua representada.

A primeira guarda do protótipo exigia ausência dos timers genéricos.
O teste sintético recusou essa hipótese: os objetos existem no M4 mesmo
inativos. A implementação passou a consultar `timer_expire_time_ns`,
como o produtor nativo, preservando tanto a expiração quanto o sentinela
de inatividade. O decoder ainda rejeita os estados que já recusava.

Não foram alterados grants, captura de RAM, invalidação TB/TLB no aborto,
reserva de relógio, Scheduler ou composição de entradas futuras.

## Comparação funcional

O build privado recompilou uma unidade por variante normal/diagnóstica/
corrompida e reutilizou 721 objetos conferidos por hash. Mantiveram-se
205 exports/ordinais, imports e recursos da referência v6 reconstruída.
O comparador não está na DLL normal usada nas medições.

Passaram **470 processos funcionais** GCC/MSVC:

- 320 execuções do corpus: 292 comparações de estado/RAM e 28 guardas de
  helpers/exceções;
- 132 execuções do laço em 12/16/168 MHz, comparando toda a RAM antes e
  depois, 16 registradores + xPSR e os cinco campos do relógio;
- 18 processos de save/load público, incluindo a referência.

Em cada captura diagnóstica, o blob completo é comparado byte a byte com
o produtor anterior preservado no teste. Dois blobs corrompidos foram
recusados pelo marcador específico do comparador.

Em 146 processos que capturam estado, também passaram 16 estados sintéticos
de cada seção common/CPU/DWT: **7.008 comparações de seções**. Exercitam
registradores/bancos não zerados, flags, FPU, MPU com 8/16 regiões, power/
evento/crash/exceção, timers alocados inativos/ativos e clocks DWT com
mul/div não padrão. São cópias privadas, inclusive arrays do MPU e timers;
não são estados importados ou executados pelo guest.

Passaram ainda, por processo diagnóstico, o fallback de SError, falhas de
pré/pós-save e dois limites de buffer. Uma nova captura pelo produtor
anterior após esses testes confirmou que o estado real permaneceu igual.
Esses testes de produtor não certificam a execução da ISA ou o aceite de
estados sintéticos inválidos pelo decoder.

## Desempenho medido

Foram executadas 300 janelas não perfiladas/100 trios: referência unitária,
checkpoint v6 e candidato. Cinco repetições de quatro modos/cinco lotes,
ordem alternada/embaralhada e mesmos dados/trabalho. Outros 24 processos
perfilaram os wrappers depois do throughput. Nenhum build ou comparador
diagnóstico concorreu com essas janelas.

Prefixo + Scheduler vazio, medianas pareadas:

| Unidades/lote | Novo, µs/lote | Anterior / novo | Mínimo–máximo | Unitário / novo |
|---:|---:|---:|---:|---:|
| 1 | 25,49 | 1,699 | 1,632–1,788 | 0,03288 |
| 16 | 25,43 | 1,764 | 1,743–1,796 | 0,54542 |
| 64 | 25,25 | 1,744 | 1,634–1,759 | 2,15609 |
| 256 | 27,80 | 1,630 | 1,606–1,716 | 8,04162 |
| 1024 | 32,58 | 1,539 | 1,339–1,766 | 26,90715 |

A abertura perfilada caiu de **40,14 para 21,82 µs**, usando a mediana
das três médias do caminho Core. Lotes de 16 ainda custam aproximadamente
1,83 vez o caminho unitário. A carga é um laço sintético sem MMIO/IRQ,
com 128 KiB de RAM, orçamento por instruções e instantes já aceitos num
Scheduler vazio. Não é fator de velocidade de circuito ou ciclo físico.

## Receita e aceite restante

O perfil fechado v7 aplica um delta no produtor e adiciona o arquivo
numérico, somando 37 payloads. Sua preparação confere que expandir o
include no fonte do produto reproduz exatamente o candidato medido.
SHA-256 do perfil:
`d186668877b7fa00d27da6570514760e40be2c8fe41d89dc1be0f5ca22f253d1`.

O pacote relocável tem 1.732 arquivos e congela os cinco carregadores.
Passaram oito recusas do perfil novo, seis do perfil v6 e 14 do pacote.
Incluem corrupção do novo payload e recusa se a adição tentar substituir
um arquivo já presente no pacote-base. Nenhum controle invocou compilador.

A cópia relocada reconstruiu as **722 unidades novas, sem reutilizar
objetos**, com 2.178 dependências conferidas e configuração/geração novas.
A verificação confirmou os 37 payloads, os 205 exports/ordinais, imports
e recursos equivalentes, sem comandos privados ou comparador diagnóstico
na DLL normal. SHA-256 do provedor reconstruído:
`88bd490715d66df75213bd0481388791dc3a39de055dfb27060ac16e1ad5ac8f`.
O replay passou nos **232 processos** da DLL reconstruída: 160 do corpus
de checkpoint, 66 do laço e seis de save/load público. O runtime instalado
não foi promovido; Main/editor não foram recompostos nesta etapa.

Evidência publicada: [manifesto](execucao/r10-cpu-numeric/manifesto.json) e
[2.285 entradas textuais](execucao/r10-cpu-numeric/evidencia-texto.zip),
incluindo dez imagens completas de RAM deduplicadas por hash, estados/logs
da referência e candidatos, fontes próprios, perfil e recibos da reconstrução.
SHA-256 do ZIP:
`6e7c60d3511c3d4e24eaa09d8bf6352e0e5d7a8918c986d990045bbfcfed8877`.
Não inclui DLLs, corpos dos SDKs ou telemetria do PC.

O leitor independente reconferiu 470 comparações funcionais, 232 do replay
e 324 janelas (300 de throughput + 24 de perfil) usando só o pacote publicado.
Dois controles alteraram registrador/RAM e renovaram os fingerprints do
arquivo: ambos foram recusados na comparação semântica, preservando a
evidência aceita. Ver [resultado do leitor e controles](execucao/r10-cpu-numeric/verificacao-evidencia.json).

```powershell
python -B engine/integration/qemu-static/verify_nvic_evidence.py --manifest docs/auditoria/execucao/r10-cpu-numeric/manifesto.json
```

O nome histórico do leitor refere-se à primeira campanha que o usou;
ele confere os estados, RAM e razões pareadas desta campanha sem executar
uma DLL ou depender dos caminhos temporários originais.

IRQ100k permanece na medição anterior de aproximadamente 0,28–0,29x,
sem nova medição de firmware/circuito nesta etapa. Captura/decodificação
mais barata, reserva de entradas, aceitação temporal e lotes reais seguem
abertos, assim como os gates multiarquitetura, fatores/Livre para
FPGA/CLP/áudio/gráficos, soak/RSS, notices/distribuição e CI da auditoria.

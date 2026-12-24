# CPU e memória Xtensa sem a placa legada — R06

## Entrega

`engine/cpu/tcg/xtensa_core.c` cria um grafo próprio com CPU, raiz privada
de memória de 32 bits e relógio. A seleção pública finita `esp32-lx6` ou
`esp32s3-lx7` resolve para o tipo nativo correspondente. O grafo não instancia
a placa/SoC ESP32 antiga, não carrega ROM e não acrescenta periféricos ou
alias do espaço global. O tradutor TCG e os helpers arquiteturais são preservados.

O bootstrap admite até dois núcleos do mesmo modelo e frequência, com IDs
0/1 distintos. Configuração é validada antes de alocar a CPU; modelo, clock,
ID e runtime incompatíveis são recusados. A construção exige TCG preciso,
sem replay, BQL e owners estacionados. Clocks independentes e inclusão de
CPU durante execução não são suportados por este perfil.

No LX7, a nova camada aloca e zera o estado extra `CPUXtensaEsp32s3State`,
alinhado em 16 bytes e separado por núcleo. Antes essa responsabilidade
estava na placa S3 legada, fora da classe de CPU. A campanha executa
`ee.zero.accx` real: zera ACCX e preserva um registrador Q preenchido pelo teste.
Isso valida uma instrução que usa o estado extra; não valida toda a extensão TIE.

## Evidência executada

[Manifesto, comandos e logs](execucao/r06-xtensa-grafo/manifesto.json).

| Campanha | Casos normais | Controles negativos | Escopo |
|---|---:|---:|---|
| Grafo próprio | 12 | 6 | LX6/LX7 × núcleo selecionado 0/1 × 12/160/240 MHz |
| Referência com placa legada | 4 | 6 | LX6/LX7 × núcleo selecionado 0/1, regressão da primitiva |

Cada processo de grafo próprio cria dois núcleos. Somente o selecionado
executa o programa; o outro permanece em RUNSTALL e seu PC é conferido.
Há duas memórias privadas no mesmo endereço, com valores diferentes, e
uma RAM compartilhada por aliases privados, escrita/lida nos dois sentidos
pelas APIs nativas de memória. O espaço global permanece sem sub-regiões.
Isso demonstra os mapas construídos; não constitui execução simultânea
nem um mapa completo de IRAM/DRAM/Flash/cache do chip.

O programa próprio conserva os dez orçamentos e os oráculos C/Python da
[primitiva anterior](XTENSA_EXECUCAO_R06.md). As doze comparações com os
quatro casos legados conservam as linhas PC/A2 e os ciclos MMIO
201376, 201378, 201384, 201386. O maior orçamento efetivamente concedido
e consumido é 70.001. Não se deriva throughput do tempo total dos processos.

Além de breakpoint, passo único, contexto inválido e saída por outra thread,
o runner ganhou uma operação de IRQ externa. A linha é um índice de
`config.extint[]`, não uma fonte da matriz de periféricos do ESP32. A operação
exige owner/BQL entre fatias e recusa índice/contexto inválido antes de alterar
o estado. O teste liga a linha externa 0, de nível 1, após WAITI: o núcleo
acorda, entra no vetor de kernel e executa uma instrução do handler. EPC1
retém o PC seguinte ao WAITI. A desativação da linha limpa o nível pendente.
Não se ensaiam nesta campanha matriz de interrupções, prioridades concorrentes,
IRQ intercore, temporizadores CCOMPARE, retorno completo de ISR ou latência física.

Por processo do grafo próprio, LX6 consome 201.389 unidades do icount;
LX7 consome 201.390, incluindo a instrução TIE. Na regressão legada são
201.388 e 201.389, respectivamente, sem o novo cenário de wakeup.
As três frequências foram configuradas no relógio nativo e conferidas nos
dois núcleos. Não há troca de frequência durante execução nem comprovação
de CCOUNT/fase racional neste ensaio.

## Propriedade e falhas

A CPU recebe reset arquitetural depois do realize e antes de ser publicada.
O primeiro fixture omitia esse passo, pois a placa antiga o fazia em seu
callback de reset. O processo de ensaio ficou em estado inicial inválido,
registrou `unknown exception_index: 0` e atingiu o timeout de 30 segundos.
O log fica classificado como diagnóstico, fora do aceite. A correção é no
bootstrap próprio; os binários e objetos de referência foram preservados.

Grafos frescos podem ser descartados quando não possuem CPU, mapas ou
referências externas. Duplicidade de nome, quatro configurações inválidas,
referência externa e descarte fresco são ensaiados. No segundo núcleo,
ID duplicado, modelo misto e clock diferente são recusados antes de realize.
Descarte após tentativa de realize é recusado e mantém o grafo vivo.

**Na campanha inicial desta página, o grafo realizado fica fixado até terminar o processo.** CPU, address
spaces principal/ER, IRQs, timers CCOMPARE, links de relógio e estado TIE
precisam de protocolo de quiescência/retirada antes de permitir close/restart,
unload ou liberar backing. Uma falha nativa também retém sua reserva/grafo.
Não se anuncia teardown ou recuperação que ainda não foram implementados.

A continuação [retirada dos grafos](RETIRADA_XTENSA_R06.md) acrescenta um
perfil opt-in com quiescência, join e liberação dos recursos de CPU/grafo.
Seus resultados são de outra campanha e não comprovam restart/unload do
runtime global ou provider checked/Core.

## Reprodução

```powershell
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain C:/SourceCode/esp-idf-tools/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin --owned-core --output <pasta-nova>
```

Sem `--owned-core`, o script executa a regressão com as placas legadas.
O build do grafo compila seis unidades sequencialmente e liga um executável
privado com objetos nativos existentes. Não executa Ninja/CMake no build
de referência. Hashes de 698 arquivos de referência são conferidos antes
e depois de cada campanha, juntamente com os inputs e dependências novas.
Somente texto/JSON é arquivado; não há ROMs, binários ou logs privados do PC.

## Pendências para o objetivo integral

R06 continua parcial. Faltam retirar os recursos nativos com segurança,
ligar o owner/runtime à API checked e ao Core, criar descritores/modelos e
loader Xtensa próprios, boot/ROM/Flash/cache/aliases reais, periféricos e
corpus ESP-IDF para os dois chips. Também faltam execução dos dois núcleos
com tempo e memória compartilhada determinísticos, observabilidade ampliada,
precisão física e desempenho sustentado. A futura integração deve obedecer
ao controle global 1x–3x/Livre e às fronteiras temporais de FPGA/CLP/gráficos.

O executável de ensaio ainda liga objetos genéricos da referência. Esta
entrega não demonstra redução do binário, independência de QEMU/GPL,
rebuild/distribuição limpa, clocks independentes ou conclusão da auditoria.

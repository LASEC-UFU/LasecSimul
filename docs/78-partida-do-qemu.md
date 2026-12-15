# 78 — Partida do QEMU: medição, causas e correções (2026-12-15)

Escrito para quem mantém o Core, a extensão e o QEMU do LasecSimul.

## 1. Resumo

Na v0.0.132, o prazo para o QEMU ficar pronto passou de 5 s para 30 s também no VNEXT_B, o transporte de todas as
simulações. A mudança veio de testes em que o READY não chegava em 5 s. Medimos a partida e achamos duas causas.
Nenhuma das duas era lentidão do QEMU.

| Causa | Efeito | Correção |
|---|---|---|
| Duas partidas com a mesma sessão, MCU e execução recebiam os **mesmos** objetos do Windows | Uma apagava o READY da outra, e o Core esperava o prazo inteiro com o QEMU vivo e calado | Nomes únicos por processo e partida; um nome que já existe é recusado |
| Na primeira partida depois de instalar ou atualizar, o antivírus examina o executável e as DLLs | 2,1 s a mais aqui, bem mais num notebook lento, pagos no Run | A extensão abre o emulador uma vez quando o projeto abre |

O prazo de 30 s continua como rede de segurança para máquinas muito lentas. Um QEMU saudável fica pronto em
~0,14 s, e um QEMU que morre é avisado na hora, sem esperar prazo nenhum.

## 2. Quanto a partida leva

Medido neste servidor (Windows Server 2025, Defender ligado), com o QEMU publicado e com um QEMU de rascunho que
anotava o tempo de cada fase:

| Medida | Partidas | Mediana | p99 | Máximo |
|---|---|---|---|---|
| Até o laço principal responder (`scripts/measure-qemu-start.mjs`) | 300 | 144 ms | 197 ms | 207 ms |
| Até o READY do VNEXT_B, no teste real do handshake (60 rodadas) | 671 | 136 ms | 253 ms | 568 ms |

As fases de uma partida típica, contadas da criação do processo:

| Fase | Tempo |
|---|---|
| Carregar o executável e as DLLs, até o `main` | ~45 ms |
| Abrir o mapeamento e as campainhas do VNEXT_B | < 1 ms |
| Opções e aceleradores | ~13 ms |
| Montar a máquina (ROMs, periféricos) | ~65–80 ms |
| READY publicado | ~135 ms |

Nenhuma das 671 partidas passou de 0,6 s. Os tempos de cada fase saíram de marcas temporárias no QEMU (um
`fprintf` com o tempo desde a criação do processo); elas não ficaram no código.

## 3. Causa 1: nomes iguais, objetos compartilhados

No Windows, o mapeamento e as duas campainhas (Events) do VNEXT_B têm nome, e nomes valem para a máquina toda. O
nome era `LasecSimul-vnextb-<sessão>-<MCU>-<execução>`. `CreateFileMapping` e `CreateEvent` com um nome que já
existe **não falham**: devolvem o objeto do outro processo.

O teste do handshake usa sessão, MCU e execução fixos. Duas cópias dele ao mesmo tempo (o aceite e uma repetição
manual, ou duas sessões no mesmo computador) usavam o mesmo mapeamento. Uma reconstruía o contêiner da outra, e o
READY já publicado sumia. O sintoma era exatamente o visto: QEMU vivo, sem nenhuma mensagem, e o prazo estourado.

Reproduzido: duas cópias do teste antigo ao mesmo tempo falharam nas 6 rodadas; sozinho, passa. Com a correção, as
duas cópias passaram nas 6 rodadas.

**Correção** ([VnextBAttachment.cpp](../core/src/mcu/qemu/VnextBAttachment.cpp),
[HostEvent.cpp](../core/src/mcu/qemu/HostEvent.cpp)):

- O nome leva também o PID do Core e um contador do processo.
- Um mapeamento ou Event cujo nome já existe é recusado (`ERROR_ALREADY_EXISTS`), e a partida tenta o próximo
  número.
- No Linux nada muda: mapeamento e campainhas não têm nome (memfd e eventfd herdados).

O caso `SAME_IDS_SEPARATE_OBJECTS` do `vnext_b_attachment_test` põe duas partidas com os mesmos ids lado a lado.
No código antigo ele falha ("names shared").

Em produção, a sessão e a execução já variavam a cada Run, então a colisão era improvável. Ela continuava possível
com um QEMU antigo ainda vivo.

## 4. Causa 2: o antivírus na primeira partida

Uma cópia nova do QEMU e das DLLs (arquivos que o Defender nunca viu) levou **2,1 s** na primeira partida. A segunda
cópia levou 0,43 s, e as partidas seguintes, ~0,14 s. Num notebook de aluno, com disco lento, essa primeira partida
passa de 5 s. Era o caso do relato de outubro que levou o prazo do caminho antigo a 30 s.

**Correção** ([mcuCommands.ts](../extension/src/mcu/mcuCommands.ts), `warmMcuRuntimes`): quando um projeto abre, a
extensão roda o emulador de cada MCU do projeto com `--version`, em segundo plano e com prioridade baixa. O
`--version` carrega o executável e as DLLs e sai, sem montar máquina. Assim o exame do antivírus acontece enquanto o
aluno olha o circuito, e não no Run.

- Cada emulador é aberto uma vez por sessão do VS Code. Projeto sem MCU não abre nada.
- O emulador vem do adaptador do MCU (`mcuRuntime`), então o STM32 e o AVR entram sem mudança.
- O log de simulação mostra "Emulador preparado para o Run em N ms". Num PC do laboratório, esse número diz quanto o
  antivírus custa ali.

## 5. O prazo de 30 s

O prazo só conta quando o QEMU está vivo e ainda não respondeu. Ele não atrasa uma partida normal. Os 30 s ficam
para a máquina muito lenta que, mesmo com o aquecimento, demora no primeiro Run. Com 5 s, nesse caso, o ESP32 não
partia.

`LASECSIMUL_QEMU_HANDSHAKE_TIMEOUT_MS` muda o prazo, entre 1 s e 600 s.

## 6. Rádio do Wi-Fi no relógio da placa

O modelo do rádio (`hw/misc/esp32_wifi_ap.c`) enviava beacons e entregava quadros à placa pelo relógio do PC
(`QEMU_CLOCK_REALTIME`). Com a placa mais lenta que o PC, ou parada pelo lockstep ou por um depurador, um beacon ou
uma resposta de probe chegava e passava sem a placa ter rodado. A varredura podia perder a rede.

Agora seguem o relógio da placa (`QEMU_CLOCK_VIRTUAL`, pela constante `ESP32_WIFI_CLOCK` em `esp32_wlan.h`):

- o intervalo entre beacons (500 ms);
- a fila de quadros entregues à placa (5 ms entre quadros): respostas de probe, autenticação, associação e o tráfego
  que vem da rede;
- os carimbos de tempo do TSF nos beacons e da recepção de cada quadro. Eles precisam concordar com o intervalo dos
  beacons, senão o driver erra a hora do próximo beacon no modo de economia de energia.

A espera pelo ACK de outra placa (10 ms) fica no relógio do PC: esse ACK vem do QEMU da outra placa, pelo host, e não
desta placa.

O comentário que dizia "50 ms entre beacons" estava errado; o valor sempre foi 500 ms.

**Testado** com `mcu_firmware_openeth_network_test` e o firmware `guest_wifi` (varredura, DHCP, DNS e HTTP), 5 rodadas
em cada situação:

| Situação | QEMU publicado | QEMU novo |
|---|---|---|
| Servidor livre | — | 5 de 5 |
| 48 threads ocupando a CPU | 5 de 5 | 5 de 5 |
| Teste preso a 2 núcleos, com as 48 threads | 5 de 5 | 5 de 5 |

A perda da varredura que apareceu uma vez na CI do Linux (Ubuntu 24.04, `SCAN=FAIL`, passou ao repetir) **não se
reproduziu aqui**, nem com o QEMU publicado. A mudança segue o modelo: o rádio faz parte do mundo da placa. Os
testes mostram que ela não piorou nada; não mostram a falha antiga sumindo.

O aceite completo (`qemu.py test`) passou com o QEMU novo, e a velocidade das 12 aulas de referência ficou igual:
novo sobre anterior, 0,964 numa volta e 1,048 na outra (1,005 nas duas).

## 7. Como medir de novo

- **Partida:** `node scripts/measure-qemu-start.mjs --qemu <executável> --runs 50`. Para a partida fria, copie o
  executável, as DLLs e a pasta `esp32` para uma pasta nova e meça com `--runs 3`.
- **Colisão:** rode duas cópias do `vnext_b_attachment_test` ao mesmo tempo.
- **Rádio:** `mcu_firmware_openeth_network_test` com `LASECSIMUL_TEST_WIFI_FIRMWARE` apontando para o `merged.bin`
  de `vnext_prototype/guest_wifi`. Para simular uma máquina lenta, prenda o teste a 2 núcleos
  (`start /affinity 3 /b /wait ...`).

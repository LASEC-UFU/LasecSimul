# Auditoria das issues do QEMU para o STM32F405

O que o tracker do QEMU, as séries enviadas ao upstream e os forks com STM32 dizem de defeitos que podem existir na
máquina `stm32f405-simul` do LasecSimul; o que se fez com cada um, e com os defeitos achados aqui durante a integração.
Acompanha [79-stm32f405.md](79-stm32f405.md).

## 1. Escopo, base e data de corte

- **Base:** QEMU 9.2.2 do fork da Espressif (ramo `lasec-esp` do LasecSimul), de dezembro de 2024. Uma correção do
  upstream anterior a ela está na base; uma posterior só entra por cherry-pick.
- **Chip e máquina:** STM32F405RG (Cortex-M4F, FPv4-SP, PMSAv7 com 8 regiões, um núcleo), máquina `stm32f405-simul`,
  derivada da `olimex-stm32-h405`.
- **Primeira consulta:** todas as 4.894 issues do projeto `qemu-project/qemu` no GitLab, com as discussões das 1.158
  marcadas ARM, serial, MMIO, icount, GDB, semihosting ou softfloat, em 2026-12-15 (última atualização vista: 15:43 UTC).
- **Consulta repetida no fim (corte):** 2026-12-15, ~22h UTC, `updated_after=2026-12-15T00:00Z`: 25 issues
  atualizadas, nenhuma de STM32 nem de Cortex-M (as que casaram com o filtro são de RISC-V e CXL).

## 2. Fontes consultadas

| Fonte | Consulta | Resultado |
|---|---|---|
| GitLab `qemu-project/qemu`, issues | todas, abertas e fechadas; texto e rótulos com stm32, netduino, olimex, b-l475e, cortex-m, armv7m, nvic, systick, wfi, exti, bit-band, semihosting, M-profile | 14 de STM32, 61 de Cortex-M; mais 2 de WFE (4660, 4938) |
| GitLab, discussões das issues | notas de sistema `mentioned in commit` e `closed with commit` | o commit de cada correção, e se ele é anterior à base |
| Patchew e lore (qemu-devel, qemu-arm) | séries com stm32 no assunto | 5 séries não integradas (seção 6) |
| Commits do upstream | `hw/arm/stm32*`, `hw/*/stm32*`, `target/arm/*` desde a 9.2 | 12 cherry-picks e 3 descartados (seção 5) |
| Forks com STM32 no GitHub | issues e PRs de 9 repositórios | seção 7 |
| `espressif/qemu` no GitHub (a origem da base) | busca por stm32 e cortex-m | 1 resultado, #108 (pedido de GPIO para um processo externo; não é STM32) |
| QEMU do LasecSimul | não há fork público: os patches ficam em `devices/qemu-esp32` | os defeitos achados aqui estão na seção 4 |

## 3. Classificação

| Classificação | STM32 | Cortex-M | Total |
|---|---|---|---|
| Aplicável e corrigido localmente | 4 | 1 | 5 |
| Já corrigido na base utilizada, com verificação | 5 | 9 | 14 |
| Duplicado | 0 | 2 | 2 |
| Não aplicável, com justificativa técnica verificável | 5 | 51 | 56 |
| Não confirmado, investigação pendente | 0 | 0 | 0 |
| Bloqueado por dependência externa | 0 | 0 | 0 |
| **Total** | **14** | **63** | **77** |

"Não aplicável" só quando o código ou a situação do relato não existe na máquina do Lasec, e o motivo se confere
(o mapa do chip, a linha de comando, o perfil da arquitetura). Não foi usado por falta de reprodução. Nenhuma issue
ficou "não confirmada" nem "bloqueada". Defeitos achados aqui, que não estão no tracker, ficam na seção 4.

## 3a. Issues por grupo

### Issues de STM32

| Issue | Assunto | Upstream | Máquina / parte | Correção upstream | Classificação | Evidência, teste ou justificativa |
|---|---|---|---|---|---|---|
| [603](https://gitlab.com/qemu-project/qemu/-/issues/603) | mps2-an386 ausente no 6.0 | fechada 2021-09 | mps2-an386 | máquina criada no 6.1 | Não aplicável, com justificativa técnica verificável | Não é STM32: a busca casou com a lista de máquinas do relato. A máquina existe na base 9.2.2 (`-M help`). |
| [803](https://gitlab.com/qemu-project/qemu/-/issues/803) | savevm falha numa asserção (armv7m) | fechada 2022-01 | mps2-an385, vmstate do armv7m | 62a4d87d2e4a (2022, na base) | Já corrigido na base utilizada, com verificação | Salvar e restaurar a `stm32f405-simul` no meio do autoteste: `migrate file:` e `-incoming file:`; o firmware continuou do mesmo caractere da serial. Para isso foi preciso corrigir um defeito do Windows achado aqui (L-42). |
| [1148](https://gitlab.com/qemu-project/qemu/-/issues/1148) | SPI NOR octal | aberta | m25p80, OCTOSPI | — | Não aplicável, com justificativa técnica verificável | Pedido de recurso. O F405 não tem QUADSPI nem OCTOSPI (RM0090, mapa de memória). |
| [1740](https://gitlab.com/qemu-project/qemu/-/issues/1740) | abort ao levantar exceção no Cortex-M | fechada 2023-06 | stm32vldiscovery, núcleo | correção do 8.1 (na base) | Já corrigido na base utilizada, com verificação | O mesmo desvio para 0xDEADBEEF do relato vira MemManage com IACCVIOL: teste `falhas` (endereco=1) do autoteste. |
| [1775](https://gitlab.com/qemu-project/qemu/-/issues/1775) | abort num BKPT do Cortex-M | fechada 2023-07 | stm32vldiscovery, núcleo | 5d78893f39ca (2023, na base) | Já corrigido na base utilizada, com verificação | BKPT sem depurador vira HardFault (teste `hardfault`). Faltavam HFSR.DEBUGEVT e DFSR.BKPT, corrigidos aqui (L-39). |
| [2210](https://gitlab.com/qemu-project/qemu/-/issues/2210) | aviso de compilação em contrib/plugins | fechada 2024-03 | plugins TCG | d5866a7a4e5a (2024, na base) | Já corrigido na base utilizada, com verificação | A linha corrigida está na base: `contrib/plugins/execlog.c:358` com o `(gpointer)`. Não é defeito de execução. |
| [2356](https://gitlab.com/qemu-project/qemu/-/issues/2356) | asserção no RCC do STM32L4x5 | fechada 2024-08 | b-l475e-iot01a, RCC | 20516e8d0e07 (2024, na base) | Já corrigido na base utilizada, com verificação | O F405 usa outro RCC (o nosso). A mesma entrada (`writeq` de 0xFFFFFFFF em CFGR) e as dos 36 outros periféricos estão em `stm32-qtest /stm32/registers/*`: nenhuma queda. |
| [2478](https://gitlab.com/qemu-project/qemu/-/issues/2478) | RCC do STM32F1 não emulado | aberta | stm32vldiscovery, RCC | — | Aplicável e corrigido localmente | Também na F405 da base o RCC era um dispositivo não implementado: o HAL esperava HSERDY/PLLRDY para sempre. Modelo de RCC com árvore de relógios e flags de pronto (L-1, L-2); testes `relogio_hsi`, `relogio_pll`, `systick`. |
| [2525](https://gitlab.com/qemu-project/qemu/-/issues/2525) | bFLT no linux-user | fechada 2024-10 | qemu-arm (linux-user) | a9ee641bd46f | Não aplicável, com justificativa técnica verificável | O Lasec só compila o `qemu-system-*`; não há linux-user no pacote. |
| [2540](https://gitlab.com/qemu-project/qemu/-/issues/2540) | USART do L475 não funciona | fechada 2024-09 | b-l475e-iot01a, USART | 6cce0dcc6f7a (2024, na base) | Não aplicável, com justificativa técnica verificável | O F405 não instancia o `stm32l4x5_usart` (usa `stm32f2xx_usart`, ampliado aqui). As USARTs do F405 passam em `uart_*` com tempo de quadro. |
| [2697](https://gitlab.com/qemu-project/qemu/-/issues/2697) | GDB sem acesso à memória com o MPU do armv7m | fechada 2026-05 | stm32vldiscovery, MPU/gdbstub | série de 2026 até 1ae8e5b0f1a4 (depois da base) | Aplicável e corrigido localmente | Reproduzido na `stm32f405-simul`: região de 32 bytes sem acesso em 0x08000000, `x/2xw 0x08000040` dava "Cannot access memory". Correção local na tradução de depuração do PMSA (L-44); teste `scripts/test-stm32-gdb.mjs`. |
| [2734](https://gitlab.com/qemu-project/qemu/-/issues/2734) | máquinas M abortam com "Lockup: can't escalate" | fechada 2025-02, sem commit | netduino2, olimex-stm32-h405 e outras | — | Aplicável e corrigido localmente | O Lockup do Cortex-M derrubava o QEMU inteiro (e a simulação). Agora o núcleo trava, o QEMU segue e só um reset o tira dali (L-37). Teste: a placa sem firmware relata o Lockup e fica `running`; `lockup` e `NRST` no teste de placa. |
| [2942](https://gitlab.com/qemu-project/qemu/-/issues/2942) | asserção do TCG com ISB/SB num bloco IT | fechada 2025-05 | stm32vldiscovery, decodificador Thumb | 8ed7c0b6488a (depois da base) | Aplicável e corrigido localmente | Cherry-pick do 8ed7c0b6488a. Teste `instrucoes` (isb_no_it=1). |
| [4389](https://gitlab.com/qemu-project/qemu/-/issues/4389) | USART do L4x5 recebe 1 byte/s por TCP | fechada 2026-09 | b-l475e-iot01a, USART | 03e7b6262e9c | Não aplicável, com justificativa técnica verificável | Não é o modelo do F405. O `stm32f2xx_usart` já chama `qemu_chr_fe_accept_input()` na leitura do DR (linhas 239 e 249); no Lasec a recepção vem do circuito, não de um chardev. |

### Issues de Cortex-M e do núcleo ARM M

| Issue | Assunto | Upstream | Máquina / parte | Correção upstream | Classificação | Evidência, teste ou justificativa |
|---|---|---|---|---|---|---|
| [61](https://gitlab.com/qemu-project/qemu/-/issues/61) | segfault em SYS_HEAPINFO (semihosting) | fechada 2022-03 | microbit, semihosting | na base | Não aplicável, com justificativa técnica verificável | Semihosting desligado no Lasec (argv sem `-semihosting`): o BKPT 0xAB vira HardFault, como no chip sem depurador (teste `hardfault`). Se o semihosting for ligado, rever: 61, 1280, 1963, 3292, 714, 729. |
| [105](https://gitlab.com/qemu-project/qemu/-/issues/105) | GDB trava num passo sobre instrução inválida | fechada 2021-11 | gdbstub ARM | na base | Já corrigido na base utilizada, com verificação | `scripts/test-stm32-gdb.mjs`: `stepi` num UDF devolve o controle já no HardFault (IPSR=3). |
| [613](https://gitlab.com/qemu-project/qemu/-/issues/613) | instruções LOB do M55 | fechada 2021-09 | v8.1-M | b62ceeaf8096 | Não aplicável, com justificativa técnica verificável | O M4 não tem LOB. |
| [636](https://gitlab.com/qemu-project/qemu/-/issues/636) | raspi2 sem desligamento | fechada 2022-11 | raspi2 | cc45d25c65cf | Não aplicável, com justificativa técnica verificável | Outra máquina. |
| [714](https://gitlab.com/qemu-project/qemu/-/issues/714) | argumentos do semihosting no linux-user | fechada 2022-05 | linux-user | 60f1c8017a2b | Não aplicável, com justificativa técnica verificável | Linux-user e semihosting. |
| [729](https://gitlab.com/qemu-project/qemu/-/issues/729) | variáveis de ambiente no semihosting | fechada 2022-03 | linux-user | — | Não aplicável, com justificativa técnica verificável | Linux-user e semihosting. |
| [811](https://gitlab.com/qemu-project/qemu/-/issues/811) | trocar qemu_irq_split pelo TYPE_SPLIT_IRQ | fechada 2022-04 | limpeza de código | 0ebfc997d29c | Não aplicável, com justificativa técnica verificável | Sem efeito de comportamento. |
| [876](https://gitlab.com/qemu-project/qemu/-/issues/876) | snek-arm falha num host s390x | fechada 2022-03 | host s390x | 8929906e212c | Não aplicável, com justificativa técnica verificável | Host s390x. |
| [1000](https://gitlab.com/qemu-project/qemu/-/issues/1000) | núcleos diferentes numa máquina | fechada 2022-04 | pergunta | — | Não aplicável, com justificativa técnica verificável | Pergunta sobre máquinas heterogêneas; o F405 tem um núcleo. |
| [1122](https://gitlab.com/qemu-project/qemu/-/issues/1122) | bits de prioridade do NVIC fixos | fechada 2024-01 | NVIC | na base | Já corrigido na base utilizada, com verificação | O F405 lê 4 bits (0xFF vira 0xF0): teste `nvic_prioridade`. |
| [1154](https://gitlab.com/qemu-project/qemu/-/issues/1154) | helpers do M-profile sem checagem de alinhamento | fechada 2025-07 | m_helper/mve_helper | depois da base | Não aplicável, com justificativa técnica verificável | No Cortex-M4 os helpers que acessam memória só usam endereços alinhados por construção (o salvamento preguiçoso da FPU usa FPCAR, alinhado a 8; o empilhamento usa SP alinhado a 4); MVE e VLLDM são do v8-M. Os acessos do programa (LDRD, LDM, LDREX, VLDR) são checados pelo TCG: teste `acesso_desalinhado`. |
| [1244](https://gitlab.com/qemu-project/qemu/-/issues/1244) | aviso do ld no macOS | fechada 2023-09 | host macOS | — | Não aplicável, com justificativa técnica verificável | Host macOS; o Lasec compila no Windows e no Linux. |
| [1280](https://gitlab.com/qemu-project/qemu/-/issues/1280) | M55 não sobe no 7.1 (semihosting) | fechada 2022-11 | M55, semihosting | — | Não aplicável, com justificativa técnica verificável | Cortex-M55 e semihosting (ver 61). |
| [1297](https://gitlab.com/qemu-project/qemu/-/issues/1297) | Lockup: can't escalate 3 to HardFault | fechada 2022-11 (inválida) | mps2-an521 sem firmware | — | Duplicado | Mesma causa da 2734 (o Lockup abortava o QEMU). |
| [1316](https://gitlab.com/qemu-project/qemu/-/issues/1316) | caminho AF_UNIX longo no macOS | aberta | testes avocado, macOS | — | Não aplicável, com justificativa técnica verificável | Host macOS e testes do upstream que o Lasec não roda. |
| [1421](https://gitlab.com/qemu-project/qemu/-/issues/1421) | leitura do GDB falha no M33 | fechada 2023-03 | mps2-an505, TrustZone | 9094f9551df8 (na base) | Não aplicável, com justificativa técnica verificável | Segurança do v8-M; o Cortex-M4 não tem TrustZone. As leituras do GDB no M4 estão em `test-stm32-gdb.mjs`. |
| [1488](https://gitlab.com/qemu-project/qemu/-/issues/1488) | memória inacessível ao GDB no mps3-an547 | fechada 2023-04 | M55, PMSAv8, gdbstub | na base | Já corrigido na base utilizada, com verificação | O mesmo tipo de defeito no PMSAv7 do M4 era a 2697 (corrigida aqui); leituras da flash e da SRAM com o MPU ligado: `test-stm32-gdb.mjs`. |
| [1575](https://gitlab.com/qemu-project/qemu/-/issues/1575) | máquina heterogênea com vários mapas | fechada 2023-04 | pergunta | — | Não aplicável, com justificativa técnica verificável | Pergunta; o F405 tem um núcleo e um mapa. |
| [1590](https://gitlab.com/qemu-project/qemu/-/issues/1590) | depuração do v8-M seguro regrediu | fechada 2023-04 | mps2-an505, TrustZone | na base | Não aplicável, com justificativa técnica verificável | Segurança do v8-M; o M4 não tem. |
| [1604](https://gitlab.com/qemu-project/qemu/-/issues/1604) | ROM errada com dois firmwares para duas CPUs | aberta | máquina de 2 CPUs | — | Não aplicável, com justificativa técnica verificável | O F405 tem uma CPU e um firmware. |
| [1658](https://gitlab.com/qemu-project/qemu/-/issues/1658) | asserção !ARM_FEATURE_M no TF-M | fechada 2023-05 | mps2-an521, M33 | d7fe699be54b (na base) | Já corrigido na base utilizada, com verificação | As entradas e saídas de exceção do M4 (falhas, HardFault, preguiça da FPU, PendSV) rodam sem asserção: `falhas`, `hardfault`, `fpu_na_interrupcao`, `troca_de_tarefas`. |
| [1697](https://gitlab.com/qemu-project/qemu/-/issues/1697) | qemu-arm com M55 (linux-user) | fechada 2023-08 | linux-user | — | Não aplicável, com justificativa técnica verificável | Linux-user não é compilado. |
| [1755](https://gitlab.com/qemu-project/qemu/-/issues/1755) | qemu-arm com binário Cortex-M (linux-user) | fechada 2023-07 | linux-user | d713cf4d6c71 | Não aplicável, com justificativa técnica verificável | Linux-user não é compilado. |
| [1772](https://gitlab.com/qemu-project/qemu/-/issues/1772) | AN521 com o número errado de regiões do MPU | fechada 2023-08 | mps2-an521 | e73b8bb8a3e9 | Não aplicável, com justificativa técnica verificável | Configuração da placa mps2. O F405 tem 8 regiões: `mpu` confere MPU_TYPE=0x800. |
| [1788](https://gitlab.com/qemu-project/qemu/-/issues/1788) | arredondamento de ponto flutuante no M55 | fechada 2023-08 | M55 MVE | na base | Já corrigido na base utilizada, com verificação | Arredondamento ao par, para cima, para baixo e para zero no VCVTR: `fpu_arredondamento`. |
| [1799](https://gitlab.com/qemu-project/qemu/-/issues/1799) | POP (LDMIA) com um registrador | fechada 2023-10 | decodificador T32 | na base | Já corrigido na base utilizada, com verificação | `instrucoes` (ldm_de_um=77). |
| [1802](https://gitlab.com/qemu-project/qemu/-/issues/1802) | porta COM do Windows sem pausa no polling | fechada 2026-04 | chardev Windows | 7437b3eab6af (depois da base) | Não aplicável, com justificativa técnica verificável | O Lasec não cria chardev de porta COM no QEMU (`-nodefaults`, a serial vai pelo circuito; as portas virtuais são do Core com o com0com). |
| [1890](https://gitlab.com/qemu-project/qemu/-/issues/1890) | qemu-arm 8.1 "Error mapping file" | fechada 2026-07 | linux-user | 3452cbd09f0d | Não aplicável, com justificativa técnica verificável | Linux-user não é compilado. |
| [1963](https://gitlab.com/qemu-project/qemu/-/issues/1963) | semihosting não vê EOF da entrada | fechada 2026-06 | semihosting | — | Não aplicável, com justificativa técnica verificável | Semihosting desligado (ver 61). |
| [1996](https://gitlab.com/qemu-project/qemu/-/issues/1996) | configure no macOS | fechada 2023-11 | host macOS | — | Não aplicável, com justificativa técnica verificável | Host macOS. |
| [2135](https://gitlab.com/qemu-project/qemu/-/issues/2135) | limite da bootram do mps3-an547 | fechada 2024-01 | mps3-an547 | — | Não aplicável, com justificativa técnica verificável | Mapa de outra placa; o F405 carrega 1 MB de flash. |
| [2155](https://gitlab.com/qemu-project/qemu/-/issues/2155) | loadvm aborta (ARM_FEATURE_M) | fechada 2024-02 | mps2-an385, M3 | ac1d88e9e7ca (na base) | Já corrigido na base utilizada, com verificação | Estado restaurado com `-incoming file:` na `stm32f405-simul` e o firmware seguiu (ver 803). |
| [2307](https://gitlab.com/qemu-project/qemu/-/issues/2307) | nomes de porta COM do Windows | aberta | chardev Windows | — | Não aplicável, com justificativa técnica verificável | Ver 1802: o Lasec não usa chardev COM no QEMU. |
| [2308](https://gitlab.com/qemu-project/qemu/-/issues/2308) | diálogo de configuração da porta COM | aberta | chardev Windows | — | Não aplicável, com justificativa técnica verificável | Ver 1802. |
| [2326](https://gitlab.com/qemu-project/qemu/-/issues/2326) | regressão de alinhamento no 9.0 | fechada 2024-08 | vexpress-a9 (A-profile) | 4c2c04746932 (na base) | Já corrigido na base utilizada, com verificação | LDR/STR desalinhados permitidos e LDRD/LDM/LDREX/VLDR recusados com UNALIGNED, e o trap de CCR.UNALIGN_TRP: `acesso_desalinhado`. |
| [2376](https://gitlab.com/qemu-project/qemu/-/issues/2376) | VCMLA muda outro registrador | fechada 2024-07 | NEON v8.3 | 76bccf3cb9d9 | Não aplicável, com justificativa técnica verificável | O M4 (FPv4-SP) não tem SIMD avançado: a instrução é indefinida nele. |
| [2542](https://gitlab.com/qemu-project/qemu/-/issues/2542) | falhas do picolibc desde 59754f85ed35 | fechada 2024-08 | cortex-a8 | na base (9.1) | Já corrigido na base utilizada, com verificação | A base tem a regressão e a correção. O autoteste do M4 (newlib-nano com printf, FPU, loads e stores) passa inteiro. |
| [2554](https://gitlab.com/qemu-project/qemu/-/issues/2554) | desvio na tabela de vetores Thumb-2 | fechada 2024-09 | A-profile | — | Não aplicável, com justificativa técnica verificável | No M-profile a tabela de vetores tem endereços, não instruções. |
| [2896](https://gitlab.com/qemu-project/qemu/-/issues/2896) | MPU do Cortex-R5F | fechada 2025-04 | Cortex-R | — | Não aplicável, com justificativa técnica verificável | Outro perfil. |
| [2990](https://gitlab.com/qemu-project/qemu/-/issues/2990) | boot por USB repassado | aberta | USB host x86 | — | Não aplicável, com justificativa técnica verificável | Repasse de USB do host; não existe no Lasec. |
| [3125](https://gitlab.com/qemu-project/qemu/-/issues/3125) | suporte ao RP2350 | aberta | pedido de recurso | — | Não aplicável, com justificativa técnica verificável | Outro chip. |
| [3189](https://gitlab.com/qemu-project/qemu/-/issues/3189) | asserção no usb-host | fechada 2026-12 | USB host | fb0331402b13 | Não aplicável, com justificativa técnica verificável | Repasse de USB do host; não existe no Lasec. |
| [3203](https://gitlab.com/qemu-project/qemu/-/issues/3203) | estouro de pilha no DMA PL080 | fechada 2026-03 | PL080 | 37c9f6fce5c5 | Não aplicável, com justificativa técnica verificável | O F405 não tem PL080. O mesmo tipo (largura de DMA fora do buffer) foi procurado no DMA do F405 por `stm32-qtest /stm32/registers/dma1|dma2`. |
| [3209](https://gitlab.com/qemu-project/qemu/-/issues/3209) | bit reservado do RLAR do MPU | fechada 2026-03 | PMSAv8 | — | Não aplicável, com justificativa técnica verificável | O M4 tem PMSAv7, sem RLAR. |
| [3244](https://gitlab.com/qemu-project/qemu/-/issues/3244) | cmsdk_apb_uart sem interrupção de RX | fechada 2026-05 | mps2-an500, CMSDK UART | — | Não aplicável, com justificativa técnica verificável | Outro periférico. |
| [3292](https://gitlab.com/qemu-project/qemu/-/issues/3292) | semihosting com PMSA do v8-R | fechada 2026-05 | Armv8-R | 1ae8e5b0f1a4 | Não aplicável, com justificativa técnica verificável | Semihosting desligado; outro perfil. |
| [3408](https://gitlab.com/qemu-project/qemu/-/issues/3408) | leitura fora da tabela no I2C do microbit | fechada 2026-05 | microbit_i2c | a824f3531a44 | Não aplicável, com justificativa técnica verificável | Outro modelo. O I2C novo do F405 passou pelo mesmo tipo de teste: leituras repetidas de cada registrador em `stm32-qtest /stm32/registers/i2c1..3`. |
| [3474](https://gitlab.com/qemu-project/qemu/-/issues/3474) | campo IL do ESR num BKPT Thumb | fechada 2026-05 | A-profile | f443b6876362 | Não aplicável, com justificativa técnica verificável | O M-profile não tem ESR. |
| [3962](https://gitlab.com/qemu-project/qemu/-/issues/3962) | qemu-arm -cpu help sem as CPUs A | fechada 2026-07 | linux-user | b693da615a7a | Não aplicável, com justificativa técnica verificável | Linux-user não é compilado. |
| [4208](https://gitlab.com/qemu-project/qemu/-/issues/4208) | dicas Thumb aceitas no ARM926 | fechada 2026-09 | ARMv5 | 2931a675e9d3 | Não aplicável, com justificativa técnica verificável | No v7-M essas instruções existem. |
| [4367](https://gitlab.com/qemu-project/qemu/-/issues/4367) | páginas XN executáveis no ARMv6 | fechada 2026-11 | VMSAv6 | 7eacd04f49b9 | Não aplicável, com justificativa técnica verificável | O M4 não tem MMU. |
| [4450](https://gitlab.com/qemu-project/qemu/-/issues/4450) | "Invalid read" no reset do Cortex-M33 | aberta | mps2-an505, M33 | — | Não aplicável, com justificativa técnica verificável | Não acontece no F405: com `-d guest_errors` o reset não registra leitura inválida (as únicas do registro são as do teste que sonda 0x20020000 de propósito). |
| [4560](https://gitlab.com/qemu-project/qemu/-/issues/4560) | vários defeitos em chardev, ui, áudio e telas | aberta | chardev/ui/hw diversos | — | Não aplicável, com justificativa técnica verificável | Nenhum dos backends e dispositivos citados é criado pela linha de comando do Lasec (`-nodefaults -display none`, sem chardev de serial nem monitor). |
| [4633](https://gitlab.com/qemu-project/qemu/-/issues/4633) | MTTCG: flush de TLB de outra vCPU | aberta | ESP32-S3 (MTTCG) | — | Não aplicável, com justificativa técnica verificável | O F405 tem um núcleo, sem MTTCG entre vCPUs. Do ESP32-S3: docs/74. |
| [4660](https://gitlab.com/qemu-project/qemu/-/issues/4660) | vCPU não acorda do WFE (Xen) | fechada 2026-11 | A-profile SMP | 8def1f30d5d4 (BQL no SEV) | Não aplicável, com justificativa técnica verificável | Corrida entre threads de vCPUs. O F405 tem um núcleo; o evento que vem do EXTI (L-34) é posto com o BQL. O WFE do M4 está em `wfe`. |
| [4670](https://gitlab.com/qemu-project/qemu/-/issues/4670) | SEV perde o despertar sob MTTCG | fechada 2026-10 (duplicada) | A-profile SMP | — | Duplicado | Duplicada da 4660 no upstream. |
| [4720](https://gitlab.com/qemu-project/qemu/-/issues/4720) | net_checksum_calculate lê fora do buffer | fechada 2026-11 | rede (ftgmac100 e outras) | 434b0d52dc8c | Não aplicável, com justificativa técnica verificável | O F405 não tem rede, e os modelos de rede do ESP32 do Lasec não chamam `net_checksum_calculate`. |
| [4884](https://gitlab.com/qemu-project/qemu/-/issues/4884) | vazamento por thread no qemu-arm | aberta | linux-user | — | Não aplicável, com justificativa técnica verificável | Linux-user não é compilado. |
| [4905](https://gitlab.com/qemu-project/qemu/-/issues/4905) | salvar a microbit aborta | fechada 2026-11 | microbit (regressão do 11.1.90) | e2ea7400eb08 | Não aplicável, com justificativa técnica verificável | Regressão posterior à base. Salvar a `stm32f405-simul` funciona (ver 803). |
| [4938](https://gitlab.com/qemu-project/qemu/-/issues/4938) | WFE dorme para sempre depois de um STREX que falhou | fechada 2026-12 | A-profile | 5a050f59c1b9 | Não aplicável, com justificativa técnica verificável | No M-profile o monitor local não gera evento (ARMv7-M, lista de eventos do WFE); a entrada e a saída de exceção já marcam o evento. O cherry-pick foi descartado (o código é do A-profile). |
| [5023](https://gitlab.com/qemu-project/qemu/-/issues/5023) | fmaf() do host sem autoteste no softfloat | aberta | softfloat, host Windows | — | Aplicável e corrigido localmente | O `fmaf` da UCRT que o Lasec usa está certo (3 milhões de casos difíceis nos dois caminhos: 0 erros; uma conta em double erra 65.805). Ainda assim a guarda foi posta: dois vetores no `softfloat_init()` (L-45). Teste `fpu_arredondamento`, com o "inexato" já marcado. |
| [5090](https://gitlab.com/qemu-project/qemu/-/issues/5090) | segunda CPU do SSE-200 sem reset | aberta | mps2-an521, 2 CPUs | — | Não aplicável, com justificativa técnica verificável | O F405 tem uma CPU. |
| [5171](https://gitlab.com/qemu-project/qemu/-/issues/5171) | janelas do GICH por PE | aberta | GICv2 | — | Não aplicável, com justificativa técnica verificável | O M-profile não tem GIC. |

## 4. Defeitos achados durante a integração

Nenhum deles está no tracker. Os do QEMU estão nos commits do ramo `lasec-esp` (assunto entre crases); os do Core e
dos adaptadores, no commit indicado. **Nada disso foi enviado ao upstream.**

| Id | Defeito | Correção | Teste de regressão |
|---|---|---|---|
| L-1 | A SoC do F405 tinha o relógio fixo em 168 MHz, sem RCC: um programa que não configura o PLL rodava rápido demais e o HAL esperava flags que nunca subiam. | QEMU `wip(stm32f405): RCC clock tree, PWR, flash interface…` | `relogio_hsi`, `relogio_pll`, `systick` |
| L-2 | Valores de reset e flags de pronto (HSIRDY, HSERDY, PLLRDY, VOSRDY) ausentes. | idem | `relogio_pll` |
| L-3 | Índice da linha de clock de um periférico estourava a tabela do RCC. | QEMU `wip(stm32): one model for TIM1-14, the RCC clocks…` | `stm32-qtest /stm32/registers/rcc` |
| L-4 | Sem GPIO do F4 (o da base era do L4, sem pads para fora). | QEMU `wip(stm32f405): RCC clock tree…, F4 GPIO with outside pads` | `gpio`, `dreno_aberto_e_pulls`, `modo_analogico` |
| L-5 | LCKR do GPIO sem a sequência de trava. | idem | `lckr` |
| L-6 | Acessos de 8 e 16 bits ao GPIO, ao RCC e ao FLASH_ACR (o HAL e a biblioteca padrão os fazem) eram recusados. | QEMU `wip(stm32): ADC1-3 and the two DMA controllers…, narrow accesses` | `stm32-qtest /stm32/bus/*` |
| L-7 | Kconfig da SoC sem UNIMP: a compilação só da máquina falhava. | QEMU `wip(stm32f405): RCC clock tree…` | compilação `arm-softmmu` com só a máquina do Lasec |
| L-8 | SYSCFG: asserção no mapeamento de linha, EXTICR sem trocar a porta, CMPCR sem READY. | QEMU `wip(stm32f405): EXTI edges and levels, SYSCFG line selection…` | `exti_bordas` |
| L-9 | SYSCFG ligado à interrupção da USART6. | idem | `stm32-qtest` |
| L-10 | 6 ADCs, 6 SPIs e UART7 que o F405 não tem eram criados. | QEMU `wip(stm32f405): … SoC map fixes` | `stm32-qtest /stm32/registers/*` |
| L-11 | I2S2ext mapeado por cima do IWDG. | idem | idem |
| L-12 | FLASH e PWR não implementados (latência, VOS). | QEMU `wip(stm32f405): RCC clock tree, PWR, flash interface…` | `relogio_pll` |
| L-13 | EXTI: bordas e níveis, pendência mascarada que não era atendida ao desmascarar, SWIER. | QEMU `wip(stm32f405): EXTI edges and levels…` | `exti_bordas`, `exti_pendente` |
| L-14 | USART sem tempo de quadro nem flags de recepção (TC, RXNE, ORE, FE, PE). | QEMU `wip(stm32f405): USART with frame timing and RX flags…` | `uart_*`, `uart_overrun`, `bit da serial no pino` |
| L-15 | DWT CYCCNT inexistente (também gnu-mcu-eclipse/qemu #58). | QEMU `wip: … DWT cycle counter; software reset flag` | todos os tempos do autoteste |
| L-16 | SFTRSTF não era marcado no SYSRESETREQ. | idem | `reinicio` (RCC_CSR=14000000) |
| L-17 | TIM2-5 a 1 GHz fixo, TIM1 e TIM6-14 ausentes, sem preload, comparação ou captura. | QEMU `wip(stm32): one model for TIM1-14…`, `timers publish whole waveforms` | `timer_*`, `pwm_medido`, `PWM complementar no pino` |
| L-18 | Periféricos respondiam com o clock desligado no RCC. | QEMU `wip(stm32): one model for TIM1-14, the RCC clocks…` | `clock_da_porta` |
| L-19 | ADC devolvia valores inventados. | QEMU `wip(stm32): ADC1-3…` | `adc`, `adc_timer_dma` |
| L-20 | SPI transmitia ao ler o DR. | cherry-pick df6cdfb3c34a + QEMU `wip(stm32): SPI1-3…` | `spi_*` |
| L-21 | Sem DMA. | QEMU `wip(stm32): ADC1-3 and the two DMA controllers…` | `spi_dma`, `i2c_dma`, `adc_timer_dma` |
| L-22 | Sem I2C. | QEMU `wip(stm32): I2C1-3, master and slave…` | `i2c_*` (12) |
| L-23 | Sem memória de sistema nem DBGMCU. | QEMU `wip(stm32): ADC1-3…, system memory` | `stm32-qtest` |
| L-24 | Um acesso MMIO abandonado deixava a trava de reentrada do dispositivo presa. | QEMU `wip: an abandoned MMIO access releases its device…` | placa STM32 e ESP |
| L-25 | SysTick ignorava a fonte HCLK/8 (faltava um `return`). | QEMU `wip: … SysTick clock source` | `systick` |
| L-26 | O avanço do relógio no WFI contava o tempo em dobro. | QEMU `wip: … no clock warp inside a timer callback` | `wfi` |
| L-27 | O guest passava do fim de um quadro depois de uma escrita sem resposta. | QEMU `wip: reaction bound of a chip…` | `uart_*` |
| L-28 | Pendência do EXTI mascarado fora de sincronia com os pads. | QEMU `wip: … pad sync before EXTI` | `exti_pendente` |
| L-29 | Campo `orig_oi` sem inicialização (código nosso). | QEMU `wip(stm32): timers publish whole waveforms…` | `timer_break` |
| L-30 | RCC_xxxRSTR não chegava ao circuito: o pino ficava dirigido depois do reset do periférico. | QEMU `wip(stm32): SPI1-3…; the reset of one peripheral reaches the circuit` | `rcc_reset_de_um` |
| L-31 | Um ADC lia a tensão de 1 a 5 ms atrás com capacitor no pino (também no ESP32). | QEMU `wip(vnext): until when the voltages of the snapshot hold…` + ABI de transporte 1.4 | `adc_timer_dma`, `mcu_adc` |
| L-32 | Motor de I2C do ESP: pulso espúrio de SCL antes do START e 9,5 períodos por byte. | Core 2f3385a93 (`I2cWire`) | `esp32_adapter` (19 pulsos), `i2c_memoria_100k/400k` |
| L-33 | Dois barramentos I2C de um chip andavam em fila. | Core (I2C por barramento) | `i2c_escravo_*` |
| L-34 | WFE em laço ativo, sem a entrada de evento do EXTI. | cherry-pick d238858bff60 + QEMU `wip(stm32): I2C1-3…; EXTI events wake a WFE` | `wfe` |
| L-35 | Dois I2C do mesmo chip ligados entre si: o caminho direto escondia um do outro (também no ESP32). | Core 2f3385a93 (`SimulationSession`) | `testFastPathFallsBackWithAnotherPinOfTheChipOnBus` |
| L-36 | Mestre que esperava o STOP de outro começava cedo demais (sem t_BUF). | Core 2f3385a93 (`i2cLineFreed`) | `i2c_arbitragem` |
| L-37 | O Lockup do Cortex-M abortava o QEMU (issue 2734). | QEMU `target/arm: M-profile Lockup stops the core instead of QEMU…` | `lockup` na placa; placa sem firmware |
| L-38 | DEMCR.MON_EN/MON_PEND sem efeito: o DebugMonitor nunca era tomado. | idem | `hardfault` (monitor=1) |
| L-39 | BKPT sem depurador marcava HFSR.FORCED em vez de DEBUGEVT, e não marcava DFSR.BKPT. | idem | `hardfault` (HFSR=80000000 DFSR=2) |
| L-40 | SCR.SLEEPONEXIT ignorado (RTOS e laços de baixo consumo o usam). | idem | `sono_na_saida` |
| L-41 | Região do MPU que termina dentro de uma página de 1 KB: o fim de um LDRD/STRD/LDM passava sem falha. | QEMU `target/arm: check the end of an access against an MPU region…` | `mpu` (ldrd=1) |
| L-42 | Windows: o QEMU abria arquivos em modo texto; `migrate file:` gravava CR extras e `-incoming file:` falhava. | QEMU `io/channel-file: open the file in binary mode` | salvar e restaurar a máquina (803/2155) |
| L-43 | NRST cortava a energia (reiniciava o processo): perdia a SRAM e marcava POR. | Core 2f3385a93 (ABI 3.10) + QEMU `wip(stm32f405): the NRST pin holds the chip in reset…` | `NRST` na placa (RCC_CSR=04000000, SRAM mantida) |
| L-44 | GDB não lia uma página com região do MPU sem acesso no começo (issue 2697). | QEMU `target/arm: a debugger read is not refused by the MPU` | `scripts/test-stm32-gdb.mjs` |
| L-45 | softfloat confiava no `fmaf()` do host sem testá-lo (issue 5023). | QEMU `fpu/softfloat: test the host fmaf() too…` | `fpu_arredondamento` |

## 5. Commits do upstream trazidos para a base

| Commit | Assunto | Motivo |
|---|---|---|
| 18cf3898e3f5 | target/arm: Fix accidental write to TCG constant | escrita numa constante do TCG |
| cde3247651dc | target/arm: Correct LDRD atomicity and fault behaviour | LDRD que falha na 2a palavra não muda a base (teste `mpu`, ldrd) |
| ee786ca11504 | target/arm: Correct STRD atomicity | par do anterior |
| 8ed7c0b6488a | target/arm: Don't assert() for ISB/SB inside IT block | issue 2942 |
| d238858bff60 | target/arm: Implement WFE, SEV and SEVONPEND for Cortex-M | o WFE era um laço ativo (L-34) |
| 6fd2fcdc61b7 | target/arm: teach arm_cpu_has_work about halting reasons | sem ele o WFI não dorme depois do d238858 |
| c2804566f654 | target/arm: do not clear halting reason in has_work helper | idem |
| 1dece86e3c7e | target/arm: fix MPU SIZE min for v6-M/v7-M/v7-R | tamanho mínimo de região do v7-M (32 bytes) |
| 335870f28e32 | target/arm: honour CCR.BFHFNMIGN for probed data BusFaults | sonda de endereço sem exceção (teste `sonda_de_endereco`) |
| 02e9aebb8ecd | hw/adc/stm32f2xx_adc: fix left-aligned conversion results | ADC com ALIGN |
| a5efb88d852d | hw/timer/stm32f2xx_timer: fix periodic mode and CEN handling | timer (sem o qtest dele) |
| df6cdfb3c34a | hw/ssi/stm32f2xx_spi: avoid transferring data on DR reads | L-20 (sem o qtest dele) |

Descartados depois de lidos: 5a050f59c1b9 (só do A-profile (issue 4938)); d88781a4e888 (sem efeito no M-profile); c490037c1349 (sem efeito no M-profile).

## 6. Séries enviadas ao upstream e não integradas

| Série | Situação no Lasec | Teste |
|---|---|---|
| Correção dos timers TIM2-5 do STM32 (v3, 2023) | O F405 usa um modelo novo de TIM1-14 (L-17); a série corrige o modelo antigo. | `timer_*` |
| DMA do STM32 (v2, 2025) | Há DMA próprio (L-21), com a espera de crédito do transporte. | `spi_dma`, `i2c_dma`, `adc_timer_dma` |
| USART do STM32F4xx (v2, 2025) | A USART do F405 ganhou tempo de quadro e flags (L-14) sobre o `stm32f2xx_usart`. | `uart_*` |
| GPIO do STM32 (2024) | O F405 usa o GPIO do L4x5 com pads para fora e LCKR (L-4, L-5). | `gpio`, `lckr` |
| Conversão dos STM32 para Resettable (2026-12-04) | O reset do F405 já passa pelo RCC (L-30) e pelo aviso ao circuito. | `reinicio`, `rcc_reset_de_um`, `NRST` |

## 7. Forks com STM32

O código dos forks não é o do Lasec; o que serve deles é o **tipo** de defeito relatado, que foi procurado aqui.

| Repositório | Itens | Tipos de defeito relevantes | Onde se confere no Lasec |
|---|---|---|---|
| beckus/qemu_stm32 | 48 (18 PRs) | #47 NVIC no FreeRTOS, #45 tempo da UART, #31 reset de energia, #24 flag do ADC, #8 TIM1, #7 overrun da UART | `troca_de_tarefas`, `nvic_prioridade`, `uart_*`, `uart_overrun`, `reinicio`, `adc`, `timer_*` |
| gnu-mcu-eclipse/qemu (xPack) | 72 (9 PRs) | #62 BSRRH, #56 nvic_readl, #35 SysTick, #34 asserção numa USART não implementada, #21 BASEPRI, #19 reset dos registradores, #13 meia palavra no GPIO, #58 CYCCNT | `stm32-qtest /stm32/bus/gpio`, `/stm32/registers/*`, `systick`, `nvic_prioridade`, `rcc_reset_de_um` |
| xpack-dev-tools/qemu-arm-xpack | 8 (1 PR) | #11 leitura do NVIC em 0xD94 (MPU_CTRL) | `mpu` |
| EmbeddedOS/qemu_stm32f407_soc | 2 | nada do F405 | — |
| VoodooChild99/qemu-stm32f769, martijnthe/qemu_stm32, mickours/qemu_stm32L, stm32h745-qemu, vk2seb/qemu-stm32-sandbox | 0 (sem issues abertas ao público) | — | — |

## 8. As corrigidas aqui, em detalhe

**2478: RCC não emulado.** Na F405 da base o RCC era um dispositivo não implementado: as leituras davam 0 e o
`SystemClock_Config()` do CubeMX esperava HSERDY e PLLRDY para sempre. *Reprodução:* qualquer firmware que ligue o
HSE. *Correção:* modelo do RCC com a árvore de relógios (HSI, HSE, PLL, AHB, APB1, APB2), flags de pronto, reset por
periférico e as causas de reset em RCC_CSR (L-1, L-2, L-16). *Antes:* o autoteste parava em "o HSE nao ficou pronto".
*Depois:* `relogio_pll OK 168 MHz pelo PLL do HSE`, e o SysTick dá 1.680.000 ciclos em 10 ms.

**2697: o GDB não lê a memória com o MPU.** *Causa:* `cpu_memory_rw_debug()` traduz página a página (1 KB) e a tradução
de depuração checava a permissão no começo da página. *Reprodução:* `scripts/test-stm32-gdb.mjs` liga uma região de
32 bytes sem acesso em 0x08000000. *Antes:* `x/2xw 0x08000040` → "Cannot access memory at address 0x8000040". *Depois:*
as leituras da flash e da SRAM dão o mesmo valor com o MPU ligado e desligado. *Correção:* no PMSA, uma falha de
permissão ou de região de fundo na tradução de depuração devolve o próprio endereço. O upstream chegou ao mesmo com uma
série maior, posterior à base.

**2734 (e 1297): Lockup aborta o QEMU.** *Causa:* `armv7m_nvic` chamava `cpu_abort()` numa falha que não pode ser
tomada (dentro do HardFault ou com FAULTMASK). *Reprodução:* a máquina sem firmware, ou o `!` pela serial do autoteste
(FAULTMASK e UDF). *Antes:* o processo do QEMU morria com "Lockup: can't escalate 3 to HardFault", e com ele a
simulação inteira. *Depois:* "Cortex-M Lockup: … PC=0x08000560 … CFSR=0x00010000", o núcleo parado, o resto da máquina
andando, e o NRST o traz de volta (`lockup` e `NRST` no teste de placa).

**2942: ISB num bloco IT.** Cherry-pick do 8ed7c0b6488a. `instrucoes` executa `ittt eq; isbeq; addeq; isbeq`.

**5023: `fmaf()` do host.** *Medição:* o `fmaf` que o executável importa (`api-ms-win-crt-math-l1-1-0.dll`) acertou
3 milhões de casos difíceis em cada um dos dois caminhos (instrução FMA3 e versão em software); uma conta em double
errou 65.805 deles. O defeito não se reproduz no Lasec. *Guarda:* dois vetores no `softfloat_init()`, o de arredondamento
duplo (0x3f800001 × 0x3f7ffffe + 0x4b800001 = 0x4b800001) e o do relato (FLT_MAX × 2 − FLT_MAX = FLT_MAX); com um
deles errado, o softfloat deixa de usar o host. `fpu_arredondamento` faz as duas contas com o "inexato" já marcado.

## 9. O que não está modelado

| Parte do F405 | Situação | Issue relacionada |
|---|---|---|
| USB OTG FS e HS | dispositivo não implementado: o registro diz onde o firmware mexeu | nenhuma de dispositivo USB de STM32 (2990 e 3189 são de repasse do host) |
| CAN1 e CAN2 | não implementados; não há modelo de bxCAN no upstream | nenhuma |
| DAC, RTC, IWDG, WWDG, CRC, RNG, SDIO | não implementados | nenhuma |
| DMA | implementado (os dois controladores, os 8 fluxos de cada), com a espera de crédito do transporte | 3203 é do PL080, não deste |
| SPI no modo I2S, formato TI, CRC do escravo | não modelados | — |
| I2C SMBus e PEC | registrados como não implementados (LOG_UNIMP) | — |
| Gravação e apagamento da flash | não modelados | — |
| CYCCNT durante o sono | conta também no WFI; no chip ele para com o relógio do núcleo (a menos que o depurador ligue DBGMCU_CR.DBG_SLEEP) | — |
| Depuração por parada (DHCSR.C_DEBUGEN) | um BKPT com o GDB ligado vai ao HardFault, não para no GDB | — |
| Semihosting | desligado | 61, 1280, 1963, 3292, 714, 729 |

## 10. Como repetir

Consulta (sem autenticação; a API do GitLab limita a taxa):

```
https://gitlab.com/api/v4/projects/qemu-project%2Fqemu/issues?updated_after=<última consulta>&per_page=100
https://gitlab.com/qemu-project/qemu/-/issues/<n>/discussions.json?per_page=100   (notas "closed with commit")
https://gitlab.com/qemu-project/qemu/-/commit/<hash>.patch                         (o patch de um commit)
```

Uma issue nova entra aqui se for de STM32, de um periférico que o F405 tem, do núcleo ARM M, do TCG do ARM, do
softfloat ou do host Windows. Commit de correção anterior a dezembro de 2024: já na base, falta só a verificação.

Testes que esta auditoria usa (o QEMU do ARM em `LASECSIMUL_TEST_QEMU_ARM`):

| O quê | Comando | Resultado em 2026-12-15 |
|---|---|---|
| Modelos do STM32 (82 casos, 37 de registradores) | `stm32-qtest` da compilação do QEMU | 82 ok |
| Autoteste na placa (73 verificações do firmware, ondas, eco, botão, Lockup, NRST) | `node scripts/test-mcu-board.mjs --boards stm32f405` | tudo certo |
| Depurador | `node scripts/test-stm32-gdb.mjs` | 2 ok |
| Salvar e restaurar | `migrate file:` e `-incoming file:` na `stm32f405-simul` | o firmware continua |
| ESP32 e S3 com o Core novo | `test-mcu-board.mjs --boards esp32` / `esp32s3`, `test-esp32-firmware.mjs` | tudo certo; 30/30 |
| Core | `ctest -C Release` | 160/160 |

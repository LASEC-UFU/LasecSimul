# GPIO e IOMUX ESP32 no Core — R04/R06

Esta etapa amplia o domínio de [matriz/IRQ](ESP32_IRQ_CORE_R06.md) com GPIO
e IO_MUX próprios. O firmware usa endereços reais de LX6/LX7, configura a
função GPIO, habilita saídas nos dois bancos e recebe interrupção causada
por uma mudança elétrica aceita no circuito. A fixture não usa os antigos
registradores GPIO de laboratório em `0x40000000`.

## Modelo e diferenças dos chips

`engine/ip/src/esp_gpio.c` é C11 original. Implementa OUT/ENABLE/IN/STATUS
nos dois bancos, escrita direta/W1TS/W1TC, configuração de interrupção por
pino, status filtrado por destino, seletor de saída simples 256, inversões,
open drain e campos digitais de IO_MUX. Inputs e status filtrados são
somente leitura. Acessos são palavras alinhadas de 32 bits.

| Recurso | ESP32 LX6 | ESP32-S3 LX7 |
|---|---|---|
| GPIO / IO_MUX | `0x3ff44000` / `0x3ff49000` | `0x60004000` / `0x60009000` |
| PIN0 / seletor de saída 0 | `+0x88` / `+0x530` | `+0x74` / `+0x554` |
| Função GPIO no IO_MUX | 2 | 1 |
| Perfil físico | 34 pads; GPIO20/PICO fora do perfil | 45 pads, 0–21 e 26–48 |
| Entrada apenas | GPIO34–39; sem pulls internos | todos os pads do perfil são I/O |
| Largura dos latches | 40 bits | 54 bits |
| Fonte IRQ normal/NMI | 22/23, enables por CPU | 16/17, fontes compartilhadas |

O mapa LX6 de IO_MUX é descontínuo; o LX7 usa offsets por pino. O GPIO20
do LX6 é documentado pelo ESP-IDF como dependente do encapsulamento
ESP32-PICO-V3; este perfil não o expõe. Largura dos latches e existência de
pad são propriedades distintas: escrever OUT/ENABLE não cria um driver em
um pino ausente, mas os bits implementados continuam com leitura de volta.

O input requer `FUN_IE`; a saída requer função GPIO no IO_MUX, seletor 256
e habilitação pertinente. Open drain libera o pad no nível alto; os pulls
são entregues ao solver. Não há loopback artificial do registrador OUT:
o estado de IN vem da tensão do pad no circuito. Drive strength é armazenado,
mas a ponte elétrica usa o modelo lógico existente do Core, sem certificação
analógica de corrente/Schmitt/atraso de propagação.

As fontes primárias são os capítulos GPIO/IO_MUX dos
[TRM ESP32](https://documentation.espressif.com/esp32_technical_reference_manual_en.pdf)
e [TRM ESP32-S3](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf),
mais os headers/tabelas do ESP-IDF fixados em `specification` no relatório
portátil. O commit local é `735507283d5b2f9fb363a1901172dbd9e847945d`.
Não há cópia do dispositivo GPIO legado do QEMU neste modelo.

Os tipos de IRQ cobertos são subida, descida, ambas as bordas e níveis baixo/
alto. W1TC limpa o latch de borda; uma condição de nível ainda ativa o
reafirma na fronteira lógica aceita. A implementação não declara precisão
de sincronizador/APB. Escritas solicitando wake de baixo consumo, modos de
sincronização, SDIO ou filtro S3 são recusadas; outros seletores de saída e
endereços não implementados também são recusados sem mutação. Funções
IO_MUX diferentes de GPIO ficam desconectadas neste perfil.

A inicialização é um preset determinístico de firmware frio, com saídas,
enables, status e IO_MUX zerados e seletor simples 256. Não é uma imagem de
ROM/bootloader nem uma promessa sobre bits de power-on indeterminados do
LX6, straps ou ownership RTC/USB.

## Um domínio elétrico para dois núcleos

O opt-in `CheckedEsp32InterruptGroup::Peripherals::InterruptsAndGpio` mantém
os registradores compartilhados nos dois adaptadores. Só o adaptador do
slot 0 apresenta os pinos físicos ao Core. O segundo acessa os mesmos
registradores sem duplicar condutâncias ou drivers no circuito.

A capacidade privada `CheckedPinChanges` enfileira atualização no dono
elétrico quando qualquer CPU altera o periférico. Coalesce notificações
pendentes, usa token fraco de vida e atualiza o solver fora dos locks do
periférico/Core. Não chama CPU nativa no callback. A assinatura permanece
ligada ao componente quando seu firmware para; o vizinho pode continuar
escrevendo GPIO. Remover o componente desfaz a assinatura. Troca dinâmica
do dono elétrico/hot-plug não faz parte deste aceite.

As tensões de entrada são acumuladas durante o solve e publicadas ao modelo
somente no callback de entradas aceitas/convergidas. As IRQs resultantes
passam pela matriz e pela fila checked existente. O fechamento de um slot
conserva o GPIO compartilhado; o último fechamento reinicializa o domínio.

## Fronteira de despertar corrigida

A primeira campanha elétrica encontrou diferença de uma borda de CPU com
idle ligado: em LX6, o segundo núcleo lia IN em 2.007 ns, contra 2.000 ns
no caminho comum. O primeiro núcleo podia avançar o relógio global nativo
enquanto a IRQ do vizinho ainda aguardava publicação, fazendo o vizinho
rejoin depois da unidade de admissão que já cabia na fronteira aceita.

O Scheduler agora publica entradas pendentes da coorte em uma rodada no
mesmo instante antes de executar a primeira unidade guest. Despertares
externos simultâneos admitem essa primeira unidade pela ordem dos índices
dos núcleos, inclusive através de saídas nativas de zero unidades. Essa
regra de indexação não é aplicada aos despertares por timers nativos. Não se adicionam
ciclos guest à rodada de publicação. Uma tarefa de despertar também deixa
intacto um timer settled já devido, evitando reordená-lo por enumeração de
componentes.

`defersIdleIrq()` continua indicando idle planejado efetivamente ativo.
`defersInputIrq()` identifica a necessidade de adiar publicação nativa até
a admissão, inclusive no serviço com idle comum. A separação conserva a
sonda de ativação da otimização usada pela regressão ARM.

## Campanhas e limites

Os scripts `test_esp_gpio_portable.py`, `test_esp_gpio_core.py`,
`test_service_idle.py`, `test_checked_three_engine_speed.py` e
`analyze_esp_gpio.py` registram comandos, fontes, ferramentas, referências
e logs. Os diretórios de build aceitos são somente leitura; novas campanhas
copiam/configuram em pastas novas. O limite é de dois jobs de compilação.
O manifesto da entrega vincula os resultados e deixa os diagnósticos
rejeitados fora do aceite.

Evidências finais: [manifesto](execucao/r06-esp32-gpio/manifesto.json) e
[arquivo de texto](execucao/r06-esp32-gpio/evidencia-texto.zip), com 1.995
entradas. Não há DLL/ELF/objeto/ROM/áudio ou log privado do PC no arquivo.

| Campanha final | Resultado |
|---|---|
| CMake portátil GCC/MSVC | 3 testes por compilador: GPIO, matriz/IRQ e registro CPU |
| Modelo GPIO por compilador | 79 pads, 20.224 combinações de saída e 7.584 casos de IRQ, mais bancos/recusas |
| GPIO real LX6/LX7 no Core | 48 processos, 144 pares de épocas / 288 firmwares; seis fatores, duas origens, idle ligado/desligado |
| Perfis Xtensa anteriores | 120 processos: exclusivos, serviços, coortes e IRQ por software |
| Regressão Core ARM/AVR/áudio/IPC | 280 processos |
| Regressão de idle ARM GCC/MSVC | 144 pares / 288 processos, com 1.728 sessões lógicas |
| Dois F411 + FPGA/GHDL + CLP reais | 7 cenários / 21 épocas, 168 amostras e 42 fences por MCU; 2 controles negativos |

Todos os acessos GPIO rastreados, inclusive leituras repetidas de polling,
coincidem em ordem, valor e timestamp relativo entre fatores/origens e
idle ligado/desligado. Nenhum evento foi arredondado, removido ou ordenado
depois para obter essa igualdade. A fixture verifica 3,3 V nos bancos baixo
e alto, ACK da IRQ elétrica e um pulso de GPIO33 pelo segundo firmware após
fechar o primeiro. As leases expiram somente após o último fechamento.
O novo Core conserva por hash 79 dos 80 objetos comuns de sua cópia de origem.

Os 288 processos ARM (144 comuns e 144 planejados, GCC/MSVC) têm traces
idênticos entre os caminhos e fatores. Uma compilação privada adicional
dos fontes Scheduler do commit anterior `0d8826d05` também coincidiu nos
12 cenários GCC em Livre, incluindo SysTick/IRQ externa/cancelamento nos
dois clocks. Há duas diferenças em relação à campanha R04 mais antiga:
os cenários SysTick sem peer ocupado têm inversão do núcleo que publica a
IRQ primeiro. Elas já estão presentes no commit anterior; o teste desta
entrega não as trata como preservação desse histórico. A investigação
posterior está em [ordem lógica perante EXIT sem progresso](HOST_EXIT_ORDEM_R04.md):
uma sonda causal reproduz a inversão nos clientes anteriores e verifica
que saídas administrativas não mudam o trace atual. A sequência exata de
saídas do histórico antigo não foi reconstruída.

O perfil não aprova uma placa ESP32 completa na interface, boot ESP-IDF,
ROM/Flash/cache, RTC/USB, sleep/hold, matriz de sinais periféricos completa,
interrupções aninhadas ou comparação com hardware físico. GPIO e IRQ são
uma nova capacidade funcional; não há medição nova de throughput ou redução
de dependências/binário nativo. A DLL de CPU é reutilizada por hash.

IRQ 100 kHz, velocidades sustentadas com gráficos/áudio/FPGA/CLP, soak/RSS,
restart/unload/rollback, distribuição e os demais alvos/gates continuam
abertos. A meta integral da auditoria permanece ativa.

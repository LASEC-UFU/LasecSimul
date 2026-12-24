# Interrupções entre núcleos ESP32 no Core — R04/R06

O perfil checked passa a oferecer um modelo próprio da matriz de interrupções
e das quatro fontes por software do ESP32 LX6 e ESP32-S3 LX7. Dois adaptadores
compartilham o domínio de periféricos e entregam mudanças de linha às CPUs
nativas do serviço retido. É uma fatia de SoC integrada ao circuito real;
boot ESP-IDF e placa completa continuam pendentes.

## Implementação e contrato

`engine/ip/src/esp_irq.c` é C11 original, sem dependências de QEMU ou de
temporizadores. Implementa roteamento por núcleo, combinação OR de fontes,
remapeamento enquanto a entrada está ativa, status bruto somente leitura,
reset das rotas em 16 e leitura dos bits latched das fontes por software.
Bits altos são mascarados; endereços desconhecidos e acessos desalinhados
são recusados sem alteração. Este perfil aceita palavras alinhadas de 32 bits.

| Perfil | Fontes | Software | Mapas CPU 0 / CPU 1 | Status CPU 0 / CPU 1 | IDs software |
|---|---:|---|---|---|---|
| LX6 | 69 | `0x3ff000dc` | `0x3ff00104` / `0x3ff00218` | `0x3ff000ec` / `0x3ff000f8` | 24–27 |
| LX7 | 99 | `0x600c0030` | `0x600c2000` / `0x600c2800` | `0x600c218c` / `0x600c298c` | 79–82 |

Valores de rota são números de interrupção da CPU. O adaptador converte os
26 números externos para os índices da API checked; as seis interrupções
internas não são dirigidas pela matriz. Por padrão, 16 desconecta a rota.
Uma saída só gera publicação quando seu nível muda. A fila preserva a ordem
das transições até a amostragem, fora dos callbacks nativos e dos locks do
Core/componentes. O estado compartilhado é serializado pela thread do Scheduler.

`CheckedEsp32InterruptGroup` valida o descritor e associa dois adaptadores,
um por slot. O primeiro firmware reinicializa o domínio; a entrada de cada
slot limpa suas rotas sem apagar fontes compartilhadas do vizinho. O
fechamento ocorre após a retirada da CPU e dos mapas; o último slot limpa
todo o domínio. Isso é contrato de épocas de firmware, sem afirmar que um
reset físico de CPU reinicializa a matriz do chip.

A origem dos registradores é a documentação primária da Espressif:
[TRM ESP32, capítulos 8 e 12](https://documentation.espressif.com/esp32_technical_reference_manual_en.pdf)
e [TRM ESP32-S3, capítulos 9 e 17](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf).
Foram fixados por hash seis headers de registradores/IDs do ESP-IDF local,
commit `735507283d5b2f9fb363a1901172dbd9e847945d`; veja `specification` e
`idfCommit` no relatório portátil. Os headers servem de especificação,
sem dependência de compilação no ESP-IDF.

A referência legada disponível tem diferenças conhecidas: o periférico
`esp32_crosscore_int.c` devolve zero na leitura e as matrizes iniciam rotas
em 6. O novo perfil usa leitura do bit armazenado e reset 16, conforme os
registradores documentados. Não foi usado um teste de igualdade cega com
esses comportamentos legados, nem se declara comparação diferencial da
matriz nativa nesta campanha. Os tradutores/IRQ das CPUs continuam nativos;
esta implementação não elimina suas dependências ou obrigações de distribuição.

## Execução e regressão corrigida

A fixture própria `xtensa_intercore.S` executa de IRAM, distingue PRID,
confere reset das rotas, configura IRQ 0 e sincroniza os núcleos por RAM.
O núcleo 0 ativa software 0; o núcleo 1 desperta de WAITI, lê status e
reconhece a fonte, amostra a entrada elétrica de 3,3 V, escreve a saída e
ativa software 1. O núcleo 0 faz o caminho de retorno e reconhece a fonte.
Ambas as saídas têm resistor para terra; o solver verifica entrada/saída.

O primeiro teste com idle otimizado parou em **257 ns**, logo após a
primeira ativação de software. O adaptador notificava repetidamente uma
fila ainda não entregue. Cada notificação enfileirava uma tarefa de dono
antes do timer settled, impedindo o avanço para a borda de admissão da IRQ.
A correção separa mudança a notificar de transições aguardando entrega:
`acceptInputs()` consome a notificação uma vez, mantendo a fila de IRQs.
Os dois relatórios rejeitados e o timeout com trace estão no arquivo de
evidências, identificados como diagnósticos, sem aceite.

Após a correção, os traces relativos à origem de cada época foram idênticos
em todos os fatores **1,00x / 1,50x / 2,00x / 2,50x / 3,00x / Livre**, nas
origens 0 e 123.456.789 ns, com idle otimizado ligado e desligado. Nenhuma
tolerância de timestamp foi acrescentada para obter igualdade.

| Evento relativo à origem | LX6, 160 MHz | LX7, 240 MHz |
|---|---:|---:|
| Núcleo 0 ativa software 0 | 257 ns | 171 ns |
| Núcleo 1 reconhece software 0 | 288 ns | 192 ns |
| Núcleo 1 ativa software 1 | 307 ns | 205 ns |
| Núcleo 0 reconhece software 1 | 338 ns | 225 ns |
| Eco final do núcleo 0 | 357 ns | 238 ns |

Esses tempos seguem as unidades icount/fases do provedor e a borda de
conclusão MMIO do Core. Não são medição de latência física do chip.
Os fatores controlam pacing de parede; o tempo virtual dos eventos permanece
o mesmo. Esta campanha curta não mede capacidade sustentada de atingir 3x.

## Evidências e reprodução

O [manifesto](execucao/r06-esp32-irq/manifesto.json) vincula os relatórios,
fontes, ferramentas, especificações, logs e artefatos usados por SHA-256.
O [arquivo de texto](execucao/r06-esp32-irq/evidencia-texto.zip) tem 536
entradas; não contém DLL, ELF, objetos, ROM, áudio ou logs privados do PC.

- Modelo C: **10.752 combinações por compilador GCC/MSVC**, mais casos de
  OR/remapeamento, máscaras, status, entradas por núcleo e recusas.
- CMake engine limpo GCC/MSVC: `esp_irq_test` e `cpu_api_test` passaram em
  cada toolchain; o registro portátil continua sem dependência Xtensa.
- Core MSVC: **48 processos novos, 144 pares de épocas e 288 execuções de
  firmware**, com leitura de status/ACK, tensão e retirada das leases.
- Regressões reconstruídas: **72 processos Xtensa anteriores** e **280
  processos ARM/AVR/áudio/IPC**. Foram conservados por hash 79/80 objetos
  comuns; cada build usou uma pasta nova e no máximo dois jobs de compilação.
- DLL nativa de dois núcleos reutilizada por hash, sem alterações nos seus
  fontes, objetos ou referências aceitas. Não se contabiliza novo build
  nativo nem repetição das 2.112 épocas de sua campanha anterior.

Os scripts são `test_esp_irq_portable.py`, `test_esp_irq_engine.py`,
`test_esp_irq_core.py` e `analyze_esp_irq.py`, em
`engine/integration/qemu-static/`. Cada um possui `--help`; os comandos exatos
executados estão nos relatórios. O ensaio Core recebe os manifests do
provedor nativo, loader, Core anterior, regressões e modelo portátil. Usa
as fixtures próprias; exige as referências/toolchains externas indicadas.
O pacote de reconstrução independente de scratchpad segue como gate R02.

## Gates que permanecem abertos

Há um novo IP real disponível para composição checked. O GPIO desta fixture
continua de laboratório. A entrega não conecta uma placa ESP32 completa
na interface e não certifica ESP-IDF, ROM/Flash/cache, GPIO/IOMUX completo,
clocks/reset de SoC, interrupções aninhadas/RFI, todas as fontes periféricas
ou concorrência TCG em threads host. São três épocas por processo.

Também permanecem abertos rollback parcial, restart/unload do runtime,
soak/RSS, distribuição/fontes/licenças, IRQ 100 kHz e desempenho sustentado
com gráficos/áudio/FPGA/CLP. Não há ganho de throughput medido nesta etapa.
A meta integral da auditoria continua ativa.

Atualização posterior: a [fatia GPIO/IOMUX elétrica](ESP32_GPIO_CORE_R06.md)
substitui o GPIO de laboratório em sua própria fixture e acrescenta
despertar por pad, preservando esta campanha original como regressão.

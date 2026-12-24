# R08: UPLL, controle UOTGHS e mux inativo no Core

O novo descritor `sam3x8e-pio-clock-usb.xml` acrescenta UPLL temporizada,
gate ID40, clocks USB e o plano de controle do UOTGHS em modo device.
O Arduino original, com `USBCON` preservado, completa seus construtores
C++ e passa da recusa USB anterior à habilitação do ADC, periférico 37.
O boot Arduino completo continua não aceito.

## Modelos e perfil

O PMC C11 tem uma inicialização explícita para o domínio USB. O perfil
anterior conserva sua seleção e suas recusas. UPLL usa o cristal nominal
de 12 MHz, gera 480 MHz e publica LOCKU depois de `UPLLCOUNT × 8` ciclos
do slow clock nominal de 32 kHz. Enable, disable, IRQ5, divisores, gates
e proteção de escrita têm estado próprio; a frequência de CPU permanece
independente. Os testes abrangem as 16 contagens e todos os divisores.

O UOTGHS C11 implementa registradores de controle/status, clock utilizável,
detach/endereço, eventos globais, máscaras e W1C/W1S, freeze e IRQ40.
O estado inicial é device, ID alto, VBUS ausente, desconectado e congelado.
O Core publica a prontidão a partir do PMC confirmado; um candidato de
clock rejeitado não torna o USB utilizável. O modo normal usa a prontidão
UTMI; o modo de baixo consumo exige também o domínio nominal de 48 MHz.
Não se transforma o divisor USB em uma mudança de clock da CPU.

Há API C de VBUS/eventos para os testes do modelo. O Core desta etapa
mantém o barramento sem host e sem VBUS; não inventa enumeração ou pacotes.
Host, endpoints/FIFO, DMA, SRP/HNP, low speed, remote wakeup e modos de teste
continuam recusados. A máquina de estados e a integração de barramento
USB completas pertencem aos gates restantes.

O perfil novo admite a seleção de mux PIO de periféricos inativos: `PDR`
retira a fonte GPIO, `PER` a restitui e `ABSR` conserva a seleção A/B.
Isso não acrescenta transmissores UART/CAN/SPI. Ativar um produtor ausente
continua falhando em seu clock ou mapa de registradores. O perfil anterior
mantém a recusa de A/B. A validação do descritor exige as versões novas
dos módulos, os nove periféricos e seis rotas de IRQ; pinos e memória do
MCU continuam os mesmos.

Referência primária: [SAM3X/SAM3A Rev. C, capítulos 27, 28, 31 e 39](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf).
Tempos de lock e clock são nominais. Não se certificam jitter, latência
do PHY, ciclos de silício ou características elétricas de D+/D−.

## Validação no Core real

O firmware C próprio usa o startup/CMSIS/SystemInit/linker publicados,
sem alterar o SDK. Configura UPLL e espera IRQ5; depois habilita controle
USB e provoca uma IRQ40 pelo registrador de teste do próprio periférico.
Os handlers verificam IPSR21/56, contagem única, status e ACK. O programa
só prossegue se o clock estiver utilizável, ID alto e VBUS ausente.
Depois repete o circuito PIO com entrada elétrica, IRQ12 e três SysTicks.
Os controles negativos ignoram o reset e detectam a RAM corrompida.

O teste local do adaptador verifica a retirada/restauração da fonte GPIO,
rollback da solicitação de clock, prontidão UPLL e IRQ40, inclusive com
clock congelado. Esse rollback local não encerra a recuperação de falhas
nativas ou o lifecycle global da auditoria.

| Campanha | Processos | Épocas | Resultado exigido |
|---|---:|---:|---|
| Firmware USB próprio, seis fatores/origens/modos/idle e controles | 52 | 104 | IRQ5/40, GPIO/IRQ12/SysTick e traces idênticos por modo/controle |
| Arduino original com USB | 24 | 72 | Construtor testemunha executado; setup não alcançado; recusa ADC ID37; mapas retirados |
| Regressões anteriores | 27 | 57 | Traces PMC/PIO/SDK e fronteira antiga preservados; IPC/AVR mantidos |
| Fábrica/IPC com descritor novo | 14 | 42 | 103 pinos, realimentação elétrica e três bindings nos seis fatores/troca/idle |
| Contrato local do perfil | 1 | — | Nove módulos, mux/clock/IRQ/recusas |

São 118 processos Core e 275 épocas, incluindo falhas deliberadas; não são
275 boots Arduino completos. Oito testes portáteis, quatro em GCC e quatro
em MSVC, deram resultados iguais. Entre os vetores novos estão 32 partidas
UPLL, 512 divisores, 352 escritas protegidas e 64 combinações de clocks USB.

O mesmo ELF Arduino de [fronteira anterior](SAM3X_ARDUINO_FRONTEIRA_R08.md)
foi reutilizado por hash. Agora a testemunha de construtor vale `0x43544f52`
e a primeira recusa é `PMC_PCER1`, valor `0x20`, ID37/ADC. O `setup` continua
zerado e não foi executado. Essa diferença é produzida pelos modelos novos;
não houve remoção de USB, troca do SDK ou patch do firmware Arduino.

## Reprodução e evidências

`test_sam3x_usb.py` recebe `--previous <fronteira/report.json> --arduino
<build/report.json> --sdk <sdk/report.json> --ipc <ipc/report.json> --output
<nova>`. A sonda `--smoke` constrói os modelos em duas toolchains, o firmware
próprio e o Core; a campanha completa pode usar `--reuse-binaries`, após
verificar todos os hashes. Toolchains e fases de compilação são sequenciais,
com até duas tarefas por build. A DLL nativa ARM permanece a já aceita,
SHA256 `e1c2c17c2ea091f483b3ca191d131f3971bdbb3f06f743360c8913e637ec3848`.

O publisher verifica grade, comandos, identidades e escritas/ACKs USB de
cada época antes de gerar o [manifesto](execucao/r08-sam3x-usb-controle/manifesto.json)
e o [pacote textual](execucao/r08-sam3x-usb-controle/evidencia-texto.zip).
O pacote contém código próprio e logs; SDK, binários, ROMs, áudio e logs
privados do computador ficam fora. As referências anteriores são mantidas
intactas em suas pastas. São 846 entradas textuais; 79 dos 80 objetos comuns
do Core permaneceram idênticos à referência de build.

Continuam pendentes ADC e demais IPs, boot/corpus Arduino completo, host
e transferências USB, placa física/mapa completo, GDB, clocks independentes,
restart/unload/rollback nativos completos, distribuição/licenças, soak/RSS
e taxas sustentadas globais/IRQ100k. Selecionar um fator não demonstra que
o PC o sustenta; não houve benchmark novo de throughput nesta etapa.
A meta integral da auditoria permanece ativa.

Avanço posterior: [ADC e sketch Arduino no Core](SAM3X_ADC_ARDUINO_R08.md)
acrescenta um descritor explícito de dez módulos. A fronteira ADC desta
campanha é histórica; os perfis anteriores e seus ELFs permanecem como
regressões. O novo aceite conserva suas limitações próprias de corpus,
periféricos, placa e fidelidade física.

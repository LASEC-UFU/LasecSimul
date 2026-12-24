# R08: Arduino SAM original compilado e primeira dependência de boot identificada

Marco posterior: [UPLL e controle UOTGHS](SAM3X_USB_CONTROLE_R08.md) acrescenta
um descritor USB explícito. Nele, o mesmo Arduino completa seus construtores
e chega à recusa do ADC ID37. O perfil anterior conserva a fronteira ID40
registrada abaixo.

O Core agora registra periférico, endereço, offset, valor escrito e instante
virtual nas recusas de registradores SAM. O firmware Arduino original,
com USB habilitado, foi compilado a partir do commit fixado do SDK e
executado até sua primeira operação não suportada. O boot Arduino continua
**não aceito**: o resultado positivo desta campanha é a detecção reproduzível
da fronteira e a limpeza após a falha esperada.

## Firmware e origem

Foi usado novamente o ArduinoCore-sam no commit
[`790ff2c852bf159787a9966bddee4d9f55352d15`](https://github.com/arduino/ArduinoCore-sam/tree/790ff2c852bf159787a9966bddee4d9f55352d15).
O runner exporta blobs Git originais para uma pasta privada e compila
57 unidades: 56 fontes do startup/CMSIS, drivers libsam, Core Arduino, USB,
variante Due e um sketch C++ próprio. Os fontes do fornecedor permanecem intactos.
Não usa a biblioteca libsam pré-compilada que acompanha a variante.

O `main.cpp`, `variant.cpp`, `SystemInit`, `__libc_init_array`, construtores,
handlers, funções GPIO/tempo/ADC e implementação USB são os reais. A receita
preserva `USBCON`, VID/PID e as definições SAM da plataforma. Desabilitar USB
silenciosamente esconderia uma dependência do boot oficial; isso não foi
usado como caminho de aprovação.

O sketch próprio conserva testemunhas de `.data`, `.bss` e construtor.
Seu `setup/loop` está preparado para GPIO D13/D22, interrupção, `analogRead(A0)`,
`millis/micros` e `delay`. Essas chamadas do sketch **ainda não foram alcançadas**
no perfil atual e não recebem aceite funcional pela simples compilação.

ARM GCC/G++ compilaram sequencialmente. O manifesto registra headers,
ferramentas auxiliares e a entrada real do linker, incluindo CRT, libstdc++,
newlib, libm e libgcc por hash. ELF e BIN foram gerados externamente;
o ensaio de execução usa ELF. O aviso RWX do segmento relocável do linker
original permanece no log; a etapa não certifica pacote distribuível ou
reprodução independente da toolchain.

## Recusa observada no Core

Antes da mudança, a mensagem terminava em `unsupported SAM register write`.
No mesmo firmware, o novo diagnóstico identifica:

```text
unsupported SAM register write peripheral=PMC address=0x400e0700 offset=0x100 value=0x100 at_ns=18691000
```

Esse endereço é `PMC_PCER1`; o bit 8 corresponde ao periférico 40, UOTGHS.
O construtor `USBDevice_`, chamado pela inicialização C++, chega a
`UDD_Init`, que pede esse clock antes da inicialização PIO/ADC e do `setup`.
A sequência está nos fontes originais e no executável do ensaio.

O perfil atual oferece PMC de bootstrap e PIO; ele recusa esse domínio de
clock USB. A mudança desta etapa melhora a observabilidade, mantendo a
recusa. Não responde com sucesso a um controlador ausente e não altera
modelos PMC/PIO, roteamento ou clocks já aceitos.

O manual primário identifica o domínio UTMI/UOTGHS e o banco de clocks
em [SAM3X/SAM3A, capítulos 27, 28 e 39](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf).
O próximo conjunto necessário inclui gate ID40, UPLL/USB clock e controlador
USB, além das rotas de pinos e ADC exigidos pela variante. A primeira recusa
não constitui inventário completo de todas as dependências futuras.

## Teste de falha e recuperação

O teste C++ usa Core, serviço e DLL ARM reais. Antes de cada carga, corrompe
as SRAMs com `0xa5`; depois da falha, verifica que o reset original restaurou
o dado inicializado e zerou os 16 campos do sketch. O construtor testemunha,
`setup` e `loop` do sketch não foram executados. A recusa deve trazer
periférico/endereço/valor corretos em um instante entre 18 e 20 ms relativos.
Os instantes exatos de cada época ficam nos logs, sem supor fase idêntica
entre épocas consecutivas.

Cada processo repete três épocas após a falha, com geração crescente e
retirada dos mapas. A sonda conserva uma referência forte à alocação de RAM
durante a inspeção, pois a falha pode retirar os mapas do Core antes da
leitura. Liberada a referência de inspeção, todos os leases devem expirar.
A primeira versão da sonda lia um ponteiro sem essa retenção e sofreu
acesso inválido; o ajuste foi no teste, seguindo o contrato de vida útil.

Passaram 24 processos, 72 épocas de **falha esperada**: seis fatores,
duas origens e idle desligado/ligado. A regressão acrescenta 12 processos
PMC/PIO nos seis fatores e dois modos, oito processos SDK com seus controles,
dois IPC com troca de ritmo e quatro AVR. São 26 processos/54 épocas de
regressão; os traces PMC/PIO e SDK coincidem com as referências. O contrato
local também verifica o texto completo dos erros de leitura e escrita.

Total da campanha: 50 processos/126 épocas, incluindo recusas deliberadas.
Não apresentar esse total como 126 boots Arduino bem-sucedidos. O provedor
ARM foi reutilizado por hash; o Core foi compilado em uma cópia privada,
com até duas tarefas, e o ensaio completo reutilizou os binários da sonda
aprovada, mantendo as referências anteriores intactas. Dos 80 objetos comuns,
79 permaneceram idênticos à cópia usada para preparar a sonda.

## Evidências e gates restantes

`build_sam3x_arduino.py --sdk <clone-fixado> --output <nova>` produz o
firmware e sua procedência. `test_sam3x_arduino_boundary.py` recebe `--core`,
`--pio`, `--sdk`, `--arduino` e `--output`; `--smoke` reduz a grade e
`--reuse-binaries` verifica a sonda aprovada antes da campanha completa.
`probe_sam3x_arduino.cjs` é uma sonda IPC de diagnóstico, sem aceite de boot.

O [manifesto](execucao/r08-sam3x-arduino-fronteira/manifesto.json) e o
[pacote textual](execucao/r08-sam3x-arduino-fronteira/evidencia-texto.zip)
conservam código próprio, relatórios e logs em 811 entradas. SDK, disassembly do fornecedor,
binários, ROMs, áudio e logs privados do PC ficam fora. As origens/hashes
do SDK e bibliotecas são registrados; o marcador de licença ASF e a revisão
de distribuição continuam pendentes no gate R02.

Continuam abertos o boot Arduino completo e corpus de sketches, USB real,
ADC e demais IPs, placa/mapa físico, GDB, clocks independentes, lifecycle
nativo completo, distribuição/licenças, soak/RSS e desempenho/IRQ100k.
Não houve medição nova de throughput. A meta integral permanece ativa.

Avanço posterior: [ADC e sketch Arduino no Core](SAM3X_ADC_ARDUINO_R08.md)
executa setup/loop de um sketch próprio usando os 56 fontes originais do SDK.
O ELF desta fronteira continua preservado, inclusive nas recusas ID40/ID37;
o sketch posterior filtra um callback inicial com entrada baixa. Isso não
aceita todas as bibliotecas Arduino nem um produto Due completo.

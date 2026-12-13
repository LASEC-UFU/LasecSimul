# Depurar o firmware (GDB) no VS Code

Parar o programa do ESP32 numa linha, andar passo a passo e ver o circuito mudar junto.

## Como usar

1. Compile o firmware com o PlatformIO, o ESP-IDF ou a Arduino IDE e carregue o `.bin` na placa, como sempre.
2. Abra o código-fonte no VS Code e marque os breakpoints.
3. Clique com o botão direito na placa, **ESP32 → Depurar com GDB** (ou o comando
   **LasecSimul: Debug Firmware (GDB)**). Se a simulação estiver parada, ela é iniciada.

O programa para no começo de `setup()` (`app_main()` no ESP-IDF). Daí em diante são as teclas normais do
VS Code: F5 continua, F10 passa a linha, F11 entra na função, Shift+F11 sai dela, F6 pausa. O botão
**Reiniciar** recomeça o chip com o `.bin` atual do disco, então serve depois de compilar de novo.

Parar o depurador para a simulação, e parar a simulação encerra o depurador.

## O que é preciso

| O quê | De onde vem |
|---|---|
| Extensão C/C++ da Microsoft (`ms-vscode.cpptools`) | O LasecSimul oferece instalar |
| O GDB do chip: `xtensa-esp32-elf-gdb` ou, no ESP32-S3, `xtensa-esp32s3-elf-gdb` | Vem com o PlatformIO, o ESP-IDF e a Arduino IDE; é achado sozinho, pelo chip do firmware |
| O `.elf` do firmware (os símbolos) | Fica ao lado do `.bin`; no PlatformIO, `.pio/build/<placa>/firmware.elf` |

- GDB em outro lugar: informe o caminho em `lasecsimul.debug.gdbPath`.
- `.elf` em outra pasta: o LasecSimul pergunta qual é.
- O `.elf` e o `.bin` precisam ser da mesma compilação; senão as linhas não batem.
- Com a otimização normal (`-Os`) algumas variáveis aparecem como `<optimized out>`. No PlatformIO,
  `build_type = debug` no `platformio.ini` resolve.

## O tempo durante a depuração

O tempo do circuito é o do relógio do chip. Com o programa parado numa linha, o circuito para no mesmo
instante e mostra tudo o que o programa fez até ali: depois de passar por um `digitalWrite`, o LED já está
aceso. Um `delay(500)` passado com F10 leva os 500 ms simulados, e o circuito anda junto.

Com mais de um ESP32 no projeto, cada um tem a sua sessão; parar um deles para o tempo de todos.

## Por dentro

- Extensão: `extension/src/mcu/mcuDebug.ts` (sessão) e `gdbTools.ts` (onde estão o GDB e o `.elf`). O firmware é
  carregado quando a sessão `cppdbg` começa, com `-S -gdb tcp:127.0.0.1:<porta>`; o GDB tenta conectar até o
  chip estar pronto. Por isso "Reiniciar" funciona: a sessão recomeça com a mesma configuração e porta.
- Core: com o chip segurado, o lockstep segura o circuito. `settleMcuDebug` espera o circuito receber as últimas
  escritas do chip; só então a extensão pausa e lê as tensões.
- QEMU: patch `01` de `devices/qemu-esp32/patches/9.2.2` (o lockstep com o depurador; a parada entrega ao Core o estado e
  o instante).
- Teste completo num VS Code de verdade: `node extension/test/e2e/run-gdb-debug-e2e.cjs`. No Core:
  `mcu_debugger`, dentro de `scripts/test-esp32-firmware.mjs`.
